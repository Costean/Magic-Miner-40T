<script>
  import { onMount } from 'svelte';
  import { app, toast } from '../lib/store.svelte.js';
  import { api } from '../lib/api.js';
  import {
    parseLogText,
    formatEventRow,
    filterParsedLogs,
    buildLogExport,
  } from '../lib/logs.js';

  let rawLogs = $state('');
  let meta = $state({
    nowUtc: 0,
    uptimeMs: 0,
    clockValid: false,
    timeZone: '',
    tzOffsetMin: 0,
    bootId: 0,
    bootEpochS: 0,
    segments: [],
    events: [],
  });
  let loading = $state(false);
  let autoRefresh = $state(false);
  let lastLoadedAt = $state('');

  // Timeline filter
  let evCat = $state('all');

  // Log filters — hide high-volume asic_result share lines by default
  let logLevel = $state('all');
  let logCat = $state('all');
  let logSearch = $state('');
  let showShares = $state(false);

  const i = $derived(app.info || {});

  async function loadAll(silent = false) {
    loading = true;
    try {
      const [evRes, logRes] = await Promise.all([
        api.events().catch(() => null),
        api.logs(),
      ]);
      if (evRes && typeof evRes === 'object') {
        meta = evRes;
      }
      rawLogs = logRes || '';
      const now = new Date();
      lastLoadedAt = now.toTimeString().slice(0, 8);
    } catch (e) {
      if (!silent) toast(e.message || 'Failed to load logs', 'err');
    } finally {
      loading = false;
    }
  }

  onMount(() => {
    loadAll(true);
  });

  $effect(() => {
    if (!autoRefresh) return;
    const t = setInterval(() => loadAll(true), 10000);
    return () => clearInterval(t);
  });

  const timeline = $derived.by(() => {
    const list = Array.isArray(meta.events) ? meta.events : [];
    const formatted = list.map((ev) => formatEventRow(ev, meta)).reverse(); // newest first
    if (evCat === 'all') return formatted;
    if (evCat === 'pool') return formatted.filter((e) => e.category === 'pool' || e.category === 'failover');
    return formatted.filter((e) => e.category === evCat);
  });

  const parsedLogs = $derived.by(() => parseLogText(rawLogs, meta));

  const filtered = $derived.by(() =>
    filterParsedLogs(parsedLogs, {
      level: logLevel,
      category: logCat,
      search: logSearch,
      showShares,
    })
  );

  function downloadLogs() {
    const text = buildLogExport(meta.events || [], parsedLogs, meta);
    const blob = new Blob([text], { type: 'text/plain;charset=utf-8' });
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = `costean-logs-${new Date().toISOString().slice(0, 19).replace(/[:T]/g, '-')}.txt`;
    document.body.appendChild(a);
    a.click();
    a.remove();
    URL.revokeObjectURL(url);
  }

  function sevClass(sev) {
    if (sev === 'error') return 'crit';
    if (sev === 'warn') return 'warn';
    return 'ok';
  }
</script>

