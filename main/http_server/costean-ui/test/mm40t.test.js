import { describe, it, expect } from 'vitest';
import { profileFor, checkFreq, checkVolt, checkHostname, checkTemp, checkFan, perfBody, PROFILES, shutdownView, tripBanner, SHUTDOWN_CONFIRM, SHUTDOWN_STEPS } from '../src/lib/mm40t.js';

const cur = { profile: 'power_saving', frequency: 500, coreVoltage: 11000, temptarget: 65, autofanspeed: true, manualFanSpeed: 100, hostname: 'MagicMiner40T' };

describe('mm40t limits', () => {
  it('matches profiles', () => {
    expect(profileFor(500, 11000)).toBe('power_saving');
    expect(profileFor(600, 11500)).toBe('balanced');
    expect(profileFor(675, 11500)).toBe('performance');
    expect(profileFor(625, 11500)).toBe('custom');
  });
  it('clamps frequency and voltage', () => {
    expect(checkFreq(675)).toBeNull(); expect(checkFreq(681.25)).toBeNull(); expect(checkFreq(850)).toBeNull();
    expect(checkFreq(851)).toMatch(/850/); expect(checkFreq(856.25)).toMatch(/850/);
    expect(checkFreq(393.75)).toMatch(/400/); expect(checkFreq(601)).toMatch(/grid/); expect(checkFreq(606.25)).toBeNull();
    expect(checkVolt(11500)).toBeNull(); expect(checkVolt(11600)).toBeNull(); expect(checkVolt(11700)).toBeNull();
    expect(checkVolt(11710)).toMatch(/11700/); expect(checkVolt(11510)).toBeNull(); expect(checkVolt(10400)).toMatch(/10500/);
  });
  it('hostname, temp, fan', () => {
    expect(checkHostname('MagicMiner40T')).toBeNull(); expect(checkHostname('-x')).not.toBeNull(); expect(checkHostname('a_b')).not.toBeNull();
    expect(checkHostname('a'.repeat(33))).not.toBeNull();
    expect(checkTemp(72)).toBeNull(); expect(checkTemp(73)).not.toBeNull(); expect(checkTemp(34)).not.toBeNull();
    expect(checkFan(25)).toBeNull(); expect(checkFan(24)).not.toBeNull();
  });
});

describe('perfBody', () => {
  it('profile select sends only the key', () => {
    expect(perfBody({ ...cur, profile: 'balanced' }, cur).body).toEqual({ profile: 'balanced' });   // a profile never touches the target
    expect(perfBody({ ...cur, profile: 'balanced', temptarget: 70 }, cur).body).toEqual({ profile: 'balanced', temptarget: 70 });   // the slider does
    expect(PROFILES.filter(p => p.key !== 'custom').every(p => p.temptarget === 65)).toBe(true);
  });
  it('custom sends frequency and voltage inside the clamp', () => {
    expect(perfBody({ ...cur, profile: 'custom', frequency: 625, coreVoltage: 11300 }, cur).body).toEqual({ profile: 'custom', frequency: 625, coreVoltage: 11300 });
    expect(perfBody({ ...cur, profile: 'custom', frequency: 700, coreVoltage: 11300 }, cur).body).toEqual({ profile: 'custom', frequency: 700, coreVoltage: 11300 });
    expect(perfBody({ ...cur, profile: 'custom', frequency: 850, coreVoltage: 11300 }, cur).body).toEqual({ profile: 'custom', frequency: 850, coreVoltage: 11300 });
    expect(perfBody({ ...cur, profile: 'custom', frequency: 851, coreVoltage: 11300 }, cur).error).toMatch(/850/);
    expect(perfBody({ ...cur, profile: 'custom', frequency: 856.25, coreVoltage: 11300 }, cur).error).toMatch(/850/);
    expect(PROFILES.find(p => p.key === 'performance').frequency).toBe(675);
    expect(perfBody({ ...cur, profile: 'custom', frequency: 600, coreVoltage: 11700 }, cur).body).toEqual({ profile: 'custom', frequency: 600, coreVoltage: 11700 });
    expect(perfBody({ ...cur, profile: 'custom', frequency: 600, coreVoltage: 11710 }, cur).error).toMatch(/11700/);
    expect(perfBody({ ...cur, profile: 'custom', frequency: 600, coreVoltage: 12000 }, cur).error).toMatch(/11700/);
    expect(PROFILES.find(p => p.key === 'balanced').coreVoltage).toBe(11500);
    expect(PROFILES.find(p => p.key === 'performance').coreVoltage).toBe(11500);
  });
  it('manual fan and device name', () => {
    expect(perfBody({ ...cur, autofanspeed: false, manualFanSpeed: 40, hostname: 'Shed-40T' }, cur).body).toEqual({ hostname: 'Shed-40T', autofanspeed: false, manualFanSpeed: 40 });
    expect(perfBody({ ...cur, autofanspeed: false, manualFanSpeed: 10 }, cur).error).toMatch(/25/);
  });
});

