// Magic Miner 40T performance configuration helpers. Pure functions, unit tested.
// The firmware enforces the same limits (main/mm40t/mm40t_core.c); this only gives a clear message before sending.
export const DEFAULT_LIMITS = { freqMin: 400, freqMax: 850, freqStep: 6.25, voltMin: 10500, voltMax: 11700, tempMin: 35, tempMax: 72, fanMin: 25 };

export const PROFILES = [
  { key: 'power_saving', name: 'Power Saving', frequency: 500, coreVoltage: 11000, temptarget: 65, dot: 'green' },
  { key: 'balanced', name: 'Balanced', frequency: 600, coreVoltage: 11500, temptarget: 65, dot: 'blue' },
  { key: 'performance', name: 'Performance', frequency: 675, coreVoltage: 11500, temptarget: 65, dot: 'yellow' },
  { key: 'custom', name: 'Custom', dot: 'gear' },
];

export function profileFor(freq, mv) {
  const p = PROFILES.find(p => p.frequency === Number(freq) && p.coreVoltage === Number(mv));
  return p ? p.key : 'custom';
}

export function checkFreq(f, L = DEFAULT_LIMITS) {
  f = Number(f);
  if (!Number.isFinite(f)) return 'Frequency must be a number';
  if (f > L.freqMax) return `Frequency above the ${L.freqMax} MHz limit`;
  if (f < L.freqMin) return `Frequency below the ${L.freqMin} MHz minimum`;
  const k = f / L.freqStep;
  if (Math.abs(k - Math.round(k)) > 0.01) return `Frequency must be on the ${L.freqStep} MHz grid`;
  return null;
}

export function checkVolt(v, L = DEFAULT_LIMITS) {
  v = Number(v);
  if (!Number.isInteger(v)) return 'Voltage must be a whole number of mV';
  if (v > L.voltMax) return `Voltage above the ${L.voltMax} mV limit`;
  if (v < L.voltMin) return `Voltage below the ${L.voltMin} mV minimum`;
  return null;
}

export function checkHostname(h) {
  if (typeof h !== 'string' || !/^[A-Za-z0-9](?:[A-Za-z0-9-]{0,30}[A-Za-z0-9])?$/.test(h))
    return 'Device name: 1-32 letters, digits or -, not starting or ending with -';
  return null;
}

export function checkTemp(t, L = DEFAULT_LIMITS) {
  t = Number(t);
  return Number.isInteger(t) && t >= L.tempMin && t <= L.tempMax ? null : `Target temperature must be ${L.tempMin}-${L.tempMax} °C`;
}

export function checkFan(p, L = DEFAULT_LIMITS) {
  p = Number(p);
  return Number.isInteger(p) && p >= L.fanMin && p <= 100 ? null : `Manual fan speed must be ${L.fanMin}-100 %`;
}

/** Body for PATCH /api/costean {mm40t: ...}, or {error}. A stock profile sends only its key (the firmware applies
 *  frequency, voltage and target temp); an explicit target temp still wins, like the firmware. */
export function perfBody(form, cur, L = DEFAULT_LIMITS) {
  const b = {};
  if (form.profile !== 'custom') {
    if (form.profile !== cur.profile) b.profile = form.profile;
  } else {
    const e = checkFreq(form.frequency, L) || checkVolt(form.coreVoltage, L);
    if (e) return { error: e };
    if (cur.profile !== 'custom') b.profile = 'custom';
    if (Number(form.frequency) !== cur.frequency) b.frequency = Number(form.frequency);
    if (Number(form.coreVoltage) !== cur.coreVoltage) b.coreVoltage = Number(form.coreVoltage);
  }
  const e = checkHostname(form.hostname) || checkTemp(form.temptarget, L) || (!form.autofanspeed && checkFan(form.manualFanSpeed, L));
  if (e) return { error: e };
  if (form.hostname !== cur.hostname) b.hostname = form.hostname;
  if (Number(form.temptarget) !== cur.temptarget) b.temptarget = Number(form.temptarget);   // a profile never changes the target; the slider does
  if (!!form.autofanspeed !== !!cur.autofanspeed) b.autofanspeed = !!form.autofanspeed;
  if (!form.autofanspeed && Number(form.manualFanSpeed) !== cur.manualFanSpeed) b.manualFanSpeed = Number(form.manualFanSpeed);
  return { body: b };
}

// ---- 40t.17: safe shutdown + real trip reason ----
export const SHUTDOWN_CONFIRM = 'Stop hashing and power down the hashboard? You can unplug the miner once it says Safe to unplug.';
export const SHUTDOWN_STEPS = [
  { key: 'ramping', label: 'Stop & ramp down' },
  { key: 'rail_off', label: 'Rail off' },
  { key: 'cooling', label: 'Cooling' },
  { key: 'safe', label: 'Safe to unplug' },
];

