<script>
  import CosteanStrip from '../components/CosteanStrip.svelte';
  import NeonGauge from '../components/NeonGauge.svelte';
  import Chart from '../components/Chart.svelte';
  import { app, runAction, toast, refresh } from '../lib/store.svelte.js';
  import { ask } from '../lib/confirm.svelte.js';
  import { shutdownView, tripBanner, SHUTDOWN_CONFIRM, SHUTDOWN_STEPS } from '../lib/mm40t.js';
  import { api, fmtDiff, fmtUptime } from '../lib/api.js';
  import { shortHost, tunerPhase, TUNER_GOALS, poolRows, activePool } from '../lib/costean.js';
  let tu = $derived(app.costean?.status?.tuner);
  let tp = $derived(tunerPhase(app.costean?.status));
  const goalLabel = $derived((TUNER_GOALS.find(g => g.id === tu?.goal) || TUNER_GOALS[0]).label);
  const i = $derived(app.info || {});
  const gh = $derived(Number(i.hashRate) || 0);
  const expected = $derived(Number(i.expectedHashrate) || (i.frequency && i.smallCoreCount ? i.frequency * i.smallCoreCount / 1000 : 0));
  const mm = $derived(app.mm40t);
  const eff = $derived(gh > 0 && i.power ? i.power / (gh / 1000) : 0);
  const acc = $derived(Number(i.sharesAccepted) || 0), rej = $derived(Number(i.sharesRejected) || 0);
  const rr = $derived(acc + rej ? rej * 100 / (acc + rej) : 0);
  const rec = $derived(app.trend.slice(-180));
  const tc = v => v == null ? 'var(--mute)' : v >= 70 ? 'var(--crit)' : v >= 63 ? 'var(--warn)' : v >= 55 ? 'var(--ice)' : 'var(--acc)';
  const vc = v => v == null ? 'var(--mute)' : v >= 90 ? 'var(--crit)' : v >= 80 ? 'var(--warn)' : 'var(--acc2)';
  const sv = $derived(shutdownView(mm));
  const banner = $derived(tripBanner(mm, i));
  async function shutDown() {
    const r = await ask('Shut down the hashboard', { detail: SHUTDOWN_CONFIRM, danger: true });
    if (!r.ok) return;
    try { await api.shutdown(); toast('Shutting down: wait for Safe to unplug'); refresh(); } catch (e) { toast('Shut down failed: ' + e.message, 'err'); }
  }
  const status = $derived(!app.info ? '' : sv.active ? (sv.failed ? 'SHUTDOWN FAILED' : sv.standby ? 'SCHEDULED STANDBY' : sv.safe ? 'SAFE TO UNPLUG' : 'SHUTTING DOWN') : mm?.safety?.state === 'cooling' ? 'COOLING AFTER TRIP' : mm?.safety?.state === 'fault' ? 'SAFETY FAULT' : (i.overheat_mode && !mm) ? 'OVERHEAT MODE' : (i.vrTemp >= 90) ? 'VR HOT — CHECK AIRFLOW' : (mm?.safety?.hashboard?.startsWith('off')) ? 'BOARD OFF: NO POOL' : (mm?.safety?.hashboard?.startsWith('idle')) ? 'IDLE: WAITING FOR POOL' : (i.uptimeSeconds < 300) ? 'RAMPING UP' : (expected && gh >= 0.94 * expected) ? 'AT TARGET' : 'BELOW TARGET');
  // Split mode: every pool that takes part (weighted pools and 0 % backups), from poolSplitStats.
  const sp = $derived(i.poolSplitActive ? poolRows(i).filter(r => r.inSplit) : []);
  const split = $derived(sp.length > 0);
  const ap = $derived(activePool(i));   // the pool actually mining now (fallback after a failover)
