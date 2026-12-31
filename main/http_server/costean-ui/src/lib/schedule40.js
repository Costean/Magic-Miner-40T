// 40t.2 Schedules tab helpers for the Magic Miner 40T (40t.3: standby windows, 40t.5: scheduled performance profiles).
// Pure functions, unit tested.
import { activeAt, hhmm, DAYS } from './costean.js';
import { profileLabel } from './mm40t.js';

export const TIMEOUT_CHOICES = [[-1, 'Off (never)'], [5, '5 minutes'], [10, '10 minutes'], [15, '15 minutes'], [30, '30 minutes'], [60, '60 minutes']];
/** displayTimeout from /api/system/info: -1 or 0 or missing = never (Off). */
export function timeoutValue(v) { const n = Number(v); return Number.isFinite(n) && n > 0 ? n : -1; }
export function timeoutLabel(v) { const n = timeoutValue(v); if (n < 0) return 'Off (never)'; return TIMEOUT_CHOICES.find(c => c[0] === n)?.[1] || n + ' minutes'; }
export const zoneLabel = z => String(z || '').replace(/_/g, ' ');
export const blankScreenWindow = () => ({ on: true, days: 0x7f, start: 22 * 60, end: 7 * 60, profile: 'none', lcd: 'dim', power: 'run', name: 'Night' });
export const blankProfileWindow = (profile = 'power_saving') => ({
  on: true, days: 0x7f, start: 22 * 60, end: 7 * 60, profile, lcd: 'normal', power: 'run',
  name: profile === 'power_saving' ? 'Night Power Saving' : profile === 'custom' ? 'Custom window' : 'Profile window',
});

export const VALID_PROFILES_40T = ['none', 'power_saving', 'balanced', 'performance', 'custom'];
const PROF_RANK = { power_saving: 1, balanced: 2, custom: 3, performance: 4, none: 99 };

export function profileChoices40(customProfile) {
  const saved = !!customProfile?.saved;
  const customTxt = saved
    ? `Custom (${customProfile.frequency} MHz / ${customProfile.coreVoltage} mV)`
    : 'Custom (save on Power & Tuning first)';
  return [
    { key: 'none', label: 'No profile change', disabled: false },
    { key: 'power_saving', label: 'Power Saving (500 MHz / 11000 mV)', disabled: false },
    { key: 'balanced', label: 'Balanced (600 MHz / 11500 mV)', disabled: false },
    { key: 'performance', label: 'Performance (675 MHz / 11500 mV)', disabled: false },
    { key: 'custom', label: customTxt, disabled: !saved },
  ];
}

/** 40T windows: each must set a mining profile, dim/turn off the screen, or put the miner in standby. */
export function validateScreenWindow(w, customSaved = true) {
  if (!Number.isInteger(w.start) || !Number.isInteger(w.end) || w.start < 0 || w.start >= 1440 || w.end < 0 || w.end >= 1440) return 'times must be 00:00-23:59';
  if (!(w.days & 0x7f)) return 'pick at least one day';
  if (w.power != null && w.power !== 'run' && w.power !== 'standby') return 'unknown power mode';
  const prof = w.profile || 'none';
  if (!VALID_PROFILES_40T.includes(prof)) return 'unknown mining profile';
  if (w.power === 'standby') {
    if (w.lcd && !['normal', 'dim', 'off'].includes(w.lcd)) return 'unknown screen mode';
  } else {
    if (w.lcd && !['normal', 'dim', 'off'].includes(w.lcd)) return 'unknown screen mode';
    if (prof === 'custom' && !customSaved) return 'save a Custom profile on Power & Tuning first';
    if ((!w.lcd || w.lcd === 'normal') && prof === 'none') return 'pick a profile, screen mode, or Standby';
  }
  if ((w.name || '').length > 19) return 'name is at most 19 characters';
  return null;
}
export function validateScreenSchedule(windows, customSaved = true) {
  if (windows.length > 8) return 'at most 8 windows';
  for (let i = 0; i < windows.length; i++) { const e = validateScreenWindow(windows[i], customSaved); if (e) return 'Window ' + (i + 1) + ': ' + e; }
  return null;
}
export function fmtLeft(s) {
  s = Math.max(0, Math.round(Number(s) || 0));
  if (s < 60) return s + ' s';
  const m = Math.floor(s / 60); return m + ' min' + (s % 60 ? ' ' + (s % 60) + ' s' : '');
}
/** lcd object from /api/costean/mm40t -> { mode, text } for "Screen now". */
export function screenStateText(lcd) {
  const mode = lcd?.screen || 'normal';
  const win = lcd?.scheduleWindow ? '“' + lcd.scheduleWindow + '”' : 'schedule';
  switch (lcd?.screenReason) {
    case 'fault': return { mode, text: 'On · FAULT / COOLING screen (always lit)' };
    case 'shutdown': return { mode, text: 'On · shutdown screen (always lit)' };
    case 'block': return { mode, text: 'On · BLOCK FOUND (always lit until dismissed)' };
    case 'timeout': return { mode, text: 'Off · screen timeout' + (lcd?.timeoutMin > 0 ? ' (' + lcd.timeoutMin + ' min)' : '') };
    case 'schedule': return { mode, text: (mode === 'off' ? 'Off' : 'Dimmed') + ' · ' + win + ' window' };
    default: return { mode, text: 'On · normal' };
  }
}