/** What the dashboard shows for GET /api/costean/mm40t .shutdown (firmware 40t.17+; older firmware has none). */
export function shutdownView(mm) {
  const sd = mm?.shutdown;
  const phase = sd?.phase || 'none';
  // 40t.3 scheduled standby: the same shutdown, started by a Standby window (or a boot held inside one)
  const sb = mm?.standby, sbMode = sb?.mode;
  const at = s => { const d = new Date(s * 1000); return String(d.getUTCHours()).padStart(2, '0') + ':' + String(d.getUTCMinutes()).padStart(2, '0'); };
  const resume = sb?.nextChangeLocal && sb?.inStandbyWindow ? at(sb.nextChangeLocal) : '';
  if (sbMode === 'hold' && phase === 'none' && mm?.safety?.state !== 'fault')
    return { active: true, phase: 'hold', safe: true, failed: false, standby: true, step: -1, resume,
      text: 'Scheduled standby: the miner restarted inside a standby window, so the hashboard stays off (PSU off, fans at 25 %). ' + (sb.clockValid ? 'Checking the window.' : 'Waiting for network time to know when the window ends.') };
  if (sbMode === 'standby' && phase === 'safe')
    return { active: true, phase, safe: true, failed: false, standby: true, step: SHUTDOWN_STEPS.length, resume, lastPowerOff: sd.lastPowerOff,
      text: 'Scheduled standby' + (sb.window ? ' (“' + sb.window + '” window)' : '') + '. The hashboard rail is off and the fans are at 25 %. Mining starts again by itself' + (resume ? ' at ' + resume : ' when the window ends') + ', or press Start mining to mine until then.' };
  if (phase === 'none') return { active: false, phase, step: -1, text: '' };
  const safe = phase === 'safe', failed = phase === 'failed';
  const step = failed ? -1 : phase === 'requested' ? 0 : SHUTDOWN_STEPS.findIndex(s => s.key === phase);
  const volts = ((Number(sd.railMv) || 0) / 1000).toFixed(1) + ' V', t = sd.coolTargetC ?? 45, secs = Number(sd.coolSeconds) || 0;
  let text;
  if (failed) text = 'The PSU did not confirm the hashboard rail is off. Do not unplug under load. Check the logs, then restart the miner.';
  else if (safe) text = 'Safe to unplug. The hashboard rail is off (' + volts + ') and the fans are at minimum.';
  else if (phase === 'cooling') text = 'Hashboard rail is off (' + volts + '). Fans run at 100 % until the board is at ' + t + ' °C or below (' + secs + ' s so far). Don\'t unplug yet.';
  else if (phase === 'rail_off') text = 'Chips into reset and the PSU output off. Don\'t unplug yet.';
  else text = 'Stopping hashing, ramping the clock to 50 MHz and the voltage down. Don\'t unplug yet.';
  return { active: true, phase, safe, failed, step, text, lastPowerOff: sd.lastPowerOff };
}

const BITAXE_OVERHEAT = 'Overheat protection tripped. Cooling is forced to 100 % and Costean OS switched to the Manual profile with auto-tune off.';
/** Warning banner text. The 40T reports the real trip (only ASIC > 80 C / board > 105 C are "overheat");
 *  other boards keep their own wording. '' = no banner. */
export function tripBanner(mm, info) {
  if (!mm) return info?.overheat_mode ? BITAXE_OVERHEAT : '';
  const s = mm.safety || {};
  const sd = mm.shutdown?.phase || 'none';
  if (sd !== 'none' && sd !== 'failed') return '';            // our own shutdown: the shutdown card explains it
  const trip = s.lastTrip && s.lastTrip !== 'none' ? s.lastTrip : '';
  const thermal = s.lastTripThermal ?? /above (80|105) C/.test(trip);
  if (s.state === 'cooling') return 'Overheat protection tripped: ' + (trip || 'temperature too high') + '. The hashboard is off and the fans run at 100 % until it has cooled down, then it restarts by itself.';
  if (s.state === 'fault') return (thermal ? 'Overheat protection tripped' : 'Safety shutdown') + ': ' + (trip || 'hardware fault') + '. The hashboard is off and the fans run at 100 %. It stays off until the miner is restarted.';
  // 40t.18: while the safety layer says running/off, a stale overheat_mode flag is not a shutdown: no banner.
  return '';
}

// ---- 40t.4: failover auto-reboot ----
export const FAILOVER_REBOOT_OPTIONS = [
  { value: 0, label: 'Off' },
  { value: 15, label: '15 min' },
  { value: 30, label: '30 min' },
  { value: 60, label: '60 min' },
  { value: 120, label: '2 hr' },
];