</script>
{#if app.info}
{#if banner}<div class="card crit" data-testid="trip-banner">⚠ {banner}</div>{/if}
{#if sv.active}
<section class="card sdcard {sv.safe ? 'safe' : sv.failed ? 'failed' : 'busy'}" data-testid="shutdown-card">
  <div class="row"><b class="sdt" data-testid="shutdown-title">{sv.failed ? '⚠ Shutdown failed' : sv.standby ? '⏻ Scheduled standby' + (sv.resume ? ' until ' + sv.resume : '') : sv.safe ? '✓ Safe to unplug' : '⏻ Shutting down…'}</b><span class="sp"></span>
    {#if sv.safe || sv.failed}<button class="pri" data-testid="start-mining" onclick={() => runAction(sv.standby ? 'Restart the miner and mine until the standby window ends' : 'Restart the miner and start mining', () => api.startMining())}>Start mining (restart)</button>{/if}</div>
  {#if !sv.failed && sv.step >= 0}<ol class="sdsteps" data-testid="shutdown-steps">{#each SHUTDOWN_STEPS as s, k}<li class:done={k < sv.step || sv.safe} class:now={k === sv.step && !sv.safe}><span class="dot {k < sv.step || sv.safe ? 'ok' : k === sv.step ? 'warn' : ''}"></span>{s.label}</li>{/each}</ol>{/if}
  <div class="small" data-testid="shutdown-text">{sv.text}</div>
</section>
{/if}
<section class="hero">
  <div class="card gauge" data-testid="gauge">
    <div class="eyebrow">Measured hashrate</div>
    <NeonGauge value={gh} max={Math.max(expected * 1.15, gh || 1)} text={gh >= 1000 ? (gh / 1000).toFixed(2) : gh.toFixed(0)} unit={gh >= 1000 ? 'TH/s' : 'GH/s'} sub={'UP ' + fmtUptime(i.uptimeSeconds).toUpperCase()} />
    <div class="row status"><span class="dot {status === 'AT TARGET' ? 'ok' : 'warn'}"></span><b class={status === 'AT TARGET' ? 'ok' : 'warn'} data-testid="hash-status">{status}</b><span class="sp"></span><span class="mute small">{expected ? (gh / expected * 100).toFixed(1) + '% of ' + (expected / 1000).toFixed(2) + ' TH/s expected' : ''}</span></div>
  </div>
  <div class="vit">
    <div class="card stat"><div class="lbl">Chip</div><div class="v" style:color={tc(i.temp)}>{i.temp?.toFixed(1) ?? '—'}<small>°C</small></div></div>
    <div class="card stat c-blue"><div class="lbl">VR</div><div class="v" style:color={vc(i.vrTemp)}>{i.vrTemp?.toFixed(1) ?? '—'}<small>°C</small></div></div>
    <div class="card stat c-ice"><div class="lbl">Fan</div><div class="v">{i.fanspeed != null ? Math.round(i.fanspeed) : '—'}<small>%</small></div><div class="mute small">{i.fanrpm ?? 0} rpm</div></div>
    <div class="card stat c-blue" data-testid="power-card"><div class="lbl">Power{#if i.powerEstimated} <span class="tag warn" data-testid="power-est">estimated</span>{/if}</div><div class="v" style:color="var(--acc2)">{i.power != null ? Math.round(i.power) : '—'}<small>W</small></div><div class="mute small">{eff ? eff.toFixed(1) + ' J/TH' : ''}{eff && (mm?.psu?.outputMv || i.acInputVoltage) ? ' · ' : ''}{mm?.psu?.outputMv ? (mm.psu.outputMv / 1000).toFixed(2) + ' V out' : ''}{i.acInputVoltage ? ' · ' + Math.round(i.acInputVoltage) + ' V AC' : ''}</div></div>
    <div class="card stat"><div class="lbl">Core volt</div><div class="v">{i.coreVoltageActual != null ? Math.round(i.coreVoltageActual) : "—"}<small>mV</small></div><div class="mute small">requested {i.coreVoltage ?? '—'} mV</div></div>
    <div class="card stat c-cyan"><div class="lbl">Applied / set MHz</div><div class="v">{i.actualFrequency != null ? Math.round(i.actualFrequency) : '—'}<small>/ {i.frequency ?? '—'}</small></div><div class="mute small">errors {Number(i.errorPercentage || 0).toFixed(2)}%</div></div>
  </div>
</section>
<CosteanStrip />

{#if tu?.enabled && !app.mm40t}
<section class="card c-cyan tuner-chip" data-testid="tuner-chip">
  <div class="cell">
    <div class="eyebrow">Auto-tune</div>
    <div class="row"><span class="tag {tp.level === 'warn' ? 'warn' : 'ok'}">{tp.pill}</span><span class="mute small">{goalLabel}</span></div>
  </div>
  <div class="cell"><div class="eyebrow">Point</div><div class="big mono">{tu.trialMhz}<small> MHz</small></div><div class="mute small mono">{tu.trialMv} mV</div></div>
  <div class="cell"><div class="eyebrow">Efficiency</div><div class="big mono" style="color:var(--acc2)">{tu.jth?.toFixed(1)}<small> J/TH</small></div><div class="mute small">{tu.ghs ? (tu.ghs / 1000).toFixed(2) + ' TH/s' : ''}</div></div>
  <div class="cell grow"><div class="eyebrow">Best so far</div>
    <div class="small">{#if tu.best}<b class="mono">{tu.best.mhz} MHz @ {tu.best.mv} mV</b> · {tu.best.jth?.toFixed(1)} J/TH{:else}Still searching{/if}</div>
    <div class="mute small">{tu.note}</div>
    <a class="mute small" href="#/power">Open Power &amp; Tuning</a>
  </div>
</section>
{/if}
<section class="grid g2">
  <div class="card c-ice"><h2>Hash trend</h2><Chart height={190} unit="GH/s" series={[{ name: 'Hashrate', color: '#d9733a', points: rec.map(x => ({ t: x.t, v: x.gh })) }]} /></div>
  <div class="card c-blue"><h2>Temperatures</h2><Chart height={190} unit="°C" series={[{ name: 'Chip', color: '#f59e0b', points: rec.map(x => ({ t: x.t, v: x.chip })) }, { name: 'VR', color: '#d9986a', points: rec.map(x => ({ t: x.t, v: x.vr })) }]} /></div>
</section>
<section class="strip card c-ok" data-testid="dash-stats">
  <div><span class="eyebrow">Best</span><b class="num" style:color="var(--eblue)">{fmtDiff(i.bestDiff)}</b><span class="mute small">session {fmtDiff(i.bestSessionDiff)}</span></div>
  <div><span class="eyebrow">A / R</span><b class="num"><span class="ok">{acc}</span> / {rej}</b><span class="mute small">{#if split}total · {/if}{rr.toFixed(2)}% rej</span>
    {#if split}<span class="mute small mono" data-testid="ar-split">{#each sp as r, k}{k ? ' · ' : ''}<i class="dot p{r.i % 4} sd"></i>{r.accepted}/{r.rejected}{/each}</span>{/if}</div>
  <div><span class="eyebrow">Pool</span>{#if split}<b class="num" data-testid="pool-count">{sp.length} pools</b><span class="mute small">split active{i.poolSplitFailover ? ' · failover' : ''}</span>{:else}<b class="mono small" data-testid="active-pool">{ap ? ap.host + ':' + ap.port : '—'}</b>{#if ap?.tls}<span class="tag ok tlsb" data-testid="active-pool-tls">🔒 {ap.tls}</span>{/if}<span class="mute small" data-testid="active-pool-role">{ap ? 'Pool ' + (ap.id + 1) + ' · ' + ap.role : 'no pool'}{i.poolDifficulty ? ' · diff ' + fmtDiff(i.poolDifficulty) : ''}</span>{#if ap?.splitNote}<span class="warn small" data-testid="active-pool-split-note">{ap.splitNote}</span>{/if}{/if}</div>
  <div><span class="eyebrow">IP address</span><b class="num">{i.ipv4 || '—'}</b></div>
</section>
{#if split}
<section class="card c-cyan pools" data-testid="dash-pools">
  {#each sp as r (r.i)}
    <div class="pr" data-testid="dash-pool-{r.i}">
      <span class="dot p{r.i % 4} sd"></span>
      <span class="hwrap"><b class="mono h" title={r.url}>{r.host}{r.port ? ':' + r.port : ''}</b>{#if r.tls}<span class="tag ok tlsb" data-testid="dash-pool-tls-{r.i}">🔒 {r.tls}</span>{/if}</span>
      <span class="mono g">{r.effective ?? r.weight}%<small> getting</small></span>
      <span class="mono ar"><span class="ok">{r.accepted}</span> / <span class={r.rejected ? 'warn' : ''}>{r.rejected}</span><small> A/R</small></span>
      <span class="pill"><span class="dot {r.healthy ? 'ok' : 'crit'}"></span>{r.healthy ? 'healthy' : 'down'}</span>
      {#if r.backup}<span class="tag">backup</span>{/if}
    </div>
  {/each}
</section>
{/if}
<div class="card row">
  <button class="pri" onclick={() => runAction('Restart miner', () => api.restart(), { danger: true })}>Restart miner…</button>
  {#if mm}<button class="danger" data-testid="shutdown-btn" disabled={sv.active} onclick={shutDown}>⏻ Shut down…</button>{/if}
  <a class="btn" href="#/block">Block Found</a><a class="btn" href="#/power">Power &amp; Tuning</a><a class="btn" href="#/pools">Pools &amp; Split</a>
  <span class="sp"></span><span class="mute small mono">{i.firmwareName || 'Costean OS'} {i.version || ''}</span>
</div>
{:else}<div class="card mute">Connecting to miner…</div>{/if}
<style>
.hero{display:grid;grid-template-columns:minmax(300px,380px) 1fr;gap:14px}.gauge{display:grid;gap:6px}.status{border-top:1px solid var(--line);padding-top:10px}
.vit{display:grid;grid-template-columns:repeat(3,1fr);gap:12px}
.strip{display:grid;grid-template-columns:repeat(4,1fr);gap:12px}.strip>div{display:grid;gap:2px}.strip b{font-size:20px}
.tuner-chip{display:flex;gap:24px;flex-wrap:wrap;align-items:end;text-decoration:none;color:inherit}.tuner-chip .cell{display:grid;gap:3px}.tuner-chip .grow{flex:1;min-width:220px}.tuner-chip .big small{font:600 13px var(--ui);color:var(--mute)}
.pools{display:grid;gap:8px;padding:10px 16px}.pr{display:grid;grid-template-columns:12px minmax(0,1fr) 110px 110px auto auto;gap:12px;align-items:center}
.pr .h{overflow:hidden;text-overflow:ellipsis;white-space:nowrap;font-size:14px}.pr small{font-size:11px;color:var(--mute);margin-left:4px}.pr .g,.pr .ar{font-weight:800;font-size:14px}
.sd{display:inline-block;width:10px;height:10px;animation:none;box-shadow:none;vertical-align:middle;margin-right:3px}.pr .sd{margin:0;width:12px;height:12px}
@media (max-width:700px){.pr{grid-template-columns:12px 1fr auto;}.pr .g,.pr .ar{grid-column:2}}
@media (max-width:1100px){.hero{grid-template-columns:1fr}.vit{grid-template-columns:repeat(2,1fr)}.strip{grid-template-columns:repeat(2,1fr)}}
.sdcard{display:grid;gap:10px;border-color:var(--warn)}.sdcard.safe{border-color:var(--ok, #5cf2a6)}.sdcard.failed{border-color:var(--crit)}
.sdt{font-size:18px}.sdcard.safe .sdt{color:var(--ok, #5cf2a6)}.sdcard.busy .sdt{color:var(--warn)}.sdcard.failed .sdt{color:var(--crit)}
.sdsteps{display:flex;gap:18px;flex-wrap:wrap;list-style:none;margin:0;padding:0;font-size:13px;color:var(--mute)}.sdsteps li{display:flex;align-items:center;gap:6px}.sdsteps li.done{color:inherit}.sdsteps li.now{color:var(--warn);font-weight:700}
.hwrap{display:flex;align-items:center;gap:8px;min-width:0;overflow:hidden}.hwrap .h{min-width:0}.tlsb{letter-spacing:.1em;font-size:9px;padding:2px 6px;width:fit-content}
</style>
