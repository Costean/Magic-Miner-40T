
function demoEventsAndLogs() {
  // Neutral demo data (pool.example / backup.example) for 1.0.0-40t.6 Diagnostics preview.
  // Anchor: Dec 27, 2026 08:25:00 America/Toronto (UTC-5) = 2026-12-27T13:25:00Z = 1798377900
  const nowUtc = 1798377900;
  const curBootS = nowUtc - 8700;     // current boot ~2h25m ago (06:00 ET)
  const prevBootS = curBootS - 28800; // previous boot ~8h earlier (22:00 ET)
  const tz = (CFG && CFG.schedule && CFG.schedule.timeZone) || 'America/Toronto';
  const events = [
    { seq: 1, bootId: 11, uptimeMs: 1400,     epochS: prevBootS + 1,     severity: 'info',  category: 'system',   code: 'boot',             message: 'Boot #11 (software restart)' },
    { seq: 2, bootId: 11, uptimeMs: 14200,    epochS: prevBootS + 14,    severity: 'info',  category: 'pool',     code: 'pool_connected',   message: 'Connected to pool.example:3333 (primary)' },
    { seq: 3, bootId: 11, uptimeMs: 1800000,  epochS: prevBootS + 1800,  severity: 'info',  category: 'schedule', code: 'profile_change',   message: "Scheduled profile -> power_saving ('Night Eco', 500 MHz / 11000 mV)" },
    { seq: 4, bootId: 11, uptimeMs: 9600000,  epochS: prevBootS + 9600,  severity: 'warn',  category: 'pool',     code: 'pool_dropped',     message: 'Disconnected from pool.example:3333, retrying (up to 8 attempts)' },
    { seq: 5, bootId: 11, uptimeMs: 9614000,  epochS: prevBootS + 9614,  severity: 'info',  category: 'pool',     code: 'pool_reconnected', message: 'Reconnected to pool.example:3333 (primary)' },
    { seq: 6, bootId: 11, uptimeMs: 14400000, epochS: prevBootS + 14400, severity: 'warn',  category: 'pool',     code: 'pool_failover',    message: 'Switched to fallback pool backup.example:3333' },
    { seq: 7, bootId: 11, uptimeMs: 14820000, epochS: prevBootS + 14820, severity: 'info',  category: 'pool',     code: 'pool_primary_back',message: 'Primary pool pool.example:3333 is back, switching from fallback' },
    { seq: 8, bootId: 11, uptimeMs: 21600000, epochS: prevBootS + 21600, severity: 'info',  category: 'schedule', code: 'standby_start',    message: "Standby started ('Overnight Quiet') until 06:00" },
    { seq: 9, bootId: 11, uptimeMs: 28795000, epochS: prevBootS + 28795, severity: 'info',  category: 'schedule', code: 'standby_end',      message: 'Standby ended — restarting to mine' },
    { seq: 10, bootId: 12, uptimeMs: 1200,    epochS: curBootS + 1,      severity: 'info',  category: 'system',   code: 'boot',             message: 'Boot #12 (software restart)' },
    { seq: 11, bootId: 12, uptimeMs: 11500,   epochS: curBootS + 11,     severity: 'info',  category: 'pool',     code: 'pool_connected',   message: 'Connected to pool.example:3333 (primary)' },
    { seq: 12, bootId: 12, uptimeMs: 3600000, epochS: curBootS + 3600,   severity: 'info',  category: 'schedule', code: 'profile_baseline', message: 'Scheduled profile ended -> baseline (600 MHz / 11500 mV)' },
  ];
  const E = '\u001b';
  const logLines = [
    `${E}[0;33mW (28795100) mm40t_power: Scheduled standby over: restarting to mine${E}[0m`,
    '--- SYSTEM RESTART ---',
    `${E}[0;32mI (1200) bitaxe: Costean OS ${FW} started [DEMO]${E}[0m`,
    `${E}[0;32mI (11500) stratum_v1_task: Connected to pool.example:3333 (IPv4)${E}[0m`,
    `${E}[0;32mI (12050) asic_result: ID: 66fe-624, ASIC nr: 3, Core: 16/15, ver: 2007E000 Nonce EADB322C diff 303.6 of 24145.${E}[0m`,
    `${E}[0;32mI (12410) asic_result: ID: 66fe-625, ASIC nr: 11, Core: 4/2, ver: 2007E000 Nonce 19C4A810 diff 812.4 of 24145.${E}[0m`,
    `${E}[0;33mW (4120000) RPC_WRAP: Hosted RPC_Resp [0x126], uid [22607], resp code [12303]${E}[0m`,
    `${E}[0;33mW (4120005) RPC_WRAP: rpc_wifi_sta_get_ap_info: failed, status [12303]${E}[0m`,
    `${E}[0;31mE (6200100) stratum_v1_task: Failed to receive JSON-RPC line, reconnecting (attempt 1/8, backoff 2000 ms)...${E}[0m`,
    `${E}[0;32mI (6203400) stratum_v1_task: Transport initialized, connecting to pool.example:3333 (203.0.113.10)${E}[0m`,
    `${E}[0;32mI (6204100) stratum_v1_task: setup message accepted${E}[0m`,
    `${E}[0;32mI (8695000) mm40t_power: Scheduled profile ended: returning to baseline (600.00 MHz / 11500 mV)${E}[0m`,
    `${E}[0;32mI (8698100) asic_result: ID: 66fe-901, ASIC nr: 7, Core: 9/11, ver: 2007E000 Nonce 9A4402BF diff 421.8 of 24145.${E}[0m`,
    `${E}[0;32mI (8699500) asic_result: ID: 66fe-902, ASIC nr: 22, Core: 1/8, ver: 2007E000 Nonce 4412CC09 diff 1120.5 of 24145.${E}[0m`,
  ];
  return {
    meta: {
      nowUtc,
      uptimeMs: 8700000,
      clockValid: true,
      timeZone: tz,
      tzOffsetMin: -300,
      bootId: 12,
      bootEpochS: curBootS,
      segments: [
        { bootId: 11, startPos: 0, bootEpochS: prevBootS },
        { bootId: 12, startPos: 120, bootEpochS: curBootS },
      ],
      events,
    },
    logs: logLines.join('\n') + '\n',
  };
}

// Mock Bitaxe Gamma 602 (demo board; firmware also supports 601) plus Costean OS /api/costean, serving clearly-labelled DEMO data.
// Never talks to a real device. SCENARIO=normal|failover|throttle|block selects the demo state.
import http from 'node:http'; import fs from 'node:fs'; import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { detectUpdate } from '../src/lib/ota.js';
const __dirname = path.dirname(fileURLToPath(import.meta.url));
const PORT = +process.env.PORT || 8099, ROOT = path.resolve(process.env.DIST || path.join(__dirname, '../dist/axe-os'));
let FW = process.env.FW_VERSION || (process.env.MM40T === '1' ? '1.0.0-40t.7' : '1.2.0-costean.8');
// OTA_NOAPPLY=1 simulates an update that uploads but does not take (the costean.4 report), to preview the failure message
const OTA_NOAPPLY = process.env.OTA_NOAPPLY === '1'; let downUntil = 0, slot = 'ota_0';
const SC = process.env.SCENARIO || 'normal', BLOCK = SC === 'block', FAILOVER = SC === 'failover', THROTTLE = SC === 'throttle', SETUP = SC === 'setup' || SC === 'setupfail' || SC === 'joining' || SC === 'crashed';
let SAFE = SC === 'safemode';
export const writes = [];
// NVS emulation: NVS_FILE keeps settings across a mock "reboot" (kill + start again with the same file).
const NVS_FILE = process.env.NVS_FILE || '';
const loadNvs = () => { try { return NVS_FILE && fs.existsSync(NVS_FILE) ? JSON.parse(fs.readFileSync(NVS_FILE, 'utf8')) : null; } catch { return null; } };
const saveNvs = () => { if (NVS_FILE) fs.writeFileSync(NVS_FILE, JSON.stringify({ S, pools, CFG, passwords, FW, slot })); };
const passwords = {};
const t0 = Date.now(), rnd = (a, b) => a + Math.random() * (b - a);
const S = { primaryPoolIndex: 0, secondaryPoolIndex: process.env.SCENARIO === 'fresh' || process.env.SINGLE === '1' ? 1 : 2, frequency: 525, coreVoltage: 1150, hostname: 'bitaxe-demo', ssid: 'DEMO-WIFI', poolSplitEnabled: process.env.SCENARIO === 'fresh' || process.env.SINGLE === '1' ? 0 : 1, blockFound: BLOCK ? 1 : 0, showNewBlock: BLOCK,
  discordEnabled: 1, discordConfigured: 1, discordWebhookPreview: 'https://discord.com/api/webhooks/12…89/********', discordBlockFound: 1, discordBestDiff: 1, discordOffline: 1, discordOverheat: 1, discordStatusMinutes: 60, autofanspeed: 1, manualFanSpeed: 70, overclockEnabled: 0, invertscreen: 0 };
