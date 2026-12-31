<script>
  // Power & Tuning (Magic Miner 40T). The Performance Configuration panel talks to GET /api/costean/mm40t and
  // PATCH /api/costean {mm40t}. The firmware re-checks every value against the same hard limits.
  // 40t.5: also manages a separately saved Custom profile that survives switching presets and can be used by Schedules.
  import { app, toast, refresh } from '../lib/store.svelte.js';
  import { api } from '../lib/api.js';
  import { PROFILES, DEFAULT_LIMITS, perfBody, customProfileBody, scheduledProfileBanner, checkFreq, checkVolt } from '../lib/mm40t.js';
  const m = $derived(app.mm40t);
  const L = $derived(m?.limits || DEFAULT_LIMITS);
  let f = $state(null);
  let cf = $state(null);   // 40t.5: saved Custom profile editor (independent of active preset)
  let open = $state(typeof location !== 'undefined' && location.hash.includes('open'));   // #/power?open shows the list (screenshots)
  let busy = $state(false);
  let cBusy = $state(false);
  $effect(() => {
    if (m && !f) f = { profile: m.profile, frequency: m.frequency, coreVoltage: m.coreVoltage, hostname: m.hostname, autofanspeed: m.autofanspeed, manualFanSpeed: Math.max(L.fanMin, m.manualFanSpeed), temptarget: m.temptarget };
  });
  $effect(() => {
    if (m && !cf) {
      const cp = m.customProfile;
      cf = cp?.saved
        ? { frequency: cp.frequency, coreVoltage: cp.coreVoltage }
        : { frequency: m.profile === 'custom' ? m.frequency : 550, coreVoltage: m.profile === 'custom' ? m.coreVoltage : 11200 };
    }
  });
  const sel = $derived(PROFILES.find(p => p.key === f?.profile) || PROFILES[3]);
  const res = $derived(f && m ? perfBody(f, m, L) : { body: {} });
  const dirty = $derived(res.body && Object.keys(res.body).length > 0);
  const customErr = $derived(f?.profile === 'custom' ? (checkFreq(f.frequency, L) || checkVolt(f.coreVoltage, L)) : null);
  const cpRes = $derived(cf && m ? customProfileBody(cf, m.customProfile, L) : { body: {} });
  const cpDirty = $derived(cpRes.body && Object.keys(cpRes.body).length > 0);
  const cpErr = $derived(cf ? (checkFreq(cf.frequency, L) || checkVolt(cf.coreVoltage, L)) : null);
  const cpExpectedGhs = $derived(cf && !cpErr ? Number(cf.frequency) * 61.2 : null);
  const spBanner = $derived(scheduledProfileBanner(m));
  const effProfile = $derived(m?.scheduledProfile?.active ? m.scheduledProfile.effectiveProfile : m?.profile);
  function pick(p) {
    open = false;
    f.profile = p.key;
    if (p.key !== 'custom') {
      f.frequency = p.frequency; f.coreVoltage = p.coreVoltage;
    } else if (m?.customProfile?.saved) {
      f.frequency = m.customProfile.frequency; f.coreVoltage = m.customProfile.coreVoltage;
    }
  }
  async function saveCfg() {
    if (res.error) { toast(res.error, 'err'); return; }
    busy = true;
    try { await api.patchMm40t(res.body); toast('Saved. Changes ramp in at 6.25 MHz every 300 ms.'); app.mm40t = await api.mm40t(); f = null; cf = null; await refresh(); }
    catch (e) { toast(e.message || 'Save failed', 'err'); }
    busy = false;
  }
  async function saveCustomProfile() {
    if (cpRes.error) { toast(cpRes.error, 'err'); return; }
    cBusy = true;
    try {
      await api.patchMm40t(cpRes.body);
      toast('Saved Custom profile (' + cf.frequency + ' MHz / ' + cf.coreVoltage + ' mV). Ready for Schedules.');
      app.mm40t = await api.mm40t(); cf = null; await refresh();
    } catch (e) { toast(e.message || 'Save failed', 'err'); }
    cBusy = false;
  }
  const revert = () => f = null;
  const revertCp = () => cf = null;
  const ths = g => g ? (g / 1000).toFixed(1) + ' TH/s' : '—';
  const sf = $derived(m?.safety || {});
  const pr = $derived(m?.i2cProbe || {});
  const i = $derived(app.info || {});
</script>
<div class="warnbox" data-testid="power-note"><span class="ic">⚠</span><div><b>Changes apply live.</b> Frequency and voltage ramp in small steps without a reboot. Expect hashrate to dip while the chips re-sync. Costean OS refuses anything outside the 40T limits ({L.voltMin}–{L.voltMax} mV, ≤ {L.freqMax} MHz).</div></div>