// ---------------- 40t.3 scheduled standby + 40t.5 scheduled profiles ----------------

/** Window "Mode" choices on the 40T: screen modes plus Standby (hashboard off for the window). */
export const WINDOW_MODES = [['normal', 'Screen normal'], ['dim', 'Dim screen'], ['off', 'Screen off'], ['standby', 'Standby (hashboard off)']];
/** Screen choices while a standby window runs. */
export const STANDBY_SCREEN = [['normal', 'Normal'], ['dim', 'Dim'], ['off', 'Screen off']];
export const isStandby = w => w?.power === 'standby';
/** Current Mode of a window (old windows have no power key: they are screen windows). */
export const windowMode = w => isStandby(w) ? 'standby' : (w?.lcd === 'off' ? 'off' : w?.lcd === 'dim' ? 'dim' : 'normal');
/** Returns the window with the new Mode applied (standby clears profile and keeps screen; a run mode keeps profile). */
export function setWindowMode(w, mode) {
  if (mode === 'standby') return { ...w, power: 'standby', profile: 'none', lcd: w.lcd && w.lcd !== 'normal' ? w.lcd : 'normal' };
  return { ...w, power: 'run', lcd: ['normal', 'dim', 'off'].includes(mode) ? mode : 'dim' };
}
export const blankStandbyWindow = () => ({ on: true, days: 0x7f, start: 22 * 60, end: 7 * 60, profile: 'none', lcd: 'normal', power: 'standby', name: 'Night standby' });
/** Normalize 40T schedule windows for saving: explicit power and valid profile (standby windows always have profile "none"). */
export const withPower = s => ({
  ...s,
  windows: (s.windows || []).map(w => {
    const sb = isStandby(w);
    const p = !sb && VALID_PROFILES_40T.includes(w.profile) ? w.profile : 'none';
    return { ...w, profile: p, power: sb ? 'standby' : 'run' };
  }),
});

/** 7x24 grid for the 40T week preview: cell = { lcd, standby, profile } or null. Standby wins, lowest-power profile wins, darkest screen wins. */
export function weekGrid40(windows) {
  const L = { off: 2, dim: 1, normal: 0 }, g = [];
  for (let d = 0; d < 7; d++) { const row = []; for (let h = 0; h < 24; h++) {
    let l = null, sb = false, prof = null;
    for (const w of windows) if (activeAt(w, d, h * 60 + 30)) {
      if (isStandby(w)) sb = true;
      if (w.lcd && w.lcd !== 'normal' && (l == null || L[w.lcd] > L[l])) l = w.lcd;
      const wp = !isStandby(w) && w.profile && w.profile !== 'none' ? w.profile : null;
      if (wp && (prof == null || (PROF_RANK[wp] || 99) < (PROF_RANK[prof] || 99))) prof = wp;
    }
    row.push(l || sb || prof ? { lcd: l, standby: sb, profile: sb ? null : prof } : null);
  } g.push(row); }
  return g;
}