const POOL = (id, url, port, pct) => ({ id, stratumProtocol: 'SV1', stratumURL: url, stratumPort: port, stratumUser: 'bc1qDEMOdemoDEMO.costean', stratumPassword: '*****', stratumSuggestedDifficulty: 0, stratumExtranonceSubscribe: false, stratumTLS: 0, stratumCert: '', stratumDecodeCoinbase: true, stratumV2ChannelType: 'extended', stratumV2AuthorityPubkey: '', stratumV2RequireAuth: false, splitPercent: pct, tlsConnected: 0, lastError: '' });
// SPLIT2=1: 2 configured pools; the Split page then also shows 2 greyed "not set up" slots (Pool 3, Pool 4)
const pools = process.env.SCENARIO === 'fresh' ? [POOL(0, 'public-pool.io', 3333, 0), POOL(1, 'solo.ckpool.org', 3333, 0)] : process.env.SINGLE === '1' ? [POOL(0, 'east-pool.example', 3333, 0), POOL(1, 'second-pool.example', 7331, 100)] : process.env.SPLIT2 === '1' ? [POOL(0, 'east-pool.example', 3333, 50), POOL(1, 'second-pool.example', 7331, 50)] : [POOL(0, 'demo-pool.example', 3333, 70), POOL(1, 'solo-demo.example', 3333, 30), POOL(2, 'backup-pool.example', 3333, 0)];
const CFG = { profile: 'custom', profiles: {}, limits: { chipTemp: 68, vrTemp: 90, power: 27, psu: 30 }, autotune: { enabled: false, maxSteps: 2, maxErrorPct: 1, maxRejectPct: 1, holdMin: 15, goal: 'efficiency', powerCap: 22 },
  schedule: { enabled: true, tz: 'America/New_York', windows: [
    { on: true, days: 127, start: 1320, end: 420, profile: 'none', lcd: 'dim', name: 'Night screen' },
    { on: true, days: 62, start: 0, end: 360, profile: 'eco', lcd: 'off', name: 'Quiet night' },
    { on: true, days: 62, start: 540, end: 1020, profile: 'eco', lcd: 'normal', name: 'Workday eco' },
    { on: false, days: 65, start: 600, end: 1080, profile: 'stock', lcd: 'normal', name: 'Weekend' }] } };
{ const n = loadNvs(); if (n) { Object.assign(S, n.S); pools.length = 0; pools.push(...n.pools); Object.assign(CFG, n.CFG); Object.assign(passwords, n.passwords || {}); if (n.FW && !process.env.FW_VERSION) FW = n.FW; if (n.slot) slot = n.slot; } }
// editable profiles, same rules as the firmware (board602.cpp / costean_core.cpp)
const DEF = { eco: { mhz: 425, mv: 1100 }, stock: { mhz: 525, mv: 1150 }, turbo: { mhz: 575, mv: 1180 }, user1: { mhz: 525, mv: 1150 }, user2: { mhz: 525, mv: 1150 } };
const DEFNAME = { eco: 'Eco', stock: 'Stock', turbo: 'Turbo', user1: 'Custom 1', user2: 'Custom 2', custom: 'Manual' };
const EDITABLE = ['eco', 'stock', 'turbo', 'user1', 'user2'];
const ed = id => CFG.profiles?.[id] || {};
const pt = id => (ed(id).mhz ? { mhz: ed(id).mhz, mv: ed(id).mv } : { ...DEF[id] });
const available = id => !id.startsWith('user') || !!ed(id).enabled;
const PRESETS = () => ({ eco: pt('eco'), stock: pt('stock'), turbo: pt('turbo'), user1: pt('user1'), user2: pt('user2'), custom: { mhz: Math.round(S.frequency), mv: S.coreVoltage } });
const profileList = () => ['eco', 'stock', 'turbo', 'custom', 'user1', 'user2'].map(id => ({ id, name: ed(id).name || DEFNAME[id], defaultName: DEFNAME[id], ...PRESETS()[id],
  default: id === 'custom' ? PRESETS().custom : DEF[id], editable: id !== 'custom', edited: !!(ed(id).mhz || ed(id).name), enabled: available(id) }));