<div class="grid" style="gap:14px">
  <div class="card">
    <h2>Diagnostics</h2>
    <div class="grid g3">
      <div><div class="mute small">Free heap</div><b class="mono">{i.freeHeap ?? '—'}</b></div>
      <div><div class="mute small">Core voltage (actual)</div><b class="mono">{i.coreVoltageActual ?? i.coreVoltage ?? '—'} mV</b></div>
      <div><div class="mute small">Last restart reason</div><b class="mono {i.lastResetUnexpected ? 'crit' : ''}" data-testid="reset-reason">{i.lastResetReason ?? i.resetReason ?? '—'}{i.lastResetPhase ? ` · while ${i.lastResetPhase}` : ''}</b></div>
      <div><div class="mute small">Boots / quick resets</div><b class="mono" data-testid="boot-count">{i.bootCount ?? '—'} / {i.quickResets ?? 0}{i.safeMode ? ' · SAFE MODE' : ''}</b></div>
      <div><div class="mute small">Wi-Fi</div><b class="mono" data-testid="wifi-diag">{i.wifiStatus || '—'}{i.wifiNote && i.wifiNote !== i.wifiStatus ? ` · Wi-Fi: ${i.wifiNote}` : ''}{i.wifiRadio === 'failed' ? ` · radio ${i.wifiRadioError || 'failed'}` : ''}{i.wifiFailReason ? ` · last error ${i.wifiFailReason}` : ''}</b></div>
      <div><div class="mute small">Uptime</div><b class="mono">{i.uptimeSeconds != null ? Math.floor(i.uptimeSeconds / 60) + ' min' : '—'}</b></div>
      <div><div class="mute small">Settings storage</div><b class="mono {i.nvsWriteErrors ? 'crit' : ''}" data-testid="nvs-health">{i.nvsWriteErrors ? `${i.nvsWriteErrors} write errors` : 'ok'}{i.nvsFreeEntries != null ? ` · ${i.nvsFreeEntries} free entries` : ''}</b></div>
    </div>
    {#if i.lastResetUnexpected && i.lastResetWifi}<div class="mute small" style="margin-top:8px">Wi-Fi status when it happened: <span class="mono">{i.lastResetWifi}</span></div>{/if}
  </div>

  <!-- Event Timeline -->
  <div class="card c-gold" data-testid="event-timeline-card">
    <div class="row" style="flex-wrap:wrap;gap:8px;align-items:center;margin-bottom:10px">
      <h2 style="margin:0">Event Timeline</h2>
      {#if meta.timeZone}
        <span class="pill small mono" data-testid="logs-timezone">{meta.timeZone}{meta.clockValid ? '' : ' · clock unsynced'}</span>
      {/if}
      <span class="sp"></span>
      <label class="row small mute" style="gap:5px;cursor:pointer">
        <input type="checkbox" style="width:auto;margin:0" bind:checked={autoRefresh} data-testid="logs-autorefresh" />
        Auto-refresh (10s)
      </label>
      <button onclick={() => loadAll(false)} disabled={loading} data-testid="logs-refresh">{loading ? 'Loading…' : 'Refresh'}</button>
      <button onclick={downloadLogs} disabled={!rawLogs && !(meta.events && meta.events.length)} data-testid="logs-download">Download .txt</button>
    </div>

    <div class="row" style="flex-wrap:wrap;gap:6px;margin-bottom:10px" data-testid="timeline-filters">
      {#each [['all','All'],['pool','Pool & Failover'],['schedule','Schedule & Standby'],['safety','Safety'],['system','System']] as [k, lbl]}
        <button class="chip {evCat === k ? 'on' : ''}" onclick={() => evCat = k}>{lbl}</button>
      {/each}
      <span class="sp"></span>
      <span class="mute small mono">{timeline.length} event{timeline.length === 1 ? '' : 's'}{lastLoadedAt ? ` · updated ${lastLoadedAt}` : ''}</span>
    </div>

    {#if timeline.length === 0}
      <div class="mute small" style="padding:10px 0">No timeline events recorded yet for this filter.</div>
    {:else}
      <div class="tl" data-testid="event-timeline-list">
        {#each timeline as ev (ev.seq)}
          <div class="tl-row">
            <span class="tl-dot {sevClass(ev.severity)}"></span>
            <span class="tl-time mono small">{ev.timeText}</span>
            {#if ev.prevBoot}<span class="pill small mute">prev boot</span>{/if}
            <span class="pill small tl-cat">{ev.category}</span>
            <span class="tl-msg">{ev.message}</span>
          </div>
        {/each}
      </div>
    {/if}
  </div>

  <!-- System Logs -->
  <div class="card c-blue" data-testid="system-logs-card">
    <div class="row" style="flex-wrap:wrap;gap:8px;align-items:center;margin-bottom:10px">
      <h2 style="margin:0">System Logs</h2>
      <span class="mute small mono" data-testid="logs-counts">
        Showing {filtered.visible.filter(r => r.kind !== 'restart').length} of {filtered.totalLogLines} lines
        {#if filtered.hiddenShares > 0}· {filtered.hiddenShares} share log{filtered.hiddenShares === 1 ? '' : 's'} hidden{/if}
      </span>
      <span class="sp"></span>
      <label class="row small" style="gap:6px;cursor:pointer" data-testid="toggle-shares">
        <input type="checkbox" style="width:auto;margin:0" bind:checked={showShares} />
        Show share logs (asic_result)
      </label>
    </div>

    <div class="row" style="flex-wrap:wrap;gap:6px;margin-bottom:10px" data-testid="log-filters">
      {#each [['all','All levels'],['warn','Warnings+'],['error','Errors']] as [k, lbl]}
        <button class="chip {logLevel === k ? 'on' : ''}" onclick={() => logLevel = k}>{lbl}</button>
      {/each}
      <select bind:value={logCat} style="width:auto;min-width:130px" data-testid="log-cat-select">
        <option value="all">All categories</option>
        <option value="pool">Pool</option>
        <option value="schedule">Schedule</option>
        <option value="safety">Safety / Power</option>
        <option value="network">Network</option>
        <option value="asic">ASIC / Jobs</option>
        <option value="system">System</option>
      </select>
      <input
        type="search"
        bind:value={logSearch}
        placeholder="Search tag or message…"
        style="flex:1;min-width:180px"
        data-testid="log-search"
      />
    </div>

    <div class="log-box mono small" data-testid="log-viewer">
      {#if !rawLogs}
        <div class="mute" style="padding:12px">No log lines loaded yet. Click Refresh to fetch logs.</div>
      {:else if filtered.visible.length === 0}
        <div class="mute" style="padding:12px">No log lines match the current filters.</div>
      {:else}
        {#each filtered.visible as r (r.id)}
          {#if r.kind === 'restart'}
            <div class="log-restart" data-testid="log-restart-divider">── {r.label} ──</div>
          {:else if r.kind === 'log'}
            <div class="log-line lv-{r.level}">
              <span class="log-t">{r.timeText}{#if r.prevBoot}<span class="mute"> · prev</span>{/if}</span>
              <span class="log-lv">{r.level === 'error' ? 'ERR' : r.level === 'debug' ? 'DBG' : r.level.toUpperCase()}</span>
              <span class="log-tag">{r.tag}</span>
              <span class="log-msg">{r.message}</span>
            </div>
          {:else}
            <div class="log-line"><span class="log-msg">{r.message}</span></div>
          {/if}
        {/each}
      {/if}
    </div>
  </div>
</div>

<style>
  .pill {
    display: inline-block;
    padding: 2px 8px;
    border-radius: 999px;
    background: var(--glass2);
    border: 1px solid var(--line);
    font-size: 11px;
  }
  .chip {
    padding: 4px 10px;
    border-radius: 999px;
    background: var(--glass);
    border: 1px solid var(--line);
    color: var(--mute);
    font-size: 12px;
    cursor: pointer;
  }
  .chip.on {
    background: var(--acc);
    border-color: var(--acc);
    color: #111;
    font-weight: 700;
  }
  .tl {
    display: flex;
    flex-direction: column;
    gap: 6px;
    max-height: 280px;
    overflow: auto;
    padding-right: 4px;
  }
  .tl-row {
    display: flex;
    align-items: center;
    gap: 8px;
    padding: 6px 8px;
    border-radius: 8px;
    background: var(--glass);
    border: 1px solid var(--line);
    flex-wrap: wrap;
  }
  .tl-dot {
    width: 8px;
    height: 8px;
    border-radius: 50%;
    flex-shrink: 0;
  }
  .tl-dot.ok { background: var(--ok); }
  .tl-dot.warn { background: var(--warn); }
  .tl-dot.crit { background: var(--crit); }
  .tl-time {
    color: var(--ice);
    min-width: 132px;
  }
  .tl-cat {
    text-transform: uppercase;
    letter-spacing: .04em;
    color: var(--mute);
  }
  .tl-msg {
    flex: 1;
    min-width: 180px;
  }
  .log-box {
    background: #0b0d10;
    border: 1px solid var(--line);
    border-radius: 10px;
    max-height: 440px;
    overflow: auto;
    padding: 6px 0;
  }
  .log-line {
    display: grid;
    grid-template-columns: 180px 44px 140px 1fr;
    gap: 8px;
    padding: 3px 10px;
    border-bottom: 1px solid #ffffff08;
    align-items: baseline;
  }
  .log-line:hover { background: #ffffff06; }
  .log-t { color: var(--mute); white-space: nowrap; }
  .log-lv { font-weight: 700; color: var(--ok); }
  .log-line.lv-warn .log-lv, .log-line.lv-warn .log-msg { color: var(--warn); }
  .log-line.lv-error .log-lv, .log-line.lv-error .log-msg { color: var(--crit); }
  .log-tag { color: var(--acc2); overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .log-msg { white-space: pre-wrap; word-break: break-word; }
  .log-restart {
    text-align: center;
    padding: 6px 10px;
    margin: 4px 0;
    color: var(--gold);
    background: #f6cb6e12;
    border-top: 1px dashed var(--line2);
    border-bottom: 1px dashed var(--line2);
    font-weight: 600;
  }
  @media (max-width: 720px) {
    .log-line {
      grid-template-columns: 1fr;
      gap: 2px;
      padding: 6px 10px;
    }
  }
</style>
