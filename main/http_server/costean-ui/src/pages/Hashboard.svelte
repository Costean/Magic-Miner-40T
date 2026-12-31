<script>
  // Hashboard (Magic Miner 40T): 30x BM1370 on one chain (~11 V shared voltage).
  // 40t.10: per-chip PLL frequency tuning (6.25 MHz steps) with rolling 1m/10m HW error rate,
  // hash share, manual -/+/reset, Reset All, and user-triggered Suggest (60s trial).
  import { onMount } from 'svelte';
  import { app, toast } from '../lib/store.svelte.js';
  import { api } from '../lib/api.js';

  const i = $derived(app.info || {});
  const expected = $derived(Number(app.asic?.asicCount) || 30);
  const gh = v => (Number(v) || 0) >= 1000 ? ((Number(v) || 0) / 1000).toFixed(2) + ' TH/s' : (Number(v) || 0).toFixed(0) + ' GH/s';

  let data = $state(null);
  let busy = $state(false);
  let busyChip = $state(-1);

  async function loadChips() {
    try {
      data = await api.chips();
    } catch {
      /* keep last good snapshot */
    }
  }

  onMount(() => {
    loadChips();
    const t = setInterval(loadChips, 2000);
    return () => clearInterval(t);
  });

  const chipList = $derived(data?.chips || []);
  const sg = $derived(data?.suggest || { state: 'idle', activeChip: -1, trialRemainingS: 0, trialDurationS: 60, chipsTried: 0, chipsKept: 0, chipsReverted: 0, maxChips: 10, maxDurationS: 900 });
  const fb = $derived(data?.fallback || { disabled: false, armed: false, abnormalBoots: 0, threshold: 3, lastResetReason: '' });
  const suggestRunning = $derived(sg.state === 'trial');
  const weakCount = $derived(chipList.filter(c => (c.err10mPct ?? 0) >= 2 || (c.err1mPct ?? 0) >= 2).length);
  const tunedCount = $derived(chipList.filter(c => (c.offsetSteps ?? 0) !== 0).length);

  const banks = $derived.by(() => {
    const out = [];
    for (let start = 0; start < chipList.length; start += 10) {
      out.push({
        label: `Bank ${start / 10 + 1} (#${String(start + 1).padStart(2, '0')}–#${String(Math.min(start + 10, chipList.length)).padStart(2, '0')})`,
        items: chipList.slice(start, start + 10),
      });
    }
    return out;
  });

  function errClass(c) {
    const e = Math.max(Number(c.err1mPct) || 0, Number(c.err10mPct) || 0);
    if (e >= 5) return 'crit';
    if (e >= 2) return 'warn';
    if (e >= 1) return 'mid';
    return 'ok';
  }

  function errTextClass(v) {
    const n = Number(v) || 0;
    if (n >= 5) return 't-crit';
    if (n >= 2) return 't-warn';
    if (n >= 1) return 't-mid';
    return 't-ok';
  }

  function fmtFreq(v) {
    const n = Number(v) || 0;
    return Number.isInteger(n) ? n.toFixed(0) : n.toFixed(2).replace(/0$/, '');
  }

  function fmtOff(v) {
    const n = Number(v) || 0;
    if (Math.abs(n) < 0.01) return 'stock';
    return (n > 0 ? '+' : '') + fmtFreq(n);
  }

  async function sendAction(body, okMsg, chipIdx = -1) {
    busy = true;
    busyChip = chipIdx;
    try {
      data = await api.postChips(body);
      if (okMsg) toast(okMsg);
    } catch (e) {
      toast(e.message || 'Chip tuning request failed', 'err');
    } finally {
      busy = false;
      busyChip = -1;
    }
  }

  const stepChip = (c, dir) => sendAction({ action: 'step', chip: c.chip, dir }, `Chip #${c.chip + 1} ${dir < 0 ? '−' : '+'}${data?.stepMhz ?? 6.25} MHz`, c.chip);
  const resetChip = (c) => sendAction({ action: 'reset', chip: c.chip }, `Chip #${c.chip + 1} reset to stock`, c.chip);
  const resetAll = () => sendAction({ action: 'reset_all' }, 'All chips reset to stock frequency');
  const startSuggest = () => sendAction({ action: 'suggest_run' }, 'Suggest trial started (60 s per chip)');
  const stopSuggest = () => sendAction({ action: 'suggest_stop' }, 'Suggest stopped and active trial reverted');