{#if spBanner}
<div class="spbox {spBanner.tone}" data-testid="sched-profile-banner">
  <span class="ic">⏱</span>
  <div><b>{spBanner.title}</b><div class="small">{spBanner.text}</div></div>
</div>
{/if}

<div class="grid g3 profs">
  {#each PROFILES.slice(0, 3) as p}
    <button class="card pcard" class:act={effProfile === p.key} onclick={() => f && pick(p)} data-testid="pcard-{p.key}">
      <div class="row"><span class="pd {p.dot}"></span><h2>{p.name}</h2><span class="sp"></span>
        {#if m?.scheduledProfile?.active && m.scheduledProfile.effectiveProfile === p.key}
          <span class="tag ok">scheduled</span>
        {:else if m?.profile === p.key}
          <span class="tag {m?.scheduledProfile?.active ? '' : 'ok'}">{m?.scheduledProfile?.active ? 'baseline' : 'active'}</span>
        {:else}
          <span class="tag">select</span>
        {/if}
      </div>
      <dl class="kv"><dt>Frequency</dt><dd>{p.frequency} MHz</dd><dt>Core voltage</dt><dd>{p.coreVoltage} mV</dd><dt>Target temp</dt><dd>{p.temptarget} °C</dd></dl>
    </button>
  {/each}
</div>

{#if f}
<section class="card c-cyan perf" data-testid="perf-panel">
  <h2>Performance Configuration</h2>
  <div class="grid g2">
    <div class="f"><span>Performance Profile{m?.scheduledProfile?.active ? ' (baseline)' : ''}</span>
      <div class="dd" data-testid="profile-dd">
        <button class="ddb" onclick={() => open = !open} aria-haspopup="listbox" aria-expanded={open} data-testid="profile-btn">
          {#if sel.dot === 'gear'}<span class="gear">⚙</span>{:else}<span class="pd {sel.dot}"></span>{/if}
          <b>{sel.name}</b>{#if sel.frequency}<span class="mute mono">{sel.frequency} MHz / {sel.coreVoltage} mV</span>{:else if m?.customProfile?.saved}<span class="mute mono">{m.customProfile.frequency} MHz / {m.customProfile.coreVoltage} mV</span>{/if}<span class="sp"></span><span class="caret">▾</span></button>
        {#if open}
        <ul class="ddl" role="listbox" data-testid="profile-list">
          {#each PROFILES as p}
            <li role="option" aria-selected={f.profile === p.key}><button onclick={() => pick(p)} data-testid="opt-{p.key}">
              {#if p.dot === 'gear'}<span class="gear">⚙</span>{:else}<span class="pd {p.dot}"></span>{/if}
              <span class="on"><b>{p.name}</b>{#if p.frequency}<span class="mute mono small">{p.frequency} MHz / {p.coreVoltage} mV · {p.temptarget} °C</span>{:else if m?.customProfile?.saved}<span class="mute mono small">{m.customProfile.frequency} MHz / {m.customProfile.coreVoltage} mV · saved for schedules</span>{:else}<span class="mute small">Your own frequency and voltage, inside the limits</span>{/if}</span>
              <span class="sp"></span>{#if f.profile === p.key}<span class="ck">✓</span>{/if}</button></li>
          {/each}
        </ul>
        {/if}
      </div>
    </div>
    <label class="f"><span>Device name</span><input bind:value={f.hostname} maxlength="32" placeholder="HQ01-Garage" data-testid="hostname" /><small class="mute">Network name (DHCP + mDNS: {f.hostname || '…'}.local)</small></label>
  </div>

  {#if f.profile === 'custom'}
  <div class="grid g2 custom" data-testid="custom-fields">
    <label class="f"><span>Frequency (MHz)</span><input type="number" min={L.freqMin} max={L.freqMax} step={L.freqStep} bind:value={f.frequency} data-testid="freq" /><small class="mute">{L.freqMin}–{L.freqMax} MHz in {L.freqStep} MHz steps</small></label>
    <label class="f"><span>Core voltage (mV)</span><input type="number" min={L.voltMin} max={L.voltMax} step="10" bind:value={f.coreVoltage} data-testid="volt" /><small class="mute">{L.voltMin}–{L.voltMax} mV</small></label>
  </div>
  {#if customErr}<div class="small crit" data-testid="custom-error">{customErr}</div>{/if}
  {/if}

  <div class="grid g2">
    <div class="f"><span>Fan Mode</span>
      <label class="sw"><input type="checkbox" bind:checked={f.autofanspeed} data-testid="fan-auto" /> <span>{f.autofanspeed ? 'Automatic' : 'Manual'}</span></label>
      {#if !f.autofanspeed}<label class="f"><span>Manual fan speed {f.manualFanSpeed}%</span><input type="range" min={L.fanMin} max="100" step="1" bind:value={f.manualFanSpeed} data-testid="fan-manual" /><small class="mute">Never below {L.fanMin}%</small></label>{/if}
    </div>
    <label class="f"><span>Target Temperature {f.temptarget} °C</span><input type="range" min={L.tempMin} max={L.tempMax} step="1" bind:value={f.temptarget} data-testid="temp-target" /><small class="mute">{L.tempMin}–{L.tempMax} °C · the automatic fan holds the chips here</small></label>
  </div>
  {#if res.error && !customErr}<div class="small crit">{res.error}</div>{/if}
  <div class="row"><span class="mute small">Expected ≈ {ths(m?.expectedHashrateGhs)} baseline</span><span class="sp"></span>
    {#if dirty}<button onclick={revert}>Revert</button>{/if}
    <button class="pri" disabled={!dirty || !!res.error || busy} onclick={saveCfg} data-testid="save-perf">{busy ? 'Saving…' : 'Save'}</button></div>
</section>
{/if}

{#if cf}
<section class="card c-blue perf" data-testid="custom-profile-card">
  <div class="row">
    <span class="gear">⚙</span><h2>Saved Custom Profile</h2><span class="sp"></span>
    {#if m?.customProfile?.saved}
      <span class="tag ok mono" data-testid="custom-saved-tag">{m.customProfile.frequency} MHz / {m.customProfile.coreVoltage} mV</span>
    {:else}
      <span class="tag" data-testid="custom-saved-tag">not saved yet</span>
    {/if}
  </div>
  <div class="mute small">Stored separately from your active preset so switching to Power Saving, Balanced, or Performance never erases it. Available in the <b>Schedules</b> tab, and editing it updates any schedule window that uses Custom.</div>
  <div class="grid g2">
    <label class="f"><span>Custom frequency (MHz)</span><input type="number" min={L.freqMin} max={L.freqMax} step={L.freqStep} bind:value={cf.frequency} data-testid="custom-prof-freq" /><small class="mute">{L.freqMin}–{L.freqMax} MHz in {L.freqStep} MHz steps</small></label>
    <label class="f"><span>Custom core voltage (mV)</span><input type="number" min={L.voltMin} max={L.voltMax} step="10" bind:value={cf.coreVoltage} data-testid="custom-prof-volt" /><small class="mute">{L.voltMin}–{L.voltMax} mV</small></label>
  </div>
  {#if cpErr}<div class="small crit" data-testid="custom-prof-err">{cpErr}</div>{/if}
  <div class="row">
    <span class="mute small">{cpExpectedGhs ? 'Expected ≈ ' + ths(cpExpectedGhs) + ' when active' : 'Enter values inside the 40T limits'}</span>
    <span class="sp"></span>
    {#if cpDirty}<button onclick={revertCp}>Revert</button>{/if}
    <button class="pri" disabled={!cpDirty || !!cpErr || cBusy} onclick={saveCustomProfile} data-testid="save-custom-profile">{cBusy ? 'Saving…' : 'Save Custom profile'}</button>
  </div>
</section>
{/if}

<div class="grid g2">
  <section class="card c-ok" data-testid="safety-card">
    <div class="row"><h2>Safety limits</h2><span class="sp"></span><span class="tag ok">enforced</span></div>
    <dl class="kv">
      <dt>Core voltage</dt><dd>{L.voltMin}–{L.voltMax} mV</dd>
      <dt>Frequency</dt><dd>≤ {L.freqMax} MHz ({L.freqStep} MHz grid)</dd>
      <dt>Overheat trip</dt><dd>chip &gt; 80 °C · board &gt; 105 °C</dd>
      <dt>Restart after trip</dt><dd>≤ 45 / 95 °C for 30 s, −25 MHz</dd>
      <dt>PSU</dt><dd>off on read errors or ±3 % readback</dd>
      <dt>Minimum chips</dt><dd>30 or no mining</dd>
    </dl>
  </section>
  <section class="card c-gold" data-testid="state-card">
    <div class="row"><h2>Power state</h2><span class="sp"></span><span class="tag {sf.state === 'running' ? 'ok' : 'warn'}">{sf.state || '—'}</span></div>
    <dl class="kv">
      <dt>Running at</dt><dd>{sf.runFrequency || 0} MHz / {sf.runVoltage || 0} mV</dd>
      <dt>Hashboard</dt><dd data-testid="hashboard-state">{sf.hashboard || '—'}</dd>
      <dt>PSU output / current</dt><dd>{m?.psu?.outputMv ? (m.psu.outputMv / 1000).toFixed(2) + ' V' : '—'} · {m?.psu?.currentA ? m.psu.currentA.toFixed(1) + ' A' : '—'}</dd>
      <dt>PSU AC input</dt><dd>{m?.psu?.acInputV ? Math.round(m.psu.acInputV) + ' V' : '—'}</dd>
      <dt>PSU readback</dt><dd>{sf.psuReadbackMv ? (sf.psuReadbackMv / 1000).toFixed(2) + ' V' : '—'}</dd>
      <dt>Chip / board temp</dt><dd>{Number(i.temp || 0).toFixed(1)} / {Number(sf.boardTemp || 0).toFixed(1)} °C</dd>
      <dt>Fan</dt><dd>{i.fanspeed != null ? Math.round(i.fanspeed) : '—'} % · {i.fanrpm ?? 0} rpm</dd>
      <dt>Last trip</dt><dd>{sf.lastTrip || 'none'} ({sf.trips || 0})</dd>
      <dt>I2C probe</dt><dd>bus0 fan {pr.bus0Emc2103 ? '✓' : '✗'} temp {pr.bus0Tmp1075 ? '✓' : '✗'} · bus1 PSU {pr.bus1Psu ? '✓' : '✗'}</dd>
    </dl>
  </section>
</div>
<style>
.warnbox{border:1px solid #ffb54788;background:repeating-linear-gradient(45deg,#ffb5471c 0 12px,#ffb5470d 12px 24px);color:#ffe3a6;border-radius:12px;padding:12px 16px;display:flex;gap:12px;margin-bottom:12px}.warnbox b{color:var(--warn)}.warnbox .ic{font-size:20px}
.spbox{border:1px solid #5cf2a688;background:#5cf2a614;color:#d6ffea;border-radius:12px;padding:12px 16px;display:flex;gap:12px;margin-bottom:12px}.spbox .ic{font-size:20px}
.spbox.acc{border-color:#ee8a4c88;background:#ee8a4c18;color:#ffe2cc}.spbox.warn{border-color:#ffb54788;background:#ffb54718;color:#ffe3a6}
.profs{margin-bottom:12px}
.pcard{text-align:left;font:inherit;color:inherit;cursor:pointer;width:100%}.pcard.act{border-color:var(--acc);box-shadow:0 0 0 1px var(--acc),0 10px 30px -18px #ee8a4c88}
.pcard h2{margin:0}
.pd{width:10px;height:10px;border-radius:50%;display:inline-block;flex:none}.pd.green{background:#5cf2a6;box-shadow:0 0 8px #5cf2a6}.pd.blue{background:#5ab0ff;box-shadow:0 0 8px #5ab0ff}.pd.yellow{background:#f6cb6e;box-shadow:0 0 8px #f6cb6e}
.gear{color:var(--acc);width:12px;text-align:center}
.perf{display:grid;gap:14px;margin-bottom:12px}.perf h2{margin:0}
.dd{position:relative}.ddb{display:flex;gap:10px;align-items:center;width:100%;text-align:left;background:#0e1013;border:1px solid var(--line2);border-radius:9px;padding:9px 12px;color:var(--text);font:inherit;cursor:pointer}
.ddb:hover,.ddb[aria-expanded=true]{border-color:var(--acc)}.caret{color:var(--acc)}
.ddl{position:absolute;z-index:20;left:0;right:0;top:calc(100% + 6px);list-style:none;margin:0;padding:6px;background:#15171c;border:1px solid var(--acc2);border-radius:12px;box-shadow:0 18px 40px -12px #000c,0 0 18px #d9733a33}
.ddl button{display:flex;gap:10px;align-items:center;width:100%;background:none;border:0;border-radius:8px;padding:9px 10px;color:var(--text);font:inherit;text-align:left;cursor:pointer}
.ddl button:hover{background:linear-gradient(90deg,#d9733a33,#ee8a4c14)}.ddl .on{display:grid}.ck{color:var(--acc);font-weight:800}
.sw{display:flex;gap:8px;align-items:center}.sw input{width:auto;accent-color:var(--acc)}
input[type=range]{accent-color:var(--acc);padding:0}
small{font-size:11px}
</style>
