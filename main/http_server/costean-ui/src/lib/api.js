const headers = { 'Content-Type': 'application/json' };

/** The firmware answers errors as {"message": "..."}; show that text, not the raw JSON. */
export async function errorText(r) {
  const t = await r.text().catch(() => '');
  try { const j = JSON.parse(t); if (j && (j.message || j.error)) return j.message || j.error; } catch { }
  return t || r.statusText || `HTTP ${r.status}`;
}

async function req(path, opts = {}) {
  const r = await fetch(path, { ...opts, headers: { ...headers, ...(opts.headers || {}) } });
  if (!r.ok) throw new Error(await errorText(r));
  const ct = r.headers.get('content-type') || '';
  if (ct.includes('json')) return r.json();
  return r.text();
}

export const api = {
  info: () => req('/api/system/info'),
  asic: () => req('/api/system/asic'),
  scoreboard: () => req('/api/system/scoreboard'),
  statistics: () => req('/api/system/statistics/dashboard').catch(() => null),
  patch: (body) => req('/api/system', { method: 'PATCH', body: JSON.stringify(body) }),
  putPool: (id, body) => req(`/api/system/pools/${id}`, { method: 'PUT', body: JSON.stringify(body) }),
  deletePool: (id) => req(`/api/system/pools/${id}`, { method: 'DELETE' }),
  restart: () => req('/api/system/restart', { method: 'POST' }),
  restartNormal: () => req('/api/system/restart?normal=1', { method: 'POST' }),
  startMining: () => req('/api/system/restart?normal=1&start=1', { method: 'POST' }),   // 40t.3: also overrides a standby window until it ends
  pause: () => req('/api/system/pause', { method: 'POST' }),
  resume: () => req('/api/system/resume', { method: 'POST' }),
  dismissBlock: () => req('/api/system/blockFound/dismiss', { method: 'POST' }),
  shutdown: () => req('/api/costean/shutdown', { method: 'POST' }),   // 40t.17, Magic Miner 40T only
  discordTest: () => req('/api/system/discord/test', { method: 'POST' }),
  costean: () => req('/api/costean'),
  mm40t: () => req('/api/costean/mm40t'),
  patchMm40t: (body) => req('/api/costean', { method: 'PATCH', body: JSON.stringify({ mm40t: body }) }),
  chips: () => req('/api/costean/mm40t/chips'),
  postChips: (body) => req('/api/costean/mm40t/chips', { method: 'POST', body: JSON.stringify(body || {}) }),
  dieTemp: () => req('/api/costean/mm40t/die-temp'),
  dieTempCapture: () => req('/api/costean/mm40t/die-temp/capture'),
  startDieTempCapture: (body) => req('/api/costean/mm40t/die-temp/capture', { method: 'POST', body: JSON.stringify(body || {}) }),
  costeanHistory: () => req('/api/costean/history'),
  patchCostean: (body) => req('/api/costean', { method: 'PATCH', body: JSON.stringify(body) }),
  wwwVersion: () => fetch('/version.json', { cache: 'no-store' }).then(r => r.ok ? r.json() : null).catch(() => null),
  wifiScan: (refresh = false) => req('/api/system/wifi/scan' + (refresh ? '?refresh=1' : ''), { cache: 'no-store' }),
  logs: () => fetch('/api/system/logs').then(r => r.text()),
  events: () => req('/api/costean/events'),
  ota: (file, www = false) => fetch(www ? '/api/system/OTAWWW' : '/api/system/OTA', {
    method: 'POST',
    headers: { 'Content-Type': 'application/octet-stream' },
    body: file,
  }).then(async r => {
    if (!r.ok) throw new Error(await errorText(r));
    // costean.5+ answers JSON {message, version}; older firmware answered plain text
    const t = await r.text().catch(() => '');
    try { return JSON.parse(t); } catch { return { message: t.trim() }; }
  }),
};

export function fmtHash(n) {
  const v = Number(n) || 0;
  if (v >= 1000) return (v / 1000).toFixed(2) + ' TH/s';
  return v.toFixed(1) + ' GH/s';
}

export function fmtDiff(n) {
  const v = Number(n) || 0;
  const units = ['', 'K', 'M', 'G', 'T', 'P', 'E'];
  let i = 0; let x = v;
  while (x >= 1000 && i < units.length - 1) { x /= 1000; i++; }
  return (i === 0 ? x.toFixed(0) : x.toFixed(2)) + units[i];
}

export function fmtUptime(s) {
  s = Number(s) || 0;
  const d = Math.floor(s / 86400), h = Math.floor((s % 86400) / 3600), m = Math.floor((s % 3600) / 60);
  if (d) return `${d}d ${h}h ${m}m`;
  if (h) return `${h}h ${m}m`;
  return `${m}m`;
}