</script>

<div class="grid g4">
  <div class="card stat">
    <div class="lbl">Chips</div>
    <div class="v" data-testid="chip-count">{chipList.length || expected}<small>/ {expected}</small></div>
    <div class="mute small">{tunedCount} tuned · {weakCount} ≥ 2% err</div>
  </div>
  <div class="card stat c-blue">
    <div class="lbl">Board hashrate</div>
    <div class="v">{gh(i.hashRate)}</div>
    <div class="mute small">expected {gh(i.expectedHashrate)}</div>
  </div>
  <div class="card stat c-ice">
    <div class="lbl">Board sensors</div>
    <div class="v">{Number(i.temp || 0).toFixed(1)}<small>°C</small></div>
    <div class="mute small">2nd {Number(i.temp2 || 0).toFixed(1)} °C · trip 80 °C</div>
  </div>
  <div class="card stat c-gold">
    <div class="lbl">Chain HW error</div>
    <div class="v" data-testid="chain-err">{data ? Number(data.chainErr1mPct || 0).toFixed(1) : '—'}<small>%</small></div>
    <div class="mute small">10m avg {data ? Number(data.chainErr10mPct || 0).toFixed(1) + '%' : '—'} · shared {(Number(data?.sharedVoltageMv || i.coreVoltage || 11000) / 1000).toFixed(2)} V</div>
  </div>
</div>

