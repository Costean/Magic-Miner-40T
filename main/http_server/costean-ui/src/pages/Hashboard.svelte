<script>
  // Hashboard (Magic Miner 40T): 30x BM1370 on one chain. Per-chip hashrate comes from the upstream hashrate monitor.
  // The 40T has no per-chip temperature; the board reports two sensor readings (chip side and the hottest TMP1075).
  import { app } from '../lib/store.svelte.js';
  const i = $derived(app.info || {});
  const chips = $derived(i.hashrateMonitor?.asics || []);
  const expected = $derived(Number(app.asic?.asicCount) || 30);
  const avg = $derived(chips.length ? chips.reduce((a, c) => a + (Number(c.total) || 0), 0) / chips.length : 0);
  const col = c => { const r = avg ? (Number(c.total) || 0) / avg : 0; return r < 0.5 ? 'crit' : r < 0.9 ? 'warn' : 'ok'; };
  const gh = v => (Number(v) || 0) >= 1000 ? ((Number(v) || 0) / 1000).toFixed(2) + ' TH/s' : (Number(v) || 0).toFixed(0) + ' GH/s';
  const sf = $derived(app.mm40t?.safety || {});
</script>
<div class="grid g4">
  <div class="card stat"><div class="lbl">Chips</div><div class="v" data-testid="chip-count">{chips.length || '—'}<small>/ {expected}</small></div><div class="mute small">mining refuses below {expected}</div></div>
  <div class="card stat c-blue"><div class="lbl">Board hashrate</div><div class="v">{gh(i.hashRate)}</div><div class="mute small">expected {gh(i.expectedHashrate)}</div></div>
  <div class="card stat c-ice"><div class="lbl">Chip temp</div><div class="v">{Number(i.temp || 0).toFixed(1)}<small>°C</small></div><div class="mute small">2nd {Number(i.temp2 || 0).toFixed(1)} °C · trip 80 °C</div></div>
  <div class="card stat c-gold"><div class="lbl">Core</div><div class="v">{sf.psuReadbackMv ? (sf.psuReadbackMv / 1000).toFixed(2) : '—'}<small>V</small></div><div class="mute small">set {i.coreVoltage ?? '—'} mV · {i.frequency ?? '—'} MHz</div></div>
</div>
<section class="card c-cyan" data-testid="chip-grid">
  <div class="row"><h2>Chips</h2><span class="sp"></span><span class="mute small">hashrate per chip · errors since boot</span></div>
  {#if chips.length}
  <div class="chips">
    {#each chips as c, n}
      <div class="chip {col(c)}" data-testid="chip-{n}"><div class="id">#{String(n + 1).padStart(2, '0')}</div><div class="h mono">{(Number(c.total) || 0).toFixed(0)}</div><div class="e mono">{c.errorCount ? c.errorCount + ' err' : 'GH/s'}</div></div>
    {/each}
  </div>
  {:else}<div class="mute">No per-chip data yet. It appears once the chain has been enumerated and is hashing.</div>{/if}
</section>
<style>
.g4{grid-template-columns:repeat(4,minmax(0,1fr))}@media (max-width:760px){.g4{grid-template-columns:repeat(2,minmax(0,1fr))}}
.chips{display:grid;grid-template-columns:repeat(10,minmax(0,1fr));gap:8px;margin-top:10px}@media (max-width:760px){.chips{grid-template-columns:repeat(5,minmax(0,1fr))}}
.chip{border:1px solid var(--line2);border-radius:10px;padding:7px 6px;text-align:center;background:linear-gradient(180deg,#d9733a22,#16181d)}
.chip.warn{background:linear-gradient(180deg,#ffb54733,#16181d);border-color:#ffb54788}.chip.crit{background:linear-gradient(180deg,#ff4a1c44,#16181d);border-color:#ff4a1c88}
.chip .id{font:700 9px var(--ui);letter-spacing:.16em;color:#ffffffaa}.chip .h{font-weight:800;font-size:16px}.chip .e{font-size:10px;color:#ffffff99}
</style>
