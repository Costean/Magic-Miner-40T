<script>
  // 40t.2: Schedules for the Magic Miner 40T (front LCD windows, screen timeout, time zone).
  // 40t.3: Standby windows (safe shutdown at start, fans at 25 %, restart at end).
  // 40t.5: Scheduled mining profiles (Power Saving, Balanced, Performance, or saved Custom profile) with baseline return.
  import { app, applyCostean, refresh, toast, runAction } from '../lib/store.svelte.js';
  import { api } from '../lib/api.js';
  import { clone } from '../lib/form.js';
  import { DAYS, hhmm, parseHHMM, daysLabel, toggleDay, windowMinutes, ALL_DAYS, WEEKDAYS, WEEKEND } from '../lib/costean.js';
  import { profileLabel } from '../lib/mm40t.js';
  import { TIMEOUT_CHOICES, timeoutValue, timeoutLabel, validateScreenSchedule, blankScreenWindow, blankProfileWindow,
    profileChoices40, screenStateText, fmtLeft, zoneLabel, WINDOW_MODES, STANDBY_SCREEN, isStandby, windowMode,
    setWindowMode, blankStandbyWindow, withPower, weekGrid40, standbyAt, minerNowText, nextPowerText, STANDBY_NOTE } from '../lib/schedule40.js';

  const norm = withPower;
  let cfg = $derived(app.costean?.config), st = $derived(app.costean?.status), mm = $derived(app.mm40t), lcd = $derived(app.mm40t?.lcd);
  let e = $state(null);
  $effect(() => { if (cfg && !e) e = clone(norm(cfg.schedule)); });
  let tmo = $state(null);
  let savedTmo = $derived(timeoutValue(app.info?.displayTimeout));
  $effect(() => { if (app.info && tmo == null) tmo = savedTmo; });
  let customSaved = $derived(!!mm?.customProfile?.saved);
  let profOpts = $derived(profileChoices40(mm?.customProfile));
  let baseName = $derived(profileLabel(mm?.profile));
  let err = $derived(e ? validateScreenSchedule(e.windows, customSaved) : null);
  let grid = $derived(e ? weekGrid40(e.enabled ? e.windows : []) : []);
  let dirtySched = $derived(!!(e && cfg && JSON.stringify(e) !== JSON.stringify(norm(cfg.schedule))));
  let dirtyTmo = $derived(tmo != null && !!app.info && tmo !== savedTmo);
  let dirty = $derived(dirtySched || dirtyTmo);
  const local = $derived(st?.schedule?.localTime ? new Date(st.schedule.localTime * 1000) : null);
  const fmtLocal = d => d ? DAYS[d.getUTCDay()] + ' ' + hhmm(d.getUTCHours() * 60 + d.getUTCMinutes()) : '—';
  const setTime = (w, k, v) => { const m = parseHHMM(v); if (m != null) w[k] = m; };
  let now = $derived(lcd ? screenStateText(lcd) : null);
  let zones = $derived(st?.zones || []);
  let busy = $state(false);
  // 40t.3 standby
  let miner = $derived(minerNowText(mm));
  let sbNow = $derived(!!mm?.standby?.inStandbyWindow), sbAfter = $derived(!!e && standbyAt(e.windows, e.enabled, local));
  let saveWarn = $derived(!dirtySched || !st?.schedule?.clockValid ? '' : (!sbNow && sbAfter) ? 'A standby window covers the time now: saving starts standby at once (safe shutdown, then fans at 25 %).'
    : (sbNow && !sbAfter && ['standby', 'hold'].includes(mm?.standby?.mode)) ? 'Saving ends the standby now: the miner restarts and mines again.' : '');
  let canStart = $derived(['standby', 'hold'].includes(mm?.standby?.mode) && mm?.safety?.state !== 'fault' && mm?.shutdown?.phase !== 'failed');
  const until = $derived(mm?.standby?.nextChangeLocal ? hhmm(Math.floor((mm.standby.nextChangeLocal % 86400) / 60)) : '');
  async function startNow() {
    await runAction('Start mining now: the miner restarts and mines' + (until ? ' until the standby window ends at ' + until : '') + '. The next standby window applies as usual.', () => api.startMining());
    setTimeout(refresh, 4000);
  }
  const setMode = (i, m) => { e.windows[i] = setWindowMode(e.windows[i], m); };

  async function save() {
    if (busy || err) return;
    busy = true;
    try {
      if (dirtySched) {
        const ok = await applyCostean({ schedule: norm(e) }, 'Save schedules', { warn: saveWarn });
        if (!ok) return;
        e = null;
      }
      if (dirtyTmo) {
        await api.patchSystem({ displayTimeout: tmo });
        toast(tmo < 0 ? 'Screen timeout turned off' : 'Screen timeout set to ' + timeoutLabel(tmo));
      }
      await refresh();
    } finally { busy = false; }
  }
  function revert() { e = null; tmo = savedTmo; }
  async function wake() {
    try { await api.patchMm40t({ lcdWake: true }); toast('Screen woken'); setTimeout(refresh, 1500); }
    catch (ex) { toast('Could not wake the screen: ' + ex.message, 'err'); }
  }
  const cellTitle = c => {
    if (!c) return '';
    const p = [];
    if (c.standby) p.push('Standby');
    else if (c.profile) p.push(profileLabel(c.profile));
    if (c.lcd === 'dim') p.push('Screen dim');
    if (c.lcd === 'off') p.push('Screen off');
    return p.join(' · ');
  };