describe('40t.17 trip banner', () => {
  const mm = (safety, phase = 'none') => ({ safety, shutdown: { phase } });
  it('says overheat only for a thermal trip', () => {
    const b = tripBanner(mm({ state: 'cooling', lastTrip: 'ASIC above 80 C', lastTripThermal: true }), { overheat_mode: 1 });
    expect(b).toMatch(/^Overheat protection tripped: ASIC above 80 C/); expect(b).toMatch(/restarts by itself/);
    expect(b).not.toMatch(/Manual profile|auto-tune/);
    const f = tripBanner(mm({ state: 'fault', lastTrip: 'temperature sensor unavailable', lastTripThermal: false }), { overheat_mode: 1 });
    expect(f).toMatch(/^Safety shutdown: temperature sensor unavailable/); expect(f).not.toMatch(/[Oo]verheat/);
    expect(f).toMatch(/until the miner is restarted/);
    for (const t of ['PSU not answering', 'PSU voltage readback more than 3 % off', 'fan failure (0 rpm)', 'PSU output current above 140 A'])
      expect(tripBanner(mm({ state: 'fault', lastTrip: t, lastTripThermal: false }), { overheat_mode: 1 })).toMatch(new RegExp('^Safety shutdown: ' + t.replace(/[()%]/g, '.')));
    // older firmware without lastTripThermal: decided from the text
    expect(tripBanner(mm({ state: 'fault', lastTrip: 'board sensor above 105 C' }), {})).toMatch(/^Overheat protection tripped/);
  });
  it('no banner while running, or during our own shutdown', () => {
    expect(tripBanner(mm({ state: 'running', lastTrip: 'ASIC above 80 C' }), { overheat_mode: 0 })).toBe('');
    expect(tripBanner(mm({ state: 'off', lastTrip: 'none' }, 'cooling'), { overheat_mode: 0 })).toBe('');
    expect(tripBanner(mm({ state: 'fault', lastTrip: 'PSU did not switch the hashboard off' }, 'failed'), { overheat_mode: 1 })).toMatch(/^Safety shutdown: PSU did not switch/);
  });
  it('other boards keep their own wording', () => {
    expect(tripBanner(null, { overheat_mode: 1 })).toMatch(/Manual profile with auto-tune off/);
    expect(tripBanner(null, { overheat_mode: 0 })).toBe('');
  });
});

describe('40t.17 shutdown view', () => {
  it('confirm text is the agreed wording', () => {
    expect(SHUTDOWN_CONFIRM).toBe('Stop hashing and power down the hashboard? You can unplug the miner once it says Safe to unplug.');
    expect(SHUTDOWN_STEPS.map(s => s.key)).toEqual(['ramping', 'rail_off', 'cooling', 'safe']);
  });
  it('walks the phases', () => {
    expect(shutdownView(null).active).toBe(false);
    expect(shutdownView({}).active).toBe(false);                       // firmware before 40t.17
    expect(shutdownView({ shutdown: { phase: 'none' } }).active).toBe(false);
    const r = shutdownView({ shutdown: { phase: 'requested' } }); expect(r.active && r.step === 0 && !r.safe).toBe(true);
    expect(shutdownView({ shutdown: { phase: 'ramping' } }).step).toBe(0);
    expect(shutdownView({ shutdown: { phase: 'rail_off' } }).step).toBe(1);
    const c = shutdownView({ shutdown: { phase: 'cooling', railMv: 120, coolSeconds: 17, coolTargetC: 45 } });
    expect(c.step).toBe(2); expect(c.text).toMatch(/0\.1 V/); expect(c.text).toMatch(/45 °C/); expect(c.text).toMatch(/17 s/); expect(c.text).toMatch(/unplug yet/);
    const s = shutdownView({ shutdown: { phase: 'safe', railMv: 80 } });
    expect(s.safe && s.step === 3).toBe(true); expect(s.text).toMatch(/^Safe to unplug/);
    const f = shutdownView({ shutdown: { phase: 'failed', railMv: 10480 } });
    expect(f.failed && f.step === -1).toBe(true); expect(f.text).toMatch(/Do not unplug/);
  });
});

describe('40t.18 stale overheat_mode on the 40T', () => {
  const mm = (safety, phase = 'none') => ({ safety, shutdown: { phase } });
  it('no banner while hashing even if overheat_mode is 1', () => {
    expect(tripBanner(mm({ state: 'running', lastTrip: 'none' }), { overheat_mode: 1 })).toBe('');
    expect(tripBanner(mm({ state: 'off', lastTrip: 'none' }), { overheat_mode: 1 })).toBe('');
  });
  it('a real fault still shows its own reason', () => {
    expect(tripBanner(mm({ state: 'fault', lastTrip: 'PSU did not switch the hashboard off', lastTripThermal: false }, 'failed'), { overheat_mode: 1 })).toMatch(/^Safety shutdown: PSU did not switch the hashboard off/);
  });
});