function patchProfiles(o) {   // returns an error or null; mutates CFG only when everything is valid
  const next = JSON.parse(JSON.stringify(CFG.profiles || {}));
  if (o.profilesReset === true) for (const k of Object.keys(next)) delete next[k];
  for (const [id, j] of Object.entries(o.profiles || {})) {
    if (!EDITABLE.includes(id)) return 'only eco, stock, turbo, user1 and user2 can be edited (Manual is set on Mining & Tuning)';
    let e = j.reset ? {} : { ...(next[id] || {}) };
    if ('mhz' in j || 'mv' in j) { const f = j.mhz ?? e.mhz ?? DEF[id].mhz, v = j.mv ?? e.mv ?? DEF[id].mv;
      if (!Number.isInteger(f) || f < 400 || f > 1000) return 'profile frequency must be 400-1000 MHz';
      if (!Number.isInteger(v) || v < 1000 || v > 1300) return 'profile core voltage must be 1000-1300 mV'; e.mhz = f; e.mv = v; }
    if ('name' in j) { if (typeof j.name !== 'string') return 'profile name must be text';
      if (j.name && (j.name.length > 12 || /["\\]/.test(j.name) || /[^\x20-\x7e]/.test(j.name))) return 'profile name: 1-12 letters, digits or spaces'; if (j.name) e.name = j.name; else delete e.name; }
    if ('enabled' in j) { if (!id.startsWith('user') && !j.enabled) return "Eco, Stock and Turbo can't be turned off"; e.enabled = !!j.enabled; }
    if (Object.keys(e).length) next[id] = e; else delete next[id];
  }
  CFG.profiles = next;
  if (!available(CFG.profile)) CFG.profile = 'custom';
  return null;
}

// MM40T=1: Magic Miner 40T (HQ01, 30x BM1370, YeeGo PSU) with the /api/costean/mm40t performance endpoint. DEMO data only.
const MM40T = process.env.MM40T === '1';
const MP = { power_saving: [500, 11000, 65], balanced: [600, 11500, 65], performance: [675, 11500, 65] };
const PERF = { frequency: 500, coreVoltage: 11000, temptarget: 65, autofanspeed: true, manualFanSpeed: 100, hostname: 'MagicMiner40T' };
if (MM40T) { S.frequency = 500; S.coreVoltage = 11000; S.hostname = PERF.hostname; }
// 40t.2 Schedules tab demo: Night window 22:00-07:00 dim every day, screen timeout 15 min, zone America/Toronto
if (MM40T) { CFG.schedule = { enabled: true, tz: 'America/Toronto', windows: [{ on: true, days: 127, start: 1320, end: 420, profile: 'none', lcd: 'dim', name: 'Night' }] }; S.displayTimeout = 15; }
// 40t.3 standby demo: SCHED=standby adds a "Night standby" window 23:30-07:00; MOCK_CLOCK=HH:MM pins the miner clock
// (local, EST like the other mock times); STANDBY=standby|override|hold|manual shows that standby state.
if (MM40T && process.env.SCHED === 'standby') CFG.schedule.windows.push({ on: true, days: 127, start: 23 * 60 + 30, end: 7 * 60, profile: 'none', lcd: 'normal', power: 'standby', name: 'Night standby' });
const mockLocal = () => {
  const now = Math.floor(Date.now() / 1000), local = now - 5 * 3600, c = process.env.MOCK_CLOCK;
  if (!c) return local;
  const [h, m] = c.split(':').map(Number);
  return local - (local % 86400) + h * 3600 + m * 60;
};
const winAt = (w, local) => {
  if (!w.on) return false;
  const d = new Date(local * 1000), wd = d.getUTCDay(), min = d.getUTCHours() * 60 + d.getUTCMinutes(), day = b => !!(w.days & (1 << ((b + 7) % 7)));
  return w.end > w.start ? day(wd) && min >= w.start && min < w.end : (day(wd) && min >= w.start) || (day(wd - 1) && min < w.end);
};
// where each active window ends (local epoch seconds), soonest first
function windowEnd(w, local) {
  const min = Math.floor((local % 86400) / 60), day0 = local - (local % 86400);
  let e = day0 + w.end * 60; if (e <= local) e += 86400; return e;
}
function standbyMock() {
  const sch = CFG.schedule, local = mockLocal();
  const act = sch.enabled ? sch.windows.filter(w => w.power === 'standby' && winAt(w, local)) : [];
  const inWin = act.length > 0;
  let next = null;
  if (sch.enabled && sch.windows.some(w => w.on && w.power === 'standby')) {
    // next minute at which "a standby window is active" flips (scan up to 8 days)
    for (let k = 1; k <= 8 * 1440; k++) { const t = local + k * 60 - (local % 60); if (sch.windows.some(w => w.power === 'standby' && winAt(w, t)) !== inWin) { next = t; break; } }
  }
  let mode = process.env.STANDBY || (inWin ? 'standby' : 'run');
  const o = { mode, schedulesOn: !!sch.enabled, clockValid: true, inStandbyWindow: inWin, window: inWin ? act[0].name : '', holdTimedOut: false, fanPct: 25 };
  if (next) { const d = new Date(next * 1000); o.nextChangeLocal = next; o.nextChange = inWin ? 'run' : 'standby'; o.nextChangeHHMM = String(d.getUTCHours()).padStart(2, '0') + ':' + String(d.getUTCMinutes()).padStart(2, '0'); }
  else o.nextChangeLocal = null;
  o.localNow = local;
  return o;
}
function standbyOff() { const m = standbyMock().mode; return m === 'standby' || m === 'hold' || m === 'manual_off'; }
const MOCK_WAKE = { t: Date.now() };
const mmProfile = () => Object.keys(MP).find(k => MP[k][0] === PERF.frequency && MP[k][1] === PERF.coreVoltage) || 'custom';
// 40t.17 safe shutdown demo: POST /api/costean/shutdown walks ramping -> rail_off -> cooling -> safe in ~14 s;
// SDPHASE=ramping|cooling|safe|failed pins a phase, TRIP=cooling|fault shows a safety trip (for screenshots).
const SD = { t0: 0 };
function sdPhase() {
  if (process.env.SDPHASE) return process.env.SDPHASE;
  if (!SD.t0) return 'none';
  const t = Date.now() - SD.t0;
  return t < 1500 ? 'ramping' : t < 3000 ? 'rail_off' : t < 14000 ? 'cooling' : 'safe';
}
function sdJson() {
  const ph = sdPhase(), t = SD.t0 ? Math.max(0, Math.floor((Date.now() - SD.t0 - 3000) / 1000)) : 17;
  return { phase: ph, safeToUnplug: ph === 'safe', railMv: ph === 'none' ? 0 : ph === 'failed' ? 10480 : ph === 'ramping' ? 10800 : 120, coolSeconds: ph === 'cooling' ? t : ph === 'safe' ? 64 : 0, coolTargetC: 45, lastPowerOff: 'clean' };
}
function mmSafety() {
  const ph = sdPhase(), trip = process.env.TRIP;
  if (ph === 'failed') return { state: 'fault', lastTrip: 'PSU did not switch the hashboard off', lastTripThermal: false, hashboard: 'fault' };
  if (ph !== 'none') return { state: 'off', lastTrip: 'none', lastTripThermal: false, hashboard: ph === 'safe' ? 'off: safe to unplug' : 'shutting down' };
  if (trip === 'cooling') return { state: 'cooling', lastTrip: 'ASIC above 80 C', lastTripThermal: true, hashboard: 'cooling' };
  if (trip === 'fault') return { state: 'fault', lastTrip: 'temperature sensor unavailable', lastTripThermal: false, hashboard: 'fault' };
  return { state: 'running', lastTrip: 'none', lastTripThermal: false, hashboard: 'running' };
}
function mm40t() {
  return { ...PERF, profile: mmProfile(), expectedHashrateGhs: PERF.frequency * 2040 * 30 / 1000,
    limits: { freqMin: 400, freqMax: 850, freqStep: 6.25, voltMin: 10500, voltMax: 11700, tempMin: 35, tempMax: 72, fanMin: 25 },
    customProfile: CUSTOM_PROF.saved ? { ...CUSTOM_PROF, expectedHashrateGhs: CUSTOM_PROF.frequency * 2040 * 30 / 1000 } : { saved: false, frequency: null, coreVoltage: null, expectedHashrateGhs: null },
    scheduledProfile: schedProfileMock(),
    profiles: Object.entries(MP).map(([key, [f, v, t]]) => ({ key, frequency: f, coreVoltage: v, temptarget: t })),
    safety: { trips: 0, runFrequency: schedProfileMock().effectiveFrequency, runVoltage: schedProfileMock().effectiveVoltage, psuReadbackMv: PERF.coreVoltage - 20, boardTemp: 47.5, psuOffConfirmed: true, ...mmSafety(),
      ...(standbyBoard() ? { state: 'off', hashboard: standbyBoard() === 'hold' ? 'off: scheduled standby (waiting for the clock)' : standbyBoard() === 'manual_off' ? 'off: safe to unplug' : 'off: scheduled standby', psuReadbackMv: 0 } : {}) },
    shutdown: standbyBoard() === 'standby' || standbyBoard() === 'manual_off' ? { ...sdJson(), phase: 'safe', safeToUnplug: true, railMv: 120, coolSeconds: 38 } : sdJson(),
    psu: standbyBoard() ? { outputMv: 0, currentA: 0, powerW: 0, powerEstimated: false, acInputV: 231.4 } : { outputMv: PERF.coreVoltage - 20, currentA: 43.6, powerW: 480, powerEstimated: false, acInputV: 231.4 }, lcd: { running: true, orientation: LCD_ORIENT, ...mockScreen() },
    i2cProbe: { bus0Emc2103: true, bus0Tmp1075: true, bus1Emc2103: false, bus1Tmp1075: false, bus1Psu: true },
    dieTemp: mockDieTemp(),
    standby: standbyMock(), failoverRebootMin: FO_REBOOT_MIN, failover: { rebootMin: FO_REBOOT_MIN, state: 'idle', onFallbackSeconds: 0, nextProbeSeconds: 0, probeFailedCount: 0, lastProbeOk: false } } };
let DIE_TEMP_EN = true;
let DIE_CAP = { state: 'done', label: 'warm', completedChips: 30, totalChips: 30 };
function mockDieTemp() {
  const sampleTemps = [
    58.4, 59.1, 60.2, 61.0, 62.3, 61.8, 60.5, 59.9, 61.4, 62.1,
    60.8, 62.7, 64.1, 67.4, 65.2, 63.8, 62.5, 61.9, 60.7, 61.3,
    59.6, 60.4, 61.7, 63.2, 64.5, 63.9, 62.0, 60.9, 59.8, 58.9,
  ];
  const chips = sampleTemps.map((t, idx) => {
    const addr = idx * 8;
    const code = Math.round((t + 769.25) / 0.0309);
    const dv0 = code;
    const dv1 = 0x8000 - code;
    const rawA = ((0x80000000 | (dv0 & 0x7FFF)) >>> 0).toString(16).toUpperCase().padStart(8, '0');
    const rawB = ((0x80000000 | ((dv1 & 0x7FFF) << 16)) >>> 0).toString(16).toUpperCase().padStart(8, '0');
    return {
      chip: idx, address: addr, addressHex: '0x' + addr.toString(16).toUpperCase().padStart(2, '0'),
      rawA: '0x' + rawA, rawB: '0x' + rawB, dv0, dv1, code,
      tempC: DIE_TEMP_EN ? t : null, status: DIE_TEMP_EN ? 'ok' : 'disabled',
      readyA: 20, readyB: 20, usedCount: 20, ageS: DIE_TEMP_EN ? ((idx * 3) % 75) + 2 : null, reads: 6, fails: 0,
    };
  });
  return {
    enabled: DIE_TEMP_EN, experimental: true, displayOnly: true, safetyUse: false,
    method: 'bm1370-adc-0xbd',
    formula: 'code = dv0_mean + 16384 - ((dv0_mean + dv1_mean) >> 1); C = code * 0.0309 - 769.25',
    conversions: 21, totalChips: 30, validCount: DIE_TEMP_EN ? 30 : 0, cycleCount: 6, activeChip: 11,
    hottestC: DIE_TEMP_EN ? 67.4 : null, hottestChip: DIE_TEMP_EN ? 13 : null,
    coolestC: DIE_TEMP_EN ? 58.4 : null, coolestChip: DIE_TEMP_EN ? 0 : null,
    avgC: DIE_TEMP_EN ? 61.8 : null, capture: DIE_CAP, chips,
  };
}
// 40t.3: the standby state as the firmware reports it on the PSU / safety side
function standbyBoard() {
  const m = standbyMock();
  if (sdPhase() !== 'none' || process.env.TRIP || !(m.mode === 'standby' || m.mode === 'hold' || m.mode === 'manual_off')) return null;
  return m.mode;
}
let LCD_ORIENT = 1;
let FO_REBOOT_MIN = 30;
let CUSTOM_PROF = process.env.SCHED === 'profiles' ? { saved: true, frequency: 550, coreVoltage: 11200 } : { saved: false, frequency: null, coreVoltage: null };
if (process.env.SCHED === 'profiles') {
  PERF.frequency = 600; PERF.coreVoltage = 11500;
  CFG.schedule = { enabled: true, tz: 'America/Toronto', windows: [
    { on: true, days: 127, start: 22 * 60, end: 7 * 60, profile: 'power_saving', lcd: 'dim', power: 'run', name: 'Night Power Saving' },
    { on: true, days: 65, start: 12 * 60, end: 18 * 60, profile: 'custom', lcd: 'normal', power: 'run', name: 'Weekend Custom' },
  ] };
}
function schedProfileMock() {
  const local = mockLocal(), sch = CFG.schedule;
  const rank = { power_saving: 1, balanced: 2, custom: 3, performance: 4 };
  const act = sch.enabled ? sch.windows.map((w, i) => [w, i]).filter(([w]) => w.on && w.power !== 'standby' && w.profile && w.profile !== 'none' && winAt(w, local)) : [];
  let best = null, bestIdx = -1;
  for (const [w, i] of act) if (!best || (rank[w.profile] || 99) < (rank[best.profile] || 99)) { best = w; bestIdx = i; }
  const sb = standbyMock();
  const baseProf = mmProfile();
  let mode = 'baseline', active = false, effProf = baseProf, effF = PERF.frequency, effV = PERF.coreVoltage, winName = '', nextLocal = null, nextHHMM = null;
  if (sb.mode === 'standby' || sb.mode === 'hold' || sb.inStandbyWindow) {
    mode = 'standby';
  } else if (best) {
    const pt = MP[best.profile] ? { f: MP[best.profile][0], v: MP[best.profile][1] } : (best.profile === 'custom' && CUSTOM_PROF.saved ? { f: CUSTOM_PROF.frequency, v: CUSTOM_PROF.coreVoltage } : null);
    if (pt) {
      mode = 'scheduled'; active = true; effProf = best.profile; effF = pt.f; effV = pt.v; winName = best.name || '';
      const endMin = best.end;
      const dayBase = Math.floor(local / 86400) * 86400;
      const curMin = Math.floor((local % 86400) / 60);
      nextLocal = dayBase + endMin * 60 + (endMin <= curMin ? 86400 : 0);
      nextHHMM = String(Math.floor(endMin / 60)).padStart(2, '0') + ':' + String(endMin % 60).padStart(2, '0');
    }
  }
  return { mode, active, profile: best ? best.profile : 'none', effectiveProfile: effProf, effectiveFrequency: effF, effectiveVoltage: effV, window: winName, nextChangeLocal: nextLocal, ...(nextHHMM ? { nextChangeHHMM: nextHHMM } : {}), profileWindow: bestIdx };
}
function mockScreen() {
  const local = mockLocal(), min = Math.floor((local % 86400) / 60);
  const sch = CFG.schedule, LR = { off: 2, dim: 1, normal: 0 };
  // 40t.3: darkest screen wins among the active windows (a standby window may also set a screen)
  const act = sch.enabled ? sch.windows.map((w, i) => [w, i]).filter(([w]) => w.on && winAt(w, local)) : [];
  let idx = -1, sm = 'normal';
  for (const [w, i] of act) if ((LR[w.lcd] || 0) > LR[sm]) { sm = w.lcd; idx = i; }
  const tmo = Number(S.displayTimeout) > 0 ? Number(S.displayTimeout) : -1;
  const left = tmo > 0 ? Math.max(0, tmo * 60 - Math.floor((Date.now() - MOCK_WAKE.t) / 1000)) : null;
  let screen = sm, reason = sm === 'normal' ? 'normal' : 'schedule';
  const ph = sdPhase();
  if (process.env.TRIP) { screen = 'normal'; reason = 'fault'; }
  else if (ph !== 'none' && ph !== 'failed') { screen = 'normal'; reason = 'shutdown'; }
  else if (ph === 'failed') { screen = 'normal'; reason = 'fault'; }
  else if (BLOCK) { screen = 'normal'; reason = 'block'; }
  else if (tmo > 0 && left === 0 && sm !== 'off') { screen = 'off'; reason = 'timeout'; }
  return { screen, screenReason: reason, scheduleScreen: sm, scheduleWindow: idx >= 0 && sm !== 'normal' ? sch.windows[idx].name : '', timeoutMin: tmo, timeoutLeftS: left, timeZone: sch.tz,
    standbyScreen: standbyBoard() === 'standby' || standbyBoard() === 'hold' };
}
function mmPatch(o) {   // same rules as mm40t_perf_apply in the firmware; all-or-nothing
  if (o.lcdWake === true) MOCK_WAKE.t = Date.now();
  if ('failoverRebootMin' in o) { const m = o.failoverRebootMin; if (!Number.isInteger(m) || (m !== 0 && (m < 5 || m > 1440))) return 'failoverRebootMin must be 0 (off) or 5..1440 minutes'; FO_REBOOT_MIN = m; }
  if ('dieTempSafetyUse' in o && o.dieTempSafetyUse) return 'Per-chip die temperature is display-only in 40t.7 and cannot drive thermal safety';
  if ('dieTempEnabled' in o) { if (typeof o.dieTempEnabled !== 'boolean') return 'dieTempEnabled must be a boolean'; DIE_TEMP_EN = o.dieTempEnabled; }
  if ('lcdOrientation' in o) { const n = o.lcdOrientation; if (!Number.isInteger(n) || n < 0 || n > 3) return 'lcdOrientation must be 0, 1, 2 or 3'; LCD_ORIENT = n; }
  if ('customProfile' in o) {
    const cp = o.customProfile;
    if (!cp || typeof cp !== 'object') return 'customProfile must be an object';
    const f = cp.frequency, v = cp.coreVoltage;
    if (f > 850 || f < 400 || Math.abs(f / 6.25 - Math.round(f / 6.25)) > 0.01) return 'Invalid custom frequency';
    if (v > 11700 || v < 10500) return 'Invalid custom voltage';
    CUSTOM_PROF = { saved: true, frequency: f, coreVoltage: v };
  }
  const n = { ...PERF };
  if ('profile' in o) { if (o.profile !== 'custom' && !MP[o.profile]) return 'Unknown profile.';
    if (MP[o.profile]) { if ('frequency' in o || 'coreVoltage' in o) return 'Unknown profile.'; [n.frequency, n.coreVoltage] = MP[o.profile]; } }   /* a profile never changes the target temperature */
  if ('frequency' in o) { const f = o.frequency; if (f > 850) return 'Frequency is above the 850 MHz safety limit.'; if (f < 400) return 'Frequency is below 400 MHz.';
    if (Math.abs(f / 6.25 - Math.round(f / 6.25)) > 0.01) return 'Frequency must be a multiple of 6.25 MHz (e.g. 500, 506.25, 512.5).'; n.frequency = f; }
  if ('coreVoltage' in o) { const v = o.coreVoltage; if (v > 11700) return 'Voltage is above the 11700 mV safety limit.'; if (!(v >= 10500)) return 'Voltage is below 10500 mV.'; n.coreVoltage = v; }
  if ('temptarget' in o) { if (!(o.temptarget >= 35 && o.temptarget <= 72)) return 'Target temperature must be 35-72 °C.'; n.temptarget = o.temptarget; }
  if ('autofanspeed' in o) n.autofanspeed = !!o.autofanspeed;
  if ('manualFanSpeed' in o) { if (!(o.manualFanSpeed >= 25 && o.manualFanSpeed <= 100)) return 'Manual fan speed must be 25-100 %.'; n.manualFanSpeed = o.manualFanSpeed; }
  if ('hostname' in o) { if (!/^[A-Za-z0-9](?:[A-Za-z0-9-]{0,30}[A-Za-z0-9])?$/.test(o.hostname || '')) return "Device name: 1-32 characters, letters, digits and '-', not starting or ending with '-'."; n.hostname = o.hostname; }
  Object.assign(PERF, n); S.frequency = n.frequency; S.coreVoltage = n.coreVoltage; S.hostname = n.hostname; return null;
}
function mmInfo(o) {
  if (!MM40T) return o;
  const g = PERF.frequency * 2040 * 30 / 1000 * (1 + rnd(-0.01, 0.01));
  const r = { ...o, boardVersion: 'HQ01', deviceModel: 'Magic Miner 40T', asicCount: 30, smallCoreCount: 2040, frequency: PERF.frequency, coreVoltage: PERF.coreVoltage, coreVoltageActual: PERF.coreVoltage - 20,
    hashRate: g, hashRate_1m: g, hashRate_10m: g, hashRate_1h: g, expectedHashrate: PERF.frequency * 2040 * 30 / 1000, power: +(PERF.frequency * 0.96 + rnd(-3, 3)).toFixed(1), powerEstimated: false, acInputVoltage: 231.4, voltage: 11.02,
    temp: +(58 + rnd(-0.4, 0.4)).toFixed(1), temp2: +(61 + rnd(-0.4, 0.4)).toFixed(1), vrTemp: 47.5, fanspeed: 48.3729, fanrpm: 3900, hostname: PERF.hostname, autofanspeed: PERF.autofanspeed ? 1 : 0, manualFanSpeed: PERF.manualFanSpeed, temptarget: PERF.temptarget,
    overheat_mode: process.env.TRIP || process.env.SDPHASE === 'failed' ? 1 : 0, macAddr: 'DE:MO:00:00:40:01', netInterface: 'ethernet', wifiStatus: 'Ethernet connected', ipv4: process.env.DEMO_IP || '192.0.2.40', temp2: 46.8,
    hashrateMonitor: { asics: Array.from({ length: 30 }, (_, i) => { const t = g / 30 * (1 + Math.sin(i * 1.3) * 0.04); return { total: t, errorCount: i === 17 ? 3 : i % 7 === 0 ? 1 : 0, domains: [t / 4, t / 4, t / 4, t / 4] }; }) } };  // 40t.3: hashboard off in standby / manual shutdown: no hashrate, rail 0, fans at 25 %
  if (MM40T && standbyBoard()) return { ...r, hashRate: 0, hashRate_1m: 0, hashRate_10m: 0, hashRate_1h: 0, coreVoltageActual: 0, power: 0, fanspeed: 25, fanrpm: 1500, vrTemp: 36.5,
    hashrateMonitor: { asics: Array.from({ length: 30 }, () => ({ total: 0, errorCount: 0, domains: [0, 0, 0, 0] })) } };
  return r;
}

const TUNER = process.env.TUNER || ''; // searching|trimming|locked|watching
const TUNER_GOAL = process.env.TUNER_GOAL || (TUNER === 'watching' ? 'power' : 'efficiency');
if (TUNER) { CFG.autotune.enabled = true; CFG.autotune.goal = TUNER_GOAL; CFG.autotune.powerCap = 22; CFG.profile = 'stock'; }
function tunerDemo() {
  if (!TUNER) return null;
  const logs = {
    searching: [
      { mhz: 525, mv: 1150, jth: 14.6, result: 'stable, start' },
      { mhz: 550, mv: 1150, jth: 14.1, result: 'better J/TH' },
      { mhz: 575, mv: 1150, jth: 13.9, result: 'better J/TH' },
      { mhz: 600, mv: 1150, jth: 14.2, result: 'measuring…' },
    ],
    trimming: [
      { mhz: 525, mv: 1150, jth: 14.6, result: 'stable, start' },
      { mhz: 550, mv: 1150, jth: 14.1, result: 'better J/TH' },
      { mhz: 575, mv: 1150, jth: 14.3, result: 'worse — peak' },
      { mhz: 550, mv: 1140, jth: 13.9, result: 'trim, stable' },
      { mhz: 550, mv: 1110, jth: 13.85, result: 'trimming…' },
    ],
    locked: [
      { mhz: 525, mv: 1150, jth: 14.6, result: 'stable, start' },
      { mhz: 550, mv: 1150, jth: 14.1, result: 'better J/TH' },
      { mhz: 575, mv: 1150, jth: 14.3, result: 'worse — peak' },
      { mhz: 550, mv: 1140, jth: 13.9, result: 'trim, stable' },
      { mhz: 550, mv: 1100, jth: 13.8, result: 'trim, stable' },
      { mhz: 550, mv: 1090, jth: 14.0, result: 'errors — stop' },
      { mhz: 550, mv: 1100, jth: 13.8, result: 'locked with 10 mV margin' },
    ],
    watching: [
      { mhz: 525, mv: 1150, jth: 15.1, result: 'stable, start' },
      { mhz: 550, mv: 1150, jth: 14.4, result: 'better hashrate, under cap' },
      { mhz: 550, mv: 1100, jth: 13.8, result: 'trimmed, locked' },
      { mhz: 550, mv: 1100, jth: 13.8, result: 'watch window stable' },
    ],
  };
  const points = {
    searching: { trialMhz: 600, trialMv: 1150, jth: 14.2, ghs: 1206, progress: 58, best: { mhz: 575, mv: 1150, ghs: 1155, jth: 13.9 }, note: 'Testing 600 MHz @ 1150 mV. Started from Stock 525 / 1150.' },
    trimming: { trialMhz: 550, trialMv: 1110, jth: 13.85, ghs: 1105, progress: 42, best: { mhz: 550, mv: 1140, ghs: 1105, jth: 13.9 }, note: 'Trimming voltage at 550 MHz. Next trial 1110 mV.' },
    locked: { trialMhz: 550, trialMv: 1100, jth: 13.8, ghs: 1105, progress: 100, best: { mhz: 550, mv: 1100, ghs: 1105, jth: 13.8 }, note: 'Locked 550 MHz @ 1100 mV. Efficiency peaked, then trimmed with a 10 mV margin.' },
    watching: { trialMhz: 550, trialMv: 1100, jth: 13.8, ghs: 1105, progress: 70, best: { mhz: 550, mv: 1100, ghs: 1105, jth: 13.8 }, note: 'Watching 550 MHz @ 1100 mV. Last 10-minute window was stable, under the 22 W cap.' },
  };
  const p = points[TUNER];
  if (!p) return null;
  return { enabled: true, goal: TUNER_GOAL, powerCap: TUNER_GOAL === 'power' ? 22 : undefined, phase: TUNER, ...p, steps: logs[TUNER] };
}
const prof = () => THROTTLE ? 'stock' : CFG.profile;
const applied = () => {
  if (THROTTLE) return { mhz: 475, mv: 1150 };
  const td = tunerDemo();
  if (td) return { mhz: td.trialMhz, mv: td.trialMv };
  return PRESETS()[prof()];
};
function splitStats(hr) {
  const weighted = pools.filter(p => p.splitPercent > 0), up = id => !(FAILOVER && id === 1);
  const live = weighted.filter(p => up(p.id)), sum = live.reduce((a, p) => a + p.splitPercent, 0) || 1;
  const acc = [() => 294 + Math.floor((Date.now() - t0) / 2600), () => 126 + Math.floor((Date.now() - t0) / 6100), () => 0];
  return pools.map(p => { const eff = up(p.id) && p.splitPercent > 0 ? Math.round(p.splitPercent * 100 / sum) : 0;
    return { id: p.id, configuredPercent: p.splitPercent, effectivePercent: eff, connected: up(p.id), ready: up(p.id), jobsSent: 0, workReceived: 0,
      sharesAccepted: acc[p.id](), sharesRejected: p.id === 2 ? 0 : 1, difficulty: p.id === 1 ? 512 : 1024, stratumURL: p.stratumURL,
      healthy: up(p.id), backup: p.splitPercent === 0, jobShare: eff / 100 + (eff ? rnd(-0.004, 0.004) : 0), creditedGhs: eff ? hr * eff / 100 * rnd(0.85, 1.15) : 0 }; });
}
function info() {
  const a = applied(), td = tunerDemo();
  const hr = td ? td.ghs : (THROTTLE ? 1065 : a.mhz * 2040 / 1000 * 0.985) + rnd(-15, 15);
  const w = +(td ? td.jth * td.ghs / 1000 : hr / 1000 * 15.4 + rnd(-0.2, 0.2)).toFixed(1);
  return mmInfo({ demo: true, ...S, hashRate: hr, hashRate_1m: hr * 0.99, hashRate_10m: hr, hashRate_1h: hr, expectedHashrate: a.mhz * 2040 / 1000, errorPercentage: 0.38,
    bestDiff: BLOCK ? 1.31e14 : 1.89e9, bestSessionDiff: 4.2e7, networkDifficulty: 1.27e14, poolDifficulty: 1024,
    coreVoltageActual: a.mv - 2, actualFrequency: a.mhz, temp: THROTTLE ? 68.6 : +(58.2 + rnd(-0.3, 0.3)).toFixed(1), temp2: 0, vrTemp: THROTTLE ? 71.2 : +(47.4 + rnd(-0.3, 0.3)).toFixed(1),
    fanspeed: THROTTLE ? 100 : 62, fanrpm: THROTTLE ? 6200 : 4100, power: THROTTLE ? 24.6 : w, voltage: 5120,
    sharesAccepted: 420 + Math.floor((Date.now() - t0) / 1900), sharesRejected: 3, uptimeSeconds: 90000 + Math.floor((Date.now() - t0) / 1000),
    ipv4: '192.0.2.42', wifiRSSI: -51, macAddr: 'DE:MO:00:00:06:02', version: FW, axeOSVersion: FW, runningPartition: slot, bootPartition: slot, firmwareBuilt: 'Nov 14 2026 12:00:00', firmwareName: 'Costean OS', boardVersion: '602', ASICModel: 'BM1370', asicCount: 1, smallCoreCount: 2040,
    overheat_mode: 0, miningPaused: 0, freeHeap: 120000, isUsingFallbackStratum: process.env.FALLBACK === '1' ? 1 : 0, activePoolIndex: S.poolSplitEnabled ? -1 : (process.env.FALLBACK === '1' ? S.secondaryPoolIndex : S.primaryPoolIndex), activePoolRole: S.poolSplitEnabled ? 'split' : (process.env.FALLBACK === '1' ? 'fallback' : 'primary'), primaryPoolIndex: S.primaryPoolIndex, secondaryPoolIndex: S.secondaryPoolIndex, useFallbackStratum: 1,
    poolSplitActive: S.poolSplitEnabled ? 1 : 0, poolSplitError: 'ok', poolSplitFailover: FAILOVER ? 1 : 0, poolSplitRestartNeeded: 0,
    poolSplitStats: S.poolSplitEnabled ? splitStats(hr) : [], pools: [...pools].sort((a, b) => a.id - b.id).map(p => {
      const mining = p.id === (Number(process.env.FALLBACK) ? S.secondaryPoolIndex : S.primaryPoolIndex);
      const live = mining && process.env.ACTIVE_TLS_CUSTOM ? 2 : mining && process.env.ACTIVE_TLS ? 1 : (p.tlsConnected || 0);
      return { ...p, lastError: p.id === 1 && process.env.POOL_ERR ? process.env.POOL_ERR : (p.lastError || ''), tlsConnected: live, stratumTLS: live || p.stratumTLS || 0 };
    }),
    activeTls: (process.env.ACTIVE_TLS_CUSTOM ? 2 : process.env.ACTIVE_TLS ? 1 : 0),
 resetReason: 'Power-on', nvsWriteErrors: 0, nvsFreeEntries: 412,
    apEnabled: SETUP ? 1 : 0, apSsid: 'Costean_6A2F', wifiStatus: SC === 'setupfail' ? 'Wrong password? (Error 15, retry #2)' : SC === 'joining' ? 'Acquiring IP...' : SC === 'crashed' ? 'Connecting...' : SETUP ? 'Setup: choose a Wi-Fi network' : 'Connected!',
    wifiLink: SC === 'joining' ? 'dhcp' : SC === 'crashed' ? 'joining' : SC === 'setup' ? 'idle' : SC === 'setupfail' ? 'joining' : 'up',
    wifiFailReason: SC === 'setupfail' ? 15 : 0, wifiFailCode: SC === 'setupfail' ? 'password' : '', wifiFailText: SC === 'setupfail' ? 'Wrong password?' : '',
    wifiFailHint: SC === 'setupfail' ? 'The router rejected the password. Passwords are case-sensitive.' : '', wifiRetries: SC === 'setupfail' ? 2 : 0,
    lastResetReason: SAFE || SC === 'crashed' ? 'Crash (panic)' : 'Power on', lastResetCode: SAFE || SC === 'crashed' ? 4 : 1,
    lastResetPhase: SAFE || SC === 'crashed' ? 'finishing the Wi-Fi connection' : '', lastResetUnexpected: SAFE || SC === 'crashed',
    lastResetText: SAFE || SC === 'crashed' ? 'Crash (panic) while finishing the Wi-Fi connection' : '', lastResetWifi: SAFE || SC === 'crashed' ? 'Connected!' : '',
    bootCount: SAFE ? 7 : 3, quickResets: SAFE ? 3 : SC === 'crashed' ? 1 : 0, safeMode: SAFE ? 1 : 0,
    ...(SC === 'setup' ? { ssid: '', ipv4: '', wifiRSSI: 0 } : SC === 'setupfail' || SC === 'joining' || SC === 'crashed' ? { ssid: 'DEMO-Home', ipv4: '' } : {}),
    ...(SAFE ? { hashRate: 0, hashRate_1m: 0, hashRate_10m: 0, hashRate_1h: 0, power: 3.1 } : {}) });
}
function costean() {
  const local = mockLocal(), min = Math.floor((local % 86400) / 60), night = min >= 22 * 60 || min < 7 * 60;
  const nextMin = night ? 7 * 60 : 22 * 60; let next = local - (local % 86400) + nextMin * 60; if (next <= local) next += 86400;
  return { status: { board: '602', activeProfile: prof(), profileSource: 'user', target: PRESETS()[prof()], applied: applied(),
      governor: THROTTLE ? { state: 'throttled', reason: 'chip 68.6C over 68C', throttleSteps: 2, tuneSteps: 0, bestStableSteps: 0, errorPct: 0.41, rejectPct: 0.7, mining: true }
                         : { state: 'hold', reason: 'headroom ok', throttleSteps: 0, tuneSteps: 0, bestStableSteps: 0, errorPct: 0.38, rejectPct: 0.7, mining: true },
      effectiveLimits: { ...CFG.limits }, limitRanges: { chipTemp: [45, 73], vrTemp: [50, 103], power: [10, CFG.limits.psu], psu: [10, 150] }, stockCutoffs: { chipTemp: 75, vrTemp: 105 }, manualRange: [400, 1000, 1000, 1300],
      presets: PRESETS(), profiles: profileList(), envelope: { minMhz: 400, maxMhz: Math.max(1000, Math.round(S.frequency)), stepMhz: 25, maxMv: 1300 },
      schedule: { clockValid: true, profileWindow: -1, lcdWindow: night && CFG.schedule.enabled ? 0 : -1, lcd: night ? 'dim' : 'normal', profile: 'none', localTime: local, dst: false, nextChangeLocal: next,
        ...(MM40T ? { power: standbyMock().inStandbyWindow ? 'standby' : 'run', powerWindow: standbyMock().inStandbyWindow ? CFG.schedule.windows.findIndex(w => w.power === 'standby') : -1,
          ...(standbyMock().nextChangeLocal ? { nextPowerChangeLocal: standbyMock().nextChangeLocal, nextPower: standbyMock().inStandbyWindow ? 'run' : 'standby' } : {}) } : {}) },
      zones: ['UTC', 'America/St_Johns', 'America/Halifax', 'America/New_York', 'America/Toronto', 'America/Chicago', 'America/Denver', 'America/Phoenix', 'America/Los_Angeles', 'America/Vancouver', 'Europe/London', 'Europe/Berlin', 'Europe/Helsinki'],
      tuner: tunerDemo(), failover: FAILOVER, split: { enabled: !!S.poolSplitEnabled, active: !!S.poolSplitEnabled, error: 'ok', restartNeeded: false, failover: FAILOVER }, maxPools: 4 }, config: CFG };
}
function rollup() {
  const slot = 900, end = Math.floor(Date.now() / 1000 / slot) * slot, n = 192, start = end - (n - 1) * slot;
  const H = { slotSec: slot, start, ghs: [], watts: [], chipTemp: [], vrTemp: [], jth: [], flags: [] };
  for (let i = 0; i < n; i++) {
    const t = start + i * slot, lm = Math.floor(((t - 5 * 3600) % 86400) / 60), wd = new Date((t - 5 * 3600) * 1000).getUTCDay();
    if (i >= 60 && i < 63) { for (const k of ['ghs', 'watts', 'chipTemp', 'vrTemp', 'jth']) H[k].push(null); H.flags.push(0); continue; }
    const eco = (lm < 360 && wd >= 1 && wd <= 5) || (lm >= 540 && lm < 1020 && wd >= 1 && wd <= 5), thr = i >= 120 && i < 126;
    const g = Math.round((eco ? 855 : thr ? 990 : 1055) + Math.sin(i / 7) * 9 + Math.sin(i * 1.7) * 4);
    const w = +(g / 1000 * (eco ? 14.6 : 15.5) + Math.sin(i / 5) * 0.3).toFixed(1);
    H.ghs.push(g); H.watts.push(w); H.chipTemp.push(+((eco ? 53.5 : thr ? 68.2 : 58.5) + Math.sin(i / 9) * 1.2).toFixed(1)); H.vrTemp.push(+((eco ? 43 : 48) + Math.sin(i / 11)).toFixed(1));
    H.jth.push(+(w / (g / 1000)).toFixed(1)); H.flags.push((thr ? 1 : 0) | (i >= 150 && i < 154 ? 2 : 0) | (eco || lm >= 1320 || lm < 420 ? 4 : 0));
  }
  return H;
}
const scoreboard = [{ difficulty: 1.89e9, job_id: 'ab12', extranonce2: '00000001', ntime: 1760000000, nonce: '00AABBCC', version_bits: '20000000' }, { difficulty: 4.2e7, job_id: 'cd34', extranonce2: '00000002', ntime: 1760000100, nonce: '11223344', version_bits: '20000000' }];
const json = (res, o, code = 200) => { res.writeHead(code, { 'Content-Type': 'application/json', 'Access-Control-Allow-Origin': '*' }); res.end(JSON.stringify(o)); };
const body = req => new Promise(r => { let b = []; req.on('data', c => b.push(c)); req.on('end', () => r(Buffer.concat(b).toString())); });
const TYPES = { '.html': 'text/html', '.js': 'application/javascript', '.css': 'text/css', '.svg': 'image/svg+xml', '.json': 'application/json', '.txt': 'text/plain', '.png': 'image/png' };
const merge = (dst, src) => { for (const [k, v] of Object.entries(src)) { if (v && typeof v === 'object' && !Array.isArray(v) && dst[k] && typeof dst[k] === 'object') merge(dst[k], v); else dst[k] = v; } };

const MOCK_CHIP_ERRS = [
  0.4, 0.2, 1.3, 1.8, 0.9, 1.4, 2.6, 11.4, 1.1, 0.8,
  18.2, 1.6, 13.5, 2.4, 0.9, 1.2, 1.5, 16.4, 1.9, 8.7,
  1.1, 0.3, 2.1, 9.8, 0.7, 0.2, 0.1, 0.3, 0.2, 0.1
];
const MOCK_CHIP_OFFS = new Array(30).fill(0);
MOCK_CHIP_OFFS[10] = -2; // -12.5 MHz
MOCK_CHIP_OFFS[17] = -2; // -12.5 MHz
MOCK_CHIP_OFFS[12] = -1; // -6.25 MHz
let MOCK_SUGGEST = {
  state: 'trial', activeChip: 7, trialRemainingS: 38, trialDurationS: 60,
  chipsTried: 3, chipsKept: 2, chipsReverted: 1, maxChips: 10, maxDurationS: 900, elapsedS: 202,
  lastChip: 12, lastBeforePct: 14.8, lastAfterPct: 11.2, lastResult: 'kept', doneReason: ''
};
function mockChips() {
  const g = PERF.frequency || 500;
  const minF = Math.max(200, g - 150), maxF = Math.min(g + 25, Math.max(525, g));
  const chips = MOCK_CHIP_ERRS.map((e10, idx) => {
    const offSteps = MOCK_CHIP_OFFS[idx];
    const offMhz = offSteps * 6.25;
    const f = Math.max(minF, Math.min(maxF, g + offMhz));
    const e1 = +(Math.max(0.1, e10 + (offSteps < 0 ? -1.4 : 0) + (idx % 3 - 1) * 0.2)).toFixed(2);
    const hr = +(f * 2.04 * (1 - e1 / 250)).toFixed(1);
    return { chip: idx, freqMhz: f, targetMhz: f, offsetMhz: offMhz, offsetSteps: offSteps, err1mPct: e1, err10mPct: e10, hashrateGhs: hr, hashSharePct: +(100 / 30 * (f / g)).toFixed(2), nonces: 40 + (idx % 7) * 5, nonceSharePct: +(100 / 30).toFixed(2), weak: e10 >= 2 || e1 >= 2, pending: false };
  });
  return {
    ready: true, chipCount: 30, globalFreqMhz: g, stepMhz: 6.25, minFreqMhz: minF, maxFreqMhz: maxF,
    sharedVoltageMv: PERF.coreVoltage || 11000, sharedVoltage: true,
    hasOffsets: MOCK_CHIP_OFFS.some(x => x !== 0),
    chainErr1mPct: 8.6, chainErr10mPct: 9.8, sampleSeconds: 640,
    fallback: { disabled: false, armed: false, abnormalBoots: 0, threshold: 3, lastResetReason: 'Power on' },
    suggest: MOCK_SUGGEST,
    chips,
  };
}

const server = http.createServer(async (req, res) => {
  const u = new URL(req.url, 'http://x'), p = u.pathname, m = req.method;
  if (m === 'OPTIONS') { res.writeHead(204, { 'Access-Control-Allow-Origin': '*', 'Access-Control-Allow-Methods': '*', 'Access-Control-Allow-Headers': '*' }); return res.end(); }
  if (p === '/__writes') return json(res, writes);
  if (p.startsWith('/api/') && Date.now() < downUntil) { req.socket.destroy(); return; }   // "rebooting"
  if ((p === '/api/system/OTA' || p === '/api/system/OTAWWW') && m === 'POST') {
    const chunks = []; for await (const c of req) chunks.push(c); const buf = Buffer.concat(chunks);
    const d = detectUpdate(new Uint8Array(buf.subarray(0, 288)), buf.length, '');
    writes.push({ m, p, body: `<${buf.length} bytes: ${d.kind}${d.version ? ' ' + d.version : ''}>` });
    if (p === '/api/system/OTAWWW') {
      if (buf[0] === 0xE9) return json(res, { message: 'That is a firmware file (esp-miner.bin). Upload it in the Firmware box, not as www.bin. Nothing was changed.' }, 400);
      if (d.kind !== 'www') return json(res, { message: d.error || 'not a www.bin' }, 400);
      downUntil = Date.now() + 4000; return json(res, { message: 'Web UI update complete, rebooting now. The firmware version does not change.' });
    }
    if (d.kind !== 'firmware') return json(res, { message: d.error || 'That is not a firmware file.' }, 400);
    const target = slot === 'ota_0' ? 'ota_1' : 'ota_0';
    json(res, { message: `Firmware ${d.version} written to ${target}, rebooting now.`, version: d.version });
    downUntil = Date.now() + 5000; if (!OTA_NOAPPLY) { FW = d.version; slot = target; } saveNvs(); return;
  }
  if (p.startsWith('/api/')) {
    if (m !== 'GET') {
      const b = await body(req); writes.push({ m, p, q: u.search, body: b.length < 8192 ? b : undefined });
      if (p === '/api/system/restart' && u.searchParams.get('normal') === '1') { SAFE = false; downUntil = Date.now() + 1500; }
      if (p === '/api/system/restart' && u.searchParams.get('start') === '1' && MM40T) {   /* 40t.3: Start mining inside a standby window overrides it */
        const m = standbyMock(); if (m.mode === 'standby' || m.mode === 'hold') process.env.STANDBY = 'override'; delete process.env.SDPHASE; SD.t0 = 0; }
      if (p === '/api/system/restart') SD.t0 = 0;
      if (p === '/api/costean/shutdown' && MM40T) { if (standbyBoard()) { process.env.STANDBY = 'manual_off'; } const started = sdPhase() === 'none'; if (started) SD.t0 = Date.now(); return json(res, { started, phase: sdPhase(), message: started ? 'Shutting down: wait for Safe to unplug' : 'Shutdown already under way or done' }); }
      try {
        if (p === '/api/system' && m === 'PATCH') { const o = JSON.parse(b || '{}');
          // same checks as the firmware's check_settings_and_update (an empty slot = URL and user both empty)
          const empty = np => !np.stratumURL && !np.stratumUser;
          if (Array.isArray(o.pools)) for (const np of o.pools) {
            if (empty(np)) { if (np.id === S.primaryPoolIndex) return json(res, 'Wrong API input', 400); continue; }
            if (!np.stratumURL || !np.stratumUser || !Number.isInteger(np.stratumPort) || np.stratumPort < 1 || np.stratumPort > 65535) return json(res, 'Wrong API input', 400);
            if ('stratumTLS' in np && !(Number.isInteger(np.stratumTLS) && np.stratumTLS >= 0 && np.stratumTLS <= 2)) return json(res, 'Wrong API input', 400);   // firmware: 0..2
            if ('stratumCert' in np && (typeof np.stratumCert !== 'string' || np.stratumCert.length > 3000)) return json(res, 'Wrong API input', 400); }
          if ('frequency' in o && !(o.frequency >= 1 && o.frequency <= 65535)) return json(res, 'Wrong API input', 400);
          if ('coreVoltage' in o && !(Number.isInteger(o.coreVoltage) && o.coreVoltage >= 1 && o.coreVoltage <= 65535)) return json(res, 'Wrong API input', 400);
          if (Array.isArray(o.pools)) for (const np of o.pools) { if (empty(np)) continue;
            if (np.stratumPassword && np.stratumPassword !== '*****') passwords[np.id] = np.stratumPassword;
            const i = pools.findIndex(x => x.id === np.id); const keep = { ...POOL(np.id, '', 3333, 0), ...np, stratumPassword: '*****' }; if (i >= 0) pools[i] = keep; else pools.push(keep); }
          for (const k of Object.keys(o)) if (k !== 'pools') S[k] = o[k]; if ('displayTimeout' in o) MOCK_WAKE.t = Date.now(); saveNvs(); }
        if (p.startsWith('/api/system/pools/') && m === 'DELETE') { const id = +p.split('/').pop(); if (id === S.primaryPoolIndex || id === S.secondaryPoolIndex) return json(res, 'Cannot delete', 400); const i = pools.findIndex(x => x.id === id); if (i >= 0) pools.splice(i, 1); saveNvs(); }
        if (p === '/api/costean' && m === 'PATCH') { const o = JSON.parse(b || '{}');
          if (o.mm40t) { const e = mmPatch(o.mm40t); if (e) return json(res, { message: e }, 400); delete o.mm40t; } if (o.autotune?.reset) delete o.autotune.reset; if (o.autotune?.restart) delete o.autotune.restart;
          if (o.profiles || o.profilesReset) { const before = JSON.stringify(CFG.profiles), bp = CFG.profile; const e = patchProfiles(o);
            if (e) { CFG.profiles = JSON.parse(before); CFG.profile = bp; return json(res, { message: e }, 400); } delete o.profiles; delete o.profilesReset; }
          if (o.profile && !available(o.profile)) return json(res, { message: 'that profile is turned off; turn it on under Edit profiles first' }, 400);
          if (o.schedule?.windows?.some(w => w.profile?.startsWith('user') && !available(w.profile))) return json(res, { message: 'a schedule window uses a Custom profile that is turned off' }, 400);
          if (o.limits) { const l = { ...CFG.limits, ...o.limits }; if (o.limits.psu != null && o.limits.power == null && o.limits.psu !== CFG.limits.psu) l.power = Math.max(10, Math.floor(o.limits.psu * 9 / 10));
            if (!(l.psu >= 10 && l.psu <= 150) || !(l.power >= 10 && l.power <= l.psu) || !(l.chipTemp >= 45 && l.chipTemp <= 73) || !(l.vrTemp >= 50 && l.vrTemp <= 103)) return json(res, 'power limit must be 10 W up to the power supply rating', 400);
            o.limits = l; }
          merge(CFG, o); saveNvs(); }
        if (p === '/api/system/blockFound/dismiss') S.showNewBlock = false;
      } catch { return json(res, { error: 'bad json' }, 400); }
      return json(res, { ok: true });
    }
    if (p === '/api/system/info') return json(res, info());
    if (p === '/api/system/asic' && MM40T) return json(res, { frequencyOptions: [500, 600, 675], voltageOptions: [11000, 11500], ASICModel: 'BM1370', asicCount: 30, defaultFrequency: 500, defaultVoltage: 11000 });
    if (p === '/api/system/asic') return json(res, { frequencyOptions: [400, 490, 525, 550, 600, 625], voltageOptions: [1000, 1060, 1100, 1150, 1200, 1250], ASICModel: 'BM1370', defaultFrequency: 525, defaultVoltage: 1150 });
    if (p === '/api/system/scoreboard') return json(res, scoreboard);
    if (p === '/api/system/statistics/dashboard') return json(res, { labels: [], datasets: [] });
    if (p === '/api/system/logs') { res.writeHead(200, { 'Content-Type': 'text/plain' }); return res.end(demoEventsAndLogs().logs); }
    if (p === '/api/system/wifi/scan' && SC === 'joining') { writes.push({ m, p }); return json(res, { error: 'scan busy, try again', networks: [] }, 503); }
    if (p === '/api/system/wifi/scan') { await new Promise(r => setTimeout(r, SETUP ? 1600 : 300));
      return json(res, { cached: false, ageMs: 0, networks: SETUP ? [
        { ssid: 'DEMO-Home', rssi: -48, authmode: 3 }, { ssid: 'DEMO-Home', rssi: -63, authmode: 3 }, { ssid: 'DEMO-Home-5G', rssi: -58, authmode: 7 },
        { ssid: 'DEMO-Guest', rssi: -66, authmode: 0 }, { ssid: '', rssi: -60, authmode: 3 }, { ssid: 'DEMO-Neighbour', rssi: -77, authmode: 3 },
        { ssid: 'DEMO-Printer-Direct', rssi: -82, authmode: 4 }, { ssid: 'DEMO-Far-Away', rssi: -89, authmode: 6 }] : [{ ssid: 'DEMO-WIFI', rssi: -52, authmode: 3 }] }); }
    if (p === '/api/costean/mm40t/die-temp/capture' && req.method === 'POST') {
      const b = await body(req).catch(() => ({}));
      DIE_CAP = { state: 'done', label: b.label || 'test', completedChips: 30, totalChips: 30 };
      return json(res, DIE_CAP);
    }
    if (p === '/api/costean/mm40t/die-temp/capture') return json(res, { ...DIE_CAP, method: 'bm1370-adc-0xbd', chips: mockDieTemp().chips });
    if (p === '/api/costean/mm40t/chips' && m === 'POST') {
      const o = JSON.parse(await body(req) || '{}');
      if (o.action === 'step' && o.chip >= 0 && o.chip < 30) MOCK_CHIP_OFFS[o.chip] = Math.max(-24, Math.min(4, MOCK_CHIP_OFFS[o.chip] + (o.dir > 0 ? 1 : -1)));
      if (o.action === 'set' && o.chip >= 0 && o.chip < 30) MOCK_CHIP_OFFS[o.chip] = Math.max(-24, Math.min(4, Math.round((o.mhz - (PERF.frequency || 500)) / 6.25)));
      if (o.action === 'reset' && o.chip >= 0 && o.chip < 30) MOCK_CHIP_OFFS[o.chip] = 0;
      if (o.action === 'reset_all') MOCK_CHIP_OFFS.fill(0);
      if (o.action === 'suggest_run') MOCK_SUGGEST = { ...MOCK_SUGGEST, state: 'trial', activeChip: 7, trialRemainingS: 60 };
      if (o.action === 'suggest_stop') MOCK_SUGGEST = { ...MOCK_SUGGEST, state: 'stopped', activeChip: -1, trialRemainingS: 0 };
      return json(res, mockChips());
    }
    if (p === '/api/costean/mm40t/chips') return json(res, mockChips());
    if (p === '/api/costean/mm40t/die-temp') return json(res, mockDieTemp());
    if (p === '/api/costean/mm40t') return json(res, mm40t());
    if (p === '/api/costean' || p === '/api/costean/status') return json(res, costean());
    if (p === '/api/costean/history') return json(res, rollup());
    if (p === '/api/costean/events') return json(res, demoEventsAndLogs().meta);
    res.writeHead(404); return res.end('not found');
  }
  const f = path.join(ROOT, p === '/' ? 'index.html' : p);
  if (!f.startsWith(ROOT)) { res.writeHead(403); return res.end(); }
  if (fs.existsSync(f + '.gz')) { res.writeHead(200, { 'Content-Type': TYPES[path.extname(f)] || 'text/plain', 'Content-Encoding': 'gzip' }); return res.end(fs.readFileSync(f + '.gz')); }
  if (fs.existsSync(f) && fs.statSync(f).isFile()) { res.writeHead(200, { 'Content-Type': TYPES[path.extname(f)] || 'text/plain' }); return res.end(fs.readFileSync(f)); }
  res.writeHead(302, { Location: '/' }); res.end();
});
server.listen(PORT, '127.0.0.1', () => console.log(`DEMO mock Bitaxe Gamma 601/602 (${SC}) on http://127.0.0.1:${PORT} serving ${ROOT}`));