</script>
<h1>Schedules</h1>
<div class="mute">Schedule mining profiles (Power Saving, Balanced, Performance, or your saved Custom profile), standby windows (hashboard off), and front screen dim/off hours. Outside profile windows, the miner returns to your baseline profile set on Power &amp; Tuning ({baseName}).</div>
{#if e && st}
<section class="card c-cyan status" data-testid="sched-status">
  <div><div class="eyebrow">Miner clock</div><div class="big mono" data-testid="miner-clock">{fmtLocal(local)}</div>
    <div class="mute small" data-testid="miner-zone">{zoneLabel(e.tz)}{st.schedule.dst ? ' · daylight saving time' : ''}{cfg.schedule.tz !== e.tz ? ' · not saved yet' : ''}</div></div>
  <div><div class="eyebrow">Screen now</div>
    <div class="row">{#if now}<span class="tag {now.mode === 'normal' ? 'teal' : 'acc'}" data-testid="screen-now">{now.text}</span>{:else}<span class="tag">—</span>{/if}</div>
    <div class="mute small" data-testid="timeout-left">{lcd?.timeoutMin > 0 && lcd?.timeoutLeftS != null ? (lcd.timeoutLeftS > 0 ? 'Screen timeout in ' + fmtLeft(lcd.timeoutLeftS) : 'Screen timeout reached') : 'Screen timeout: Off (never)'}</div></div>
  <div><div class="eyebrow">Miner now</div>
    <div class="row"><span class="tag {miner.tone}" data-testid="miner-now">{miner.text}</span></div>
    <div class="mute small" data-testid="next-power">Baseline: {baseName} · Standby: {nextPowerText(mm, cfg.schedule.enabled)}</div></div>
  <div><div class="eyebrow">Next schedule change</div>
    <div class="mono">{#if !st.schedule.clockValid}waiting for network time{:else if !cfg.schedule.enabled}schedules off{:else}{st.schedule.nextChangeLocal ? fmtLocal(new Date(st.schedule.nextChangeLocal * 1000)) : 'none in the next 8 days'}{/if}</div>
    {#if st.schedule.clockValid && cfg.schedule.enabled && (st.schedule.profileWindow >= 0 || st.schedule.lcdWindow >= 0)}
      <div class="mute small">
        {#if st.schedule.profileWindow >= 0}Profile: {profileLabel(st.schedule.profile)} ({cfg.schedule.windows[st.schedule.profileWindow]?.name || 'window'}){/if}
        {#if st.schedule.profileWindow >= 0 && st.schedule.lcdWindow >= 0} · {/if}
        {#if st.schedule.lcdWindow >= 0}Screen {st.schedule.lcd} ({cfg.schedule.windows[st.schedule.lcdWindow]?.name || 'window'}){/if}
      </div>
    {/if}</div>
  <span class="sp"></span>
  <div class="btns">
    {#if canStart}<button class="pri" onclick={startNow} data-testid="start-now" title="Restart and mine until this standby window ends">Start mining now</button>{/if}
    <button onclick={wake} disabled={!lcd?.running} data-testid="wake-screen" title="Light the front screen and restart the screen timeout">Wake screen now</button></div>
</section>

<section class="card c-blue" data-testid="sched-settings">
  <div class="row settings">
    <label class="chk"><input type="checkbox" bind:checked={e.enabled} data-testid="sched-enabled" /> Schedules on</label>
    <label class="f tz"><span>Time zone</span>
      <select bind:value={e.tz} data-testid="sched-tz">{#each zones as z}<option value={z}>{zoneLabel(z)}</option>{/each}{#if e.tz && !zones.includes(e.tz)}<option value={e.tz}>{zoneLabel(e.tz)}</option>{/if}</select></label>
    <label class="f tmo"><span>Screen timeout</span>
      <select value={tmo} onchange={ev => tmo = Number(ev.currentTarget.value)} data-testid="screen-timeout">{#each TIMEOUT_CHOICES as [v, l]}<option value={v}>{l}</option>{/each}{#if tmo != null && !TIMEOUT_CHOICES.some(c => c[0] === tmo)}<option value={tmo}>{timeoutLabel(tmo)}</option>{/if}</select></label>
  </div>
</section>

<section class="card" data-testid="week">
  <div class="row wrap"><h2>Week at a glance</h2><span class="sp"></span>
    <span class="lg"><i class="pssw"></i>Power Saving</span>
    <span class="lg"><i class="balsw"></i>Balanced</span>
    <span class="lg"><i class="perfsw"></i>Performance</span>
    <span class="lg"><i class="custsw"></i>Custom</span>
    <span class="lg"><i class="dimsw"></i>Screen dim</span>
    <span class="lg"><i class="offsw"></i>Screen off</span>
    <span class="lg"><i class="sbsw"></i>Standby</span>
  </div>
  <div class="week">
    <div></div>{#each Array(24) as _, h}<div class="hh mute">{h % 3 ? '' : String(h).padStart(2, '0')}</div>{/each}
    {#each grid as row, d}<div class="dd mute">{DAYS[d]}</div>{#each row as c}<div class="cell" class:ps={c?.profile === 'power_saving'} class:bal={c?.profile === 'balanced'} class:perf={c?.profile === 'performance'} class:cust={c?.profile === 'custom'} class:dim={c?.lcd === 'dim'} class:off={c?.lcd === 'off'} class:sb={c?.standby} title={cellTitle(c)}></div>{/each}{/each}
  </div>
</section>

<h2 class="wh">Windows</h2>
<section class="grid wins" data-testid="windows">
  {#each e.windows as w, i}
    <div class="card win" class:disabled={!w.on} class:stby={isStandby(w)} class:hasprof={!isStandby(w) && w.profile && w.profile !== 'none'} data-testid="window">
      <div class="row"><label class="chk"><input type="checkbox" bind:checked={w.on} aria-label="Window on" /></label><input class="nm" maxlength="19" bind:value={w.name} placeholder="Name" />
        <span class="sp"></span><span class="mute small">{daysLabel(w.days)} · {hhmm(w.start)}–{hhmm(w.end)}{w.end <= w.start ? ' (next day)' : ''} · {(windowMinutes(w) / 60).toFixed(1)} h</span>
        <button class="x" onclick={() => e.windows.splice(i, 1)} aria-label="Delete window">✕</button></div>
      <div class="row">
        <div class="days">{#each DAYS as dn, di}<button class:on={w.days & (1 << di)} onclick={() => w.days = toggleDay(w.days, di)}>{dn[0]}{dn[1]}</button>{/each}</div>
        <div class="seg"><button onclick={() => w.days = ALL_DAYS}>All</button><button onclick={() => w.days = WEEKDAYS}>Mon–Fri</button><button onclick={() => w.days = WEEKEND}>Sat–Sun</button></div>
      </div>
      <div class="r3">
        <label class="f"><span>From</span><input type="time" value={hhmm(w.start)} onchange={ev => setTime(w, 'start', ev.currentTarget.value)} /></label>
        <label class="f"><span>To</span><input type="time" value={hhmm(w.end)} onchange={ev => setTime(w, 'end', ev.currentTarget.value)} /></label>
        <label class="f"><span>Mode</span><select value={windowMode(w)} onchange={ev => setMode(i, ev.currentTarget.value)} data-testid="window-mode">{#each WINDOW_MODES as [v, l]}<option value={v}>{l}</option>{/each}</select></label>
      </div>
      {#if isStandby(w)}
        <div class="row sbrow">
          <span class="tag blue">⏻ Standby</span><span class="small mute">Hashboard off for the window, fans at 25 %. Mining resumes at {hhmm(w.end)}.</span><span class="sp"></span>
          <label class="f sbscr"><span>Screen during standby</span><select bind:value={w.lcd} data-testid="standby-screen">{#each STANDBY_SCREEN as [v, l]}<option value={v}>{l}</option>{/each}</select></label>
        </div>
      {:else}
        <div class="row sbrow">
          <label class="f profsel"><span>Mining profile</span>
            <select bind:value={w.profile} data-testid="window-profile">
              {#each profOpts as o}<option value={o.key} disabled={o.disabled && w.profile !== o.key}>{o.label}</option>{/each}
            </select>
          </label>
          {#if w.profile && w.profile !== 'none'}
            <span class="small mute">Ramps live at {hhmm(w.start)}; returns to <b>{baseName}</b> at {hhmm(w.end)}.</span>
          {/if}
        </div>
      {/if}
    </div>
  {/each}
  {#if !e.windows.length}<div class="card mute" data-testid="no-windows">No windows yet. Add one, for example “Night Power Saving”, 22:00 to 07:00, or a screen/standby window.</div>{/if}
</section>
<div class="row wrap">
  <button onclick={() => e.windows.push(blankProfileWindow('power_saving'))} disabled={e.windows.length >= 8} data-testid="add-profile">+ Power Saving</button>
  <button onclick={() => e.windows.push(blankScreenWindow())} disabled={e.windows.length >= 8} data-testid="add-window">+ Screen dim</button>
  <button onclick={() => e.windows.push({ on: true, days: ALL_DAYS, start: 22 * 60, end: 7 * 60, profile: 'none', lcd: 'off', power: 'run', name: 'Night off' })} disabled={e.windows.length >= 8}>+ Night off</button>
  <button onclick={() => e.windows.push(blankStandbyWindow())} disabled={e.windows.length >= 8} data-testid="add-standby">+ Standby</button>
  <span class="mute small">{e.windows.length} / 8 windows. Overlapping windows: standby wins, lowest-power profile wins, darkest screen wins.</span>
  <span class="sp"></span>{#if err}<span class="crit small" data-testid="sched-err">{err}</span>{/if}
  {#if saveWarn}<span class="warn small" data-testid="save-warn">{saveWarn}</span>{/if}
  {#if dirty}<button onclick={revert}>Revert</button>{/if}<button class="pri" disabled={!!err || !dirty || busy} onclick={save} data-testid="save-sched">Review &amp; save</button>
</div>

<section class="card c-ok" data-testid="profile-note">
  <h2>Scheduled mining profiles</h2>
  <ul class="small">
    <li><b>Baseline preserved:</b> A scheduled profile never overwrites the profile you chose on Power &amp; Tuning (currently <b>{baseName}</b>). When the window ends, the miner smoothly ramps back to your baseline.</li>
    <li><b>Saved Custom profile:</b> Save your own frequency and voltage on Power &amp; Tuning under <b>Saved Custom Profile</b> to run it in any schedule window. Editing that saved profile updates any window using it.</li>
    <li><b>Restarts &amp; clock:</b> Without valid network time, the miner stays safely on your baseline. After a reboot during a window, once the clock syncs, it ramps into the profile for the current time.</li>
    <li><b>Manual changes:</b> Changing the profile on Power &amp; Tuning during an active window overrides that window until it ends; the next scheduled window applies as usual.</li>
    <li><b>Standby &amp; safety:</b> Standby always wins over a profile window (hashboard off). After standby ends, the profile for the current time applies.</li>
  </ul>
</section>

<section class="card c-blue" data-testid="standby-note">
  <h2>Standby windows</h2>
  <p class="small">{STANDBY_NOTE}</p>
  <ul class="small">
    <li>If the miner reboots or loses power during a standby window, it stays off (PSU output off, fans at 25 %) until the window ends. It waits for network time first; with no network time after 30 minutes it mines normally until the clock is set.</li>
    <li><b>Start mining</b> during a standby window mines until that window ends; the next standby window applies as usual.</li>
    <li>A miner you shut down with the <b>Shut down</b> button is never started by the schedule; only Start mining brings it back.</li>
    <li>A FAULT always wins: the schedule never restarts the miner from a fault.</li>
    <li>Standby windows only act while <b>Schedules on</b> is ticked. Unticking it, or removing the window, during standby restarts the miner to mine.</li>
  </ul>
</section>

<section class="card c-yellow" data-testid="always-lit">
  <h2>Always lit</h2>
  <p class="small">These screens always turn the front screen on at full brightness, even during a dim or off window or after the screen timeout, and stay lit until they end:</p>
  <ul class="small">
    <li><b>FAULT</b> and <b>COOLING</b> (overheat or safety trip)</li>
    <li><b>BLOCK FOUND</b>, until you dismiss the block found banner on the dashboard</li>
    <li><b>Shutting down</b> and <b>SAFE TO UNPLUG</b>, and a failed shutdown (shown as FAULT)</li>
  </ul>
  <p class="small mute">When one of these ends, the screen stays on for the timeout period (if a timeout is set) and then follows the schedule again. The blue <b>STANDBY</b> screen of a standby window is not one of them: it follows the dim and off windows and the screen timeout like the normal pages (the shutdown screens before it stay lit).</p>
</section>
{:else}<div class="card mute">Loading schedules…</div>{/if}
<style>
.status{display:flex;gap:28px;flex-wrap:wrap;align-items:center}.tz{min-width:220px}.tmo{min-width:170px}.settings{gap:24px;align-items:end;flex-wrap:wrap}
.wrap{flex-wrap:wrap;gap:10px}
.lg{display:inline-flex;gap:6px;align-items:center;font-size:12px;color:var(--mute)}.lg i{width:12px;height:12px;border-radius:3px;display:inline-block}
.pssw{background:#184a34;border:1px solid #5cf2a6}.balsw{background:#1b3b5c;border:1px solid #5ab0ff}.perfsw{background:#524214;border:1px solid #f6cb6e}.custsw{background:#542c16;border:1px solid #ee8a4c}
.dimsw{background:repeating-linear-gradient(45deg,#3a3f49 0 3px,#1a1d23 3px 6px);border:1px solid var(--line2)}.offsw{background:#050608;border:1px solid var(--line2)}
.week{display:grid;grid-template-columns:40px repeat(24,1fr);gap:3px;margin-top:8px}.hh{font:10px var(--mono)}.dd{font-size:11px;align-self:center}
.cell{height:22px;border-radius:4px;background:#14161b;border:1px solid var(--line);position:relative}
.cell.ps{background:#184a34;border-color:#5cf2a6}.cell.bal{background:#1b3b5c;border-color:#5ab0ff}.cell.perf{background:#524214;border-color:#f6cb6e}.cell.cust{background:#542c16;border-color:#ee8a4c}
.cell.dim{background-image:repeating-linear-gradient(45deg,#ffffff26 0 3px,transparent 3px 6px)}.cell.off{box-shadow:inset 0 0 0 2px #050608}
.cell.dim:not(.ps):not(.bal):not(.perf):not(.cust):not(.sb){background:repeating-linear-gradient(45deg,#3a3f49 0 3px,#1a1d23 3px 6px)}
.cell.off:not(.ps):not(.bal):not(.perf):not(.cust):not(.sb){background:#050608;border-color:#000}
.cell.sb{background:#16336b;border-color:#3d74d6}.cell.sb.dim{background:repeating-linear-gradient(45deg,#2a4f94 0 3px,#16336b 3px 6px)}.cell.sb.off{background:#0c1d40}
.sbsw{background:#16336b;border:1px solid #3d74d6}.win.stby{border-color:#3d74d6}.win.hasprof{border-color:#5cf2a666}.sbrow{gap:10px;align-items:end;flex-wrap:wrap}.sbscr{min-width:170px}.profsel{min-width:250px}
.tag.blue{background:#16336b;color:#cfe0ff;border-color:#3d74d6}.btns{display:flex;gap:8px;flex-wrap:wrap}.warn{color:var(--warn,#f6cb6e)}
.wh{margin:14px 0 8px}
.wins{grid-template-columns:repeat(auto-fit,minmax(420px,1fr))}.win{display:grid;gap:10px}.win.disabled{opacity:.55}.nm{max-width:200px;font-weight:700}
.x{padding:4px 9px}.days{display:flex;gap:3px;flex-wrap:wrap}.days button{padding:5px 8px;font-size:12px;border-radius:7px}.days button.on{background:var(--acc);color:#1a0f08;border-color:var(--acc);font-weight:700}
.r3{display:grid;grid-template-columns:repeat(3,1fr);gap:10px}input[type=time]{color-scheme:dark}
@media (max-width:600px){.r3{grid-template-columns:1fr 1fr}.wins{grid-template-columns:1fr}.status{gap:16px}.week{grid-template-columns:30px repeat(24,1fr);gap:2px}.cell{height:16px}}
</style>
