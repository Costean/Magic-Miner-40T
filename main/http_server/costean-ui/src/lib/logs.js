// Costean OS 1.0.0-40t.6: log parsing, ANSI stripping, wall-clock timestamping & timeline helpers.

const ANSI_RE = /\u001b\[[0-9;?]*[ -/]*[@-~]/g;
// Some serial/buffer captures drop ESC and leave bare SGR tokens like [0;32m or [0m at line boundaries.
const BARE_SGR_RE = /(^|\s)\[(?:0;)?(?:3[0-7]|9[0-7]|0|1)m/g;
const IDF_LINE_RE = /^([EWIDV])\s*\((\d+)\)\s*([^:\s][^:]*?):\s*(.*)$/;
const RESTART_RE = /^-{3,}\s*SYSTEM RESTART\s*-{3,}$/i;

export function stripAnsi(text) {
  if (!text) return '';
  return String(text)
    .replace(/\r/g, '')
    .replace(ANSI_RE, '')
    .replace(BARE_SGR_RE, '$1')
    .replace(/\[0m$/gm, '');
}

export function fmtUptimeMs(ms) {
  const totalSec = Math.max(0, Math.floor((Number(ms) || 0) / 1000));
  const d = Math.floor(totalSec / 86400);
  const h = Math.floor((totalSec % 86400) / 3600);
  const m = Math.floor((totalSec % 3600) / 60);
  const s = totalSec % 60;
  const pad = (n) => String(n).padStart(2, '0');
  const hms = `${pad(h)}:${pad(m)}:${pad(s)}`;
  return d > 0 ? `+${d}d ${hms}` : `+${hms}`;
}

export function fmtWallTime(epochMs, timeZone = 'UTC', tzOffsetMin = 0) {
  if (!Number.isFinite(epochMs) || epochMs <= 0) return '';
  const d = new Date(epochMs);
  if (timeZone) {
    try {
      return new Intl.DateTimeFormat('en-US', {
        timeZone,
        month: 'short',
        day: '2-digit',
        hour: '2-digit',
        minute: '2-digit',
        second: '2-digit',
        hour12: false,
      }).format(d);
    } catch {
      // fall through to fixed offset formatting
    }
  }
  const shifted = new Date(epochMs + (Number(tzOffsetMin) || 0) * 60000);
  const months = ['Jan','Feb','Mar','Apr','May','Jun','Jul','Aug','Sep','Oct','Nov','Dec'];
  const pad = (n) => String(n).padStart(2, '0');
  return `${months[shifted.getUTCMonth()]} ${pad(shifted.getUTCDate())}, ${pad(shifted.getUTCHours())}:${pad(shifted.getUTCMinutes())}:${pad(shifted.getUTCSeconds())}`;
}

export function levelFromChar(ch) {
  switch (ch) {
    case 'E': return 'error';
    case 'W': return 'warn';
    case 'I': return 'info';
    case 'D': return 'debug';
    case 'V': return 'verbose';
    default:  return 'info';
  }
}

export function categorizeTag(tag) {
  const t = (tag || '').toLowerCase();
  if (t.includes('stratum') || t.includes('protocol_coordinator') || t.includes('pool')) return 'pool';
  if (t.includes('sched') || t.includes('standby')) return 'schedule';
  if (t.includes('mm40t') || t.includes('thermal') || t.includes('power') || t.includes('psu') || t.includes('fan') || t.includes('safety')) return 'safety';
  if (t.includes('wifi') || t.includes('eth') || t.includes('net') || t.includes('rpc_wrap') || t.includes('http') || t.includes('sntp')) return 'network';
  if (t.includes('asic') || t.includes('job') || t.includes('hashrate')) return 'asic';
  return 'system';
}

function resolveCurrentBootEpochS(meta) {
  if (!meta) return 0;
  if (meta.bootEpochS && meta.bootEpochS >= 1700000000) return meta.bootEpochS;
  if (meta.clockValid && meta.nowUtc >= 1700000000 && meta.uptimeMs >= 0) {
    return Math.floor(meta.nowUtc - meta.uptimeMs / 1000);
  }
  return 0;
}

/**
 * Parse raw /api/system/logs text into structured rows with ANSI stripped and wall-clock timestamps.
 * Splits on "--- SYSTEM RESTART ---" so previous-boot lines are never misattributed to the current boot.
 */
export function parseLogText(rawText, meta = {}) {
  const clean = stripAnsi(rawText || '');
  if (!clean.trim()) return [];

  const rawLines = clean.split('\n');
  // Group lines into boot segments separated by --- SYSTEM RESTART ---
  const segGroups = [[]];
  for (const line of rawLines) {
    const trimmed = line.trim();
    if (!trimmed) continue;
    if (RESTART_RE.test(trimmed)) {
      segGroups.push([]);
    } else {
      segGroups[segGroups.length - 1].push(line);
    }
  }

  const timeZone = meta.timeZone || 'UTC';
  const tzOffsetMin = Number(meta.tzOffsetMin) || 0;
  const curBootEpochS = resolveCurrentBootEpochS(meta);
  const metaSegs = Array.isArray(meta.segments) ? meta.segments : [];
  const totalGroups = segGroups.length;

  const rows = [];
  let rowId = 0;

  for (let g = 0; g < totalGroups; g++) {
    const isCurrentBoot = (g === totalGroups - 1);
    if (g > 0) {
      rows.push({
        id: ++rowId,
        kind: 'restart',
        isCurrentBoot,
        label: isCurrentBoot ? 'System restart — current boot' : 'System restart',
      });
    }

    // Align metaSegs from the end (newest segment corresponds to last group)
    const metaIdx = metaSegs.length - (totalGroups - g);
    const segMeta = (metaIdx >= 0 && metaIdx < metaSegs.length) ? metaSegs[metaIdx] : null;
    let segBootEpochS = 0;
    if (isCurrentBoot) {
      segBootEpochS = curBootEpochS || (segMeta && segMeta.bootEpochS >= 1700000000 ? segMeta.bootEpochS : 0);
    } else if (segMeta && segMeta.bootEpochS >= 1700000000) {
      segBootEpochS = segMeta.bootEpochS;
    }

    for (const line of segGroups[g]) {
      const m = IDF_LINE_RE.exec(line.trim());
      if (m) {
        const level = levelFromChar(m[1]);
        const uptimeMs = Number(m[2]);
        const tag = m[3].trim();
        const message = m[4];
        const category = categorizeTag(tag);
        const isShare = (tag === 'asic_result');

        let timeText = '';
        let timeSynced = false;
        let epochMs = 0;

        if (segBootEpochS >= 1700000000) {
          epochMs = segBootEpochS * 1000 + uptimeMs;
          timeText = fmtWallTime(epochMs, timeZone, tzOffsetMin);
          timeSynced = true;
        } else {
          timeText = `up ${fmtUptimeMs(uptimeMs)}`;
          timeSynced = false;
        }

        rows.push({
          id: ++rowId,
          kind: 'log',
          level,
          uptimeMs,
          epochMs,
          timeText,
          timeSynced,
          isCurrentBoot,
          prevBoot: !isCurrentBoot,
          tag,
          category,
          isShare,
          message,
          raw: line,
        });
      } else {
        rows.push({
          id: ++rowId,
          kind: 'raw',
          level: 'info',
          uptimeMs: 0,
          epochMs: 0,
          timeText: '',
          timeSynced: false,
          isCurrentBoot,
          prevBoot: !isCurrentBoot,
          tag: '',
          category: 'system',
          isShare: false,
          message: line,
          raw: line,
        });
      }
    }
  }

  return rows;
}

export function formatEventRow(ev, meta = {}) {
  const timeZone = meta.timeZone || 'UTC';
  const tzOffsetMin = Number(meta.tzOffsetMin) || 0;
  const curBootId = Number(meta.bootId) || 0;
  const curBootEpochS = resolveCurrentBootEpochS(meta);
  const prevBoot = curBootId > 0 && ev.bootId > 0 && ev.bootId < curBootId;

  let epochMs = 0;
  if (ev.epochS && ev.epochS >= 1700000000) {
    epochMs = ev.epochS * 1000;
  } else if (!prevBoot && curBootEpochS >= 1700000000 && ev.uptimeMs >= 0) {
    epochMs = curBootEpochS * 1000 + ev.uptimeMs;
  }

  return {
    ...ev,
    prevBoot,
    epochMs,
    timeSynced: epochMs > 0,
    timeText: epochMs > 0 ? fmtWallTime(epochMs, timeZone, tzOffsetMin) : `up ${fmtUptimeMs(ev.uptimeMs)}`,
  };
}

export function filterParsedLogs(rows, opts = {}) {
  const level = opts.level || 'all';       // 'all' | 'warn' | 'error'
  const category = opts.category || 'all'; // 'all' | 'pool' | 'schedule' | 'safety' | 'network' | 'asic' | 'system'
  const showShares = Boolean(opts.showShares);
  const q = (opts.search || '').trim().toLowerCase();

  let hiddenShares = 0;
  let totalLogLines = 0;
  const visible = [];

  for (const r of rows) {
    if (r.kind === 'restart') {
      visible.push(r);
      continue;
    }
    totalLogLines++;
    if (r.isShare && !showShares) {
      hiddenShares++;
      continue;
    }
    if (level === 'error' && r.level !== 'error') continue;
    if (level === 'warn' && r.level !== 'error' && r.level !== 'warn') continue;
    if (category !== 'all' && r.category !== category) continue;
    if (q) {
      const hay = `${r.tag} ${r.message}`.toLowerCase();
      if (!hay.includes(q)) continue;
    }
    visible.push(r);
  }

  return { visible, hiddenShares, totalLogLines };
}

export function buildLogExport(events, rows, meta = {}) {
  const tz = meta.timeZone || 'UTC';
  const out = [];
  out.push(`Costean OS Diagnostics Log (Time zone: ${tz})`);
  if (meta.clockValid && meta.nowUtc) {
    out.push(`Exported: ${fmtWallTime(meta.nowUtc * 1000, tz, meta.tzOffsetMin)}`);
  }
  out.push('');
  out.push('=== EVENT TIMELINE ===');
  if (!events || !events.length) {
    out.push('(no events recorded)');
  } else {
    for (const rawEv of events) {
      const ev = formatEventRow(rawEv, meta);
      const bootTag = ev.prevBoot ? ' [prev boot]' : '';
      out.push(`[${ev.timeText}]${bootTag} [${(ev.severity || 'info').toUpperCase()}] [${ev.category || 'system'}] ${ev.message}`);
    }
  }
  out.push('');
  out.push('=== SYSTEM LOGS ===');
  for (const r of rows) {
    if (r.kind === 'restart') {
      out.push('--- SYSTEM RESTART ---');
    } else if (r.kind === 'log') {
      const bootTag = r.prevBoot ? ' [prev boot]' : '';
      out.push(`[${r.timeText}]${bootTag} [${r.level.toUpperCase()}] ${r.tag}: ${r.message}`);
    } else {
      out.push(r.message);
    }
  }
  return out.join('\n') + '\n';
}