export function failoverLabel(min) {
  const m = Number(min) || 0;
  if (m === 0) return 'Off';
  if (m % 60 === 0 && m >= 120) return (m / 60) + ' hr';
  return m + ' min';
}

export function failoverOptions(current) {
  const v = Number(current);
  if (!Number.isFinite(v) || v < 0 || FAILOVER_REBOOT_OPTIONS.some(o => o.value === v)) return FAILOVER_REBOOT_OPTIONS;
  return [...FAILOVER_REBOOT_OPTIONS, { value: v, label: failoverLabel(v) }].sort((a, b) => a.value - b.value);
}

export function failoverDuration(sec) {
  const s = Math.max(0, Math.floor(Number(sec) || 0));
  if (s < 60) return s + ' s';
  const m = Math.floor(s / 60), r = s % 60;
  if (m < 60) return r ? m + 'm ' + r + 's' : m + ' min';
  const h = Math.floor(m / 60), rm = m % 60;
  return rm ? h + 'h ' + rm + 'm' : h + ' hr';
}

export function failoverStatusText(fo) {
  if (!fo || !fo.rebootMin) return '';
  const st = fo.state || 'idle';
  if (st === 'shutting_down') return 'Main pool is reachable — ramping the hashboard down safely before restarting…';
  if (st === 'probing') return 'On fallback for ' + failoverDuration(fo.onFallbackSeconds) + ' — checking if the main pool is reachable…';
  if (st === 'waiting_retry') {
    const next = fo.nextProbeSeconds > 0 ? ' Next check in ' + failoverDuration(fo.nextProbeSeconds) + '.' : '';
    return 'On fallback for ' + failoverDuration(fo.onFallbackSeconds) + ' — main pool still unreachable (no reboot).' + next;
  }
  if (st === 'tracking') {
    const next = fo.nextProbeSeconds > 0 ? ' Checking main pool in ' + failoverDuration(fo.nextProbeSeconds) + '.' : '';
    return 'On fallback for ' + failoverDuration(fo.onFallbackSeconds) + '.' + next;
  }
  return '';
}

// ---- 40t.5: saved Custom profile + scheduled performance profiles ----

export function profileLabel(key) {
  return PROFILES.find(p => p.key === key)?.name || (key === 'custom' ? 'Custom' : key || '—');
}

/** Validate and build { customProfile: { frequency, coreVoltage } } for PATCH /api/costean {mm40t}. */
export function customProfileBody(form, curCustom, L = DEFAULT_LIMITS) {
  const e = checkFreq(form.frequency, L) || checkVolt(form.coreVoltage, L);
  if (e) return { error: e };
  const f = Number(form.frequency), v = Number(form.coreVoltage);
  if (curCustom?.saved && curCustom.frequency === f && curCustom.coreVoltage === v) return { body: {} };
  return { body: { customProfile: { frequency: f, coreVoltage: v } } };
}

/** Banner info for Power & Tuning when a scheduled profile window is active, overridden, or in thermal hold. */
export function scheduledProfileBanner(mm) {
  const sp = mm?.scheduledProfile;
  if (!sp || !sp.mode || sp.mode === 'baseline' || sp.mode === 'standby') return null;
  const win = sp.window ? '“' + sp.window + '” window' : 'schedule window';
  const until = sp.nextChangeHHMM ? ' until ' + sp.nextChangeHHMM : '';
  const baseName = profileLabel(mm?.profile);
  const basePt = mm?.frequency && mm?.coreVoltage ? baseName + ' (' + mm.frequency + ' MHz / ' + mm.coreVoltage + ' mV)' : baseName;
  if (sp.mode === 'scheduled') {
    const pName = profileLabel(sp.profile);
    return {
      tone: 'ok',
      title: 'Schedule active: ' + pName + ' (' + sp.effectiveFrequency + ' MHz / ' + sp.effectiveVoltage + ' mV)',
      text: 'Running from ' + win + until + '. Returns to your baseline ' + basePt + ' when the window ends. Saving a profile change below overrides this window' + until + '.',
    };
  }
  if (sp.mode === 'override') {
    return {
      tone: 'acc',
      title: 'Manual override active' + until,
      text: 'Holding your manual choice (' + basePt + ') while ' + win + ' is paused. The next scheduled window applies as usual.',
    };
  }
  if (sp.mode === 'thermal_hold') {
    return {
      tone: 'warn',
      title: 'Thermal hold during ' + win,
      text: 'Stepped down to ' + sp.effectiveFrequency + ' MHz / ' + sp.effectiveVoltage + ' mV until the window ends. Your baseline ' + basePt + ' was not changed.',
    };
  }
  return null;
}