/** Is a standby window active at this local time (Date in "local as UTC" form, like status.schedule.localTime)? */
export function standbyAt(windows, enabled, local) {
  if (!enabled || !local) return false;
  const wd = local.getUTCDay(), min = local.getUTCHours() * 60 + local.getUTCMinutes();
  return windows.some(w => isStandby(w) && activeAt(w, wd, min));
}

const hm = s => { const d = new Date(s * 1000); return hhmm(d.getUTCHours() * 60 + d.getUTCMinutes()); };
const dayHm = s => { const d = new Date(s * 1000); return DAYS[d.getUTCDay()] + ' ' + hhmm(d.getUTCHours() * 60 + d.getUTCMinutes()); };

/** "Miner now" from /api/costean/mm40t: { key, text, tone }. */
export function minerNowText(mm) {
  const sb = mm?.standby, sf = mm?.safety || {}, ph = mm?.shutdown?.phase || 'none', sp = mm?.scheduledProfile;
  const until = sb?.nextChangeLocal ? ' until ' + hm(sb.nextChangeLocal) : '';
  if (sf.state === 'fault' || ph === 'failed') return { key: 'fault', text: 'FAULT · the schedule waits (restart the miner to clear it)', tone: 'crit' };
  if (!sb) return { key: 'unknown', text: '—', tone: '' };
  switch (sb.mode) {
    case 'hold': return { key: 'hold', text: 'Scheduled standby · ' + (sb.clockValid ? 'checking the window' : 'waiting for network time'), tone: 'blue' };
    case 'standby': return ph === 'safe'
      ? { key: 'standby', text: 'Scheduled standby' + until, tone: 'blue' }
      : { key: 'entering', text: 'Entering scheduled standby · safe shutdown running', tone: 'acc' };
    case 'override': return { key: 'override', text: 'Manual override' + until, tone: 'acc' };
    case 'manual_off': return { key: 'manual_off', text: 'Shut down by hand · the schedule will not start it', tone: 'acc' };
    default:
      if (ph !== 'none') return { key: 'shutdown', text: ph === 'safe' ? 'Shut down (safe to unplug)' : 'Shutting down', tone: 'acc' };
      if (sf.hashboard?.startsWith('off')) return { key: 'mining', text: 'Board off · ' + sf.hashboard.replace(/^off: /, ''), tone: 'teal' };
      if (sp?.mode === 'scheduled') {
        const spUntil = sp.nextChangeLocal ? ' until ' + hm(sp.nextChangeLocal) : '';
        return { key: 'scheduled_profile', text: 'Scheduled: ' + profileLabel(sp.profile) + spUntil, tone: 'ok' };
      }
      if (sp?.mode === 'override') {
        const spUntil = sp.nextChangeLocal ? ' until ' + hm(sp.nextChangeLocal) : '';
        return { key: 'profile_override', text: 'Manual override (' + profileLabel(mm.profile) + ')' + spUntil, tone: 'acc' };
      }
      if (sp?.mode === 'thermal_hold') {
        return { key: 'thermal_hold', text: 'Thermal hold · ' + sp.effectiveFrequency + ' MHz', tone: 'warn' };
      }
      return { key: 'mining', text: 'Mining' + (mm?.profile ? ' · ' + profileLabel(mm.profile) : ''), tone: 'teal' };
  }
}

/** "Next power change" line. */
export function nextPowerText(mm, enabled) {
  const sb = mm?.standby;
  if (!sb) return '—';
  if (!sb.clockValid) return 'waiting for network time';
  if (!enabled) return 'schedules off';
  if (!sb.nextChangeLocal) return 'no standby in the next 8 days';
  return (sb.nextChange === 'run' ? 'Mining resumes ' : 'Standby starts ') + dayHm(sb.nextChangeLocal);
}

export const STANDBY_NOTE = 'Standby runs the same safe shutdown as the Shut down button (hashrate stops, clock ramps to 50 MHz, voltage ramps down, PSU output switches off, board cools to 45 °C). Once cool, the fans stay at 25 % until the window ends, then the miner restarts like pressing Start mining.';