<section class="card c-cyan" data-testid="chips-panel">
  <div class="row wrap">
    <div>
      <div class="row gap8">
        <h2>Per-Chip Frequency Tuning</h2>
        <span class="badge safe">STEP {data?.stepMhz ?? 6.25} MHz</span>
        <span class="badge muted">CLAMP {fmtFreq(data?.minFreqMhz ?? 350)}–{fmtFreq(data?.maxFreqMhz ?? 525)} MHz</span>
      </div>
      <div class="mute small">
        Lower frequency on high-error chips while clean chips keep full speed.
        <b>Shared voltage rail:</b> all 30 BM1370 chips share one ~{(Number(data?.sharedVoltageMv || i.coreVoltage || 11000) / 1000).toFixed(1)} V supply, so only per-chip frequency can be adjusted (not per-chip voltage).
      </div>
    </div>
    <span class="sp"></span>
    <div class="row gap8">
      {#if suggestRunning}
        <button class="danger" disabled={busy} onclick={stopSuggest} data-testid="btn-suggest-stop">Stop Suggest</button>
      {:else}
        <button class="pri" disabled={busy || !data?.ready} onclick={startSuggest} data-testid="btn-suggest-run">Suggest</button>
      {/if}
      <button class="ghost" disabled={busy || (!data?.hasOffsets && !fb.disabled)} onclick={resetAll} data-testid="btn-reset-all">Reset All</button>
    </div>
  </div>

  {#if fb.disabled}
    <div class="banner warn-banner" data-testid="fallback-banner">
      <b>Safety fallback active:</b> saved per-chip offsets were disabled on boot after {fb.abnormalBoots} abnormal restarts within 5 minutes of applying offsets (last reset: {fb.lastResetReason || 'unknown'}). Chips are running at stock global frequency ({fmtFreq(data?.globalFreqMhz ?? 500)} MHz). Adjust a chip or click <b>Reset All</b> to clear this notice.
    </div>
  {/if}

  {#if suggestRunning || sg.state === 'done' || sg.state === 'stopped'}
    <div class="suggest-box" class:active={suggestRunning} data-testid="suggest-status">
      <div class="row wrap">
        <div class="row gap8">
          <span class="badge" class:ok={sg.state === 'done'} class:exp={suggestRunning} class:muted={sg.state === 'stopped'}>
            {suggestRunning ? 'SUGGEST RUNNING' : sg.state === 'done' ? 'SUGGEST COMPLETE' : 'SUGGEST STOPPED'}
          </span>
          {#if suggestRunning && sg.activeChip >= 0}
            <span class="small">Testing <b>Chip #{String(sg.activeChip + 1).padStart(2, '0')}</b> · <b class="mono">{sg.trialRemainingS}s</b> left in 60s trial</span>
          {:else if sg.state === 'done'}
            <span class="small">Finished ({sg.doneReason === 'no_candidates' ? 'no chips ≥ 2% remaining' : sg.doneReason === 'chip_cap' ? '10-chip cap reached' : sg.doneReason === 'time_cap' ? '15-min cap reached' : sg.doneReason})</span>
          {:else}
            <span class="small">Stopped by user; active trial reverted.</span>
          {/if}
        </div>
        <span class="sp"></span>
        <div class="mono small">
          Tried <b>{sg.chipsTried}/{sg.maxChips}</b> · Kept <b class="t-ok">{sg.chipsKept}</b> · Reverted <b class="t-warn">{sg.chipsReverted}</b>
          {#if sg.lastChip >= 0 && sg.lastResult}
            · Last: #{String(sg.lastChip + 1).padStart(2, '0')} {sg.lastResult} ({Number(sg.lastBeforePct).toFixed(1)}% → {Number(sg.lastAfterPct).toFixed(1)}%)
          {/if}
        </div>
      </div>
      {#if suggestRunning}
        <div class="prog-track">
          <div class="prog-fill" style="width:{Math.min(100, Math.max(4, ((sg.trialDurationS - sg.trialRemainingS) / Math.max(1, sg.trialDurationS)) * 100))}%"></div>
        </div>
      {/if}
    </div>
  {/if}

  <div class="legend">
    <span><i class="dot ok"></i>&lt; 1% clean</span>
    <span><i class="dot mid"></i>1–2% mild</span>
    <span><i class="dot warn"></i>2–5% weak</span>
    <span><i class="dot crit"></i>≥ 5% high error</span>
    <span class="sp"></span>
    <span class="mute small">Global: <b class="mono">{fmtFreq(data?.globalFreqMhz ?? i.frequency ?? 500)} MHz</b> · Offsets persist in NVS</span>
  </div>

  {#if chipList.length}
    {#each banks as bank}
      <div class="bank-lbl">{bank.label}</div>
      <div class="chips">
        {#each bank.items as c}
          <div class="chip {errClass(c)}" class:trial={suggestRunning && sg.activeChip === c.chip} class:tuned={(c.offsetSteps ?? 0) !== 0} data-testid="chip-tile-{c.chip}">
            <div class="chip-top">
              <span class="id">#{String(c.chip + 1).padStart(2, '0')}</span>
              <span class="off mono" class:off-mod={(c.offsetSteps ?? 0) !== 0}>{fmtOff(c.offsetMhz)}</span>
            </div>
            <div class="freq mono">{fmtFreq(c.targetMhz ?? c.freqMhz)}<small>MHz</small></div>
            <div class="errs mono">
              <span class={errTextClass(c.err1mPct)} title="1-minute rolling HW error rate">1m {Number(c.err1mPct || 0).toFixed(1)}%</span>
              <span class="sep">·</span>
              <span class={errTextClass(c.err10mPct)} title="10-minute rolling HW error rate">10m {Number(c.err10mPct || 0).toFixed(1)}%</span>
            </div>
            <div class="share mono mute">{Number(c.hashSharePct || 0).toFixed(1)}% share</div>
            <div class="ctl">
              <button class="cbtn" title="Lower 6.25 MHz" disabled={busy || suggestRunning || (c.targetMhz ?? c.freqMhz) <= (data?.minFreqMhz ?? 350) + 0.01} onclick={() => stepChip(c, -1)}>−</button>
              <button class="cbtn rst" title="Reset chip to stock" disabled={busy || suggestRunning || (c.offsetSteps ?? 0) === 0} onclick={() => resetChip(c)}>↺</button>
              <button class="cbtn" title="Raise 6.25 MHz" disabled={busy || suggestRunning || (c.targetMhz ?? c.freqMhz) >= (data?.maxFreqMhz ?? 525) - 0.01} onclick={() => stepChip(c, 1)}>+</button>
            </div>
          </div>
        {/each}
      </div>
    {/each}
  {:else}
    <div class="mute" style="margin-top:12px">Waiting for per-chip stats… Data appears once the 30-chip chain is hashing.</div>
  {/if}
</section>

<style>
.g4{grid-template-columns:repeat(4,minmax(0,1fr))}@media (max-width:760px){.g4{grid-template-columns:repeat(2,minmax(0,1fr))}}
.wrap{flex-wrap:wrap;gap:10px}.gap8{gap:8px;align-items:center}
.badge{font:700 10px var(--ui);letter-spacing:.08em;padding:3px 7px;border-radius:999px;border:1px solid var(--line2)}
.badge.exp{color:#ffd08a;background:#ffb54722;border-color:#ffb54766}
.badge.safe{color:#9ad7ff;background:#5ab0ff1c;border-color:#5ab0ff55}
.badge.ok{color:#8bf5be;background:#5cf2a620;border-color:#5cf2a655}
.badge.muted{color:#ffffffaa;background:#ffffff0c;border-color:var(--line2)}
.banner{margin-top:12px;padding:10px 12px;border-radius:10px;font-size:12px;line-height:1.45}
.warn-banner{background:#ff5b2e1f;border:1px solid #ff7a4577;color:#ffd5c4}
.suggest-box{margin-top:12px;padding:10px 12px;border-radius:10px;background:#ffffff06;border:1px solid var(--line2)}
.suggest-box.active{background:#ffb54714;border-color:#ffb54766}
.prog-track{height:5px;border-radius:999px;background:#ffffff14;margin-top:8px;overflow:hidden}
.prog-fill{height:100%;background:linear-gradient(90deg,#f59e0b,#ffd08a);transition:width .4s ease}
.legend{display:flex;flex-wrap:wrap;gap:12px;align-items:center;margin-top:12px;padding:7px 10px;border-radius:9px;background:#ffffff05;font-size:11px;color:#ffffffbb}
.dot{display:inline-block;width:8px;height:8px;border-radius:50%;margin-right:5px;vertical-align:middle}
.dot.ok{background:#3ec98c}.dot.mid{background:#5ab0ff}.dot.warn{background:#ffb547}.dot.crit{background:#ff5b2e}
.bank-lbl{font:700 10px var(--ui);letter-spacing:.12em;text-transform:uppercase;color:var(--mute);margin-top:14px}
.chips{display:grid;grid-template-columns:repeat(5,minmax(0,1fr));gap:8px;margin-top:6px}
@media (max-width:1100px){.chips{grid-template-columns:repeat(3,minmax(0,1fr))}}
@media (max-width:640px){.chips{grid-template-columns:repeat(2,minmax(0,1fr))}}
.chip{border:1px solid var(--line2);border-radius:10px;padding:8px 8px 7px;background:linear-gradient(180deg,#ffffff08,#14171c);display:flex;flex-direction:column;gap:3px}
.chip.ok{background:linear-gradient(180deg,#3ec98c1c,#14171c);border-color:#3ec98c44}
.chip.mid{background:linear-gradient(180deg,#5ab0ff1c,#14171c);border-color:#5ab0ff44}
.chip.warn{background:linear-gradient(180deg,#ffb54728,#14171c);border-color:#ffb54777}
.chip.crit{background:linear-gradient(180deg,#ff4a1c36,#181414);border-color:#ff5b2e88}
.chip.trial{box-shadow:0 0 0 1.5px #ffd08a;border-color:#ffd08a}
.chip-top{display:flex;justify-content:space-between;align-items:center}
.chip .id{font:700 11px var(--ui);letter-spacing:.08em;color:#ffffffcc}
.chip .off{font-size:10px;padding:1px 5px;border-radius:6px;background:#ffffff0d;color:#ffffff88}
.chip .off.off-mod{background:#5ab0ff28;color:#9ad7ff;border:1px solid #5ab0ff55}
.chip .freq{font-size:15px;font-weight:700;color:#fff;margin-top:1px}
.chip .freq small{font-size:10px;font-weight:500;color:#ffffff88;margin-left:3px}
.chip .errs{font-size:10.5px;display:flex;gap:4px;align-items:center}
.chip .sep{color:#ffffff44}
.chip .share{font-size:10px}
.t-ok{color:#8bf5be}.t-mid{color:#9ad7ff}.t-warn{color:#ffd08a}.t-crit{color:#ff8a6b}
.ctl{display:grid;grid-template-columns:1fr auto 1fr;gap:4px;margin-top:5px}
.cbtn{padding:3px 0;font:700 12px var(--ui);border-radius:6px;border:1px solid var(--line2);background:#ffffff0c;color:#fff;cursor:pointer}
.cbtn:hover:not(:disabled){background:#ffffff1c;border-color:#ffffff44}
.cbtn:disabled{opacity:.32;cursor:not-allowed}
.cbtn.rst{padding:3px 7px;font-size:11px;color:#ffffffbb}
button.danger{padding:7px 13px;border-radius:9px;border:1px solid #ff5b2e88;background:#ff5b2e33;color:#ffd5c4;font:700 12px var(--ui);cursor:pointer}
</style>
