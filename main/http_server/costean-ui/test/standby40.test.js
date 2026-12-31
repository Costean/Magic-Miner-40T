import { describe, it, expect } from 'vitest';
import { WINDOW_MODES, STANDBY_SCREEN, isStandby, windowMode, setWindowMode, blankStandbyWindow, withPower, weekGrid40,
  standbyAt, minerNowText, nextPowerText, STANDBY_NOTE, validateScreenSchedule, blankScreenWindow } from '../src/lib/schedule40.js';
import { shutdownView } from '../src/lib/mm40t.js';
import fs from 'node:fs';

const night = { on: true, days: 127, start: 1320, end: 420, profile: 'none', lcd: 'dim', name: 'Night screen' };   // saved before 40t.3
const standby = blankStandbyWindow();
const local = (day, hh, mm) => new Date(Date.UTC(2026, 11, 13 + day, hh, mm));   // Dec 13 2026 is a Sunday
const loc = (h, m) => 1797000000 - (1797000000 % 86400) + h * 3600 + m * 60;       // local epoch seconds, midnight + h:m

describe('40t.3 standby windows in the Schedules tab', () => {
  it('offers Standby next to the screen modes', () => {
    expect(WINDOW_MODES.map(m => m[0])).toEqual(['normal', 'dim', 'off', 'standby']);
    expect(STANDBY_SCREEN.map(m => m[0])).toEqual(['normal', 'dim', 'off']);
  });
  it('an old saved "Night screen" window has no power key and is a screen window', () => {
    expect(isStandby(night)).toBe(false);
    expect(windowMode(night)).toBe('dim');
    expect(validateScreenSchedule([night])).toBeNull();
    expect(withPower({ enabled: true, tz: 'America/Toronto', windows: [night] }).windows[0]).toMatchObject({ power: 'run', lcd: 'dim', name: 'Night screen' });
  });
  it('switching Mode keeps the times and days; standby may use a normal screen', () => {
    const s = setWindowMode(night, 'standby');
    expect(s).toMatchObject({ power: 'standby', start: 1320, end: 420, days: 127, name: 'Night screen' });
    expect(windowMode(s)).toBe('standby');
    const back = setWindowMode(s, 'off');
    expect(back).toMatchObject({ power: 'run', lcd: 'off' });
    expect(standby).toMatchObject({ start: 1320, end: 420, power: 'standby', lcd: 'normal' });
    expect(validateScreenSchedule([standby])).toBeNull();
    expect(validateScreenSchedule([{ ...standby, lcd: 'dim' }])).toBeNull();
    expect(validateScreenSchedule([{ ...standby, power: 'sleep' }])).toMatch(/unknown power mode/);
    expect(validateScreenSchedule([{ ...blankScreenWindow(), lcd: 'normal' }])).toMatch(/Standby/);
  });
  it('week grid marks standby distinctly, midnight-crossing and overlapping', () => {
    const dim = { on: true, days: 127, start: 20 * 60, end: 23 * 60, lcd: 'dim', power: 'run' };
    const g = weekGrid40([dim, standby]);
    expect(g[3][21]).toEqual({ lcd: 'dim', standby: false, profile: null });
    expect(g[3][22]).toEqual({ lcd: 'dim', standby: true, profile: null });
    expect(g[3][23]).toEqual({ lcd: null, standby: true, profile: null });   // standby runs 22:00 to 07:00 next day
    expect(g[4][3]).toEqual({ lcd: null, standby: true, profile: null });
    expect(g[4][7]).toBeNull();
    expect(weekGrid40([])[0].every(c => c === null)).toBe(true);
    expect(weekGrid40([{ ...standby, on: false }])[1][2]).toBeNull();
  });
  it('knows when a standby window covers the local time now (save warning)', () => {
    expect(standbyAt([standby], true, local(2, 23, 0))).toBe(true);
    expect(standbyAt([standby], true, local(3, 6, 59))).toBe(true);
    expect(standbyAt([standby], true, local(3, 7, 0))).toBe(false);
    expect(standbyAt([standby], false, local(2, 23, 0))).toBe(false);
    expect(standbyAt([night], true, local(2, 23, 0))).toBe(false);
  });
  it('describes "Miner now"', () => {
    const base = { shutdown: { phase: 'none' }, safety: { state: 'running', hashboard: 'running' } };
    expect(minerNowText({ ...base, standby: { mode: 'run', clockValid: true } }).text).toBe('Mining');
    expect(minerNowText({ ...base, standby: { mode: 'standby', nextChangeLocal: loc(7, 0) }, shutdown: { phase: 'safe' } })).toMatchObject({ key: 'standby', text: 'Scheduled standby until 07:00' });
    expect(minerNowText({ ...base, standby: { mode: 'standby' }, shutdown: { phase: 'cooling' } }).key).toBe('entering');
    expect(minerNowText({ ...base, standby: { mode: 'override', nextChangeLocal: loc(7, 0) } }).text).toBe('Manual override until 07:00');
    expect(minerNowText({ ...base, standby: { mode: 'hold', clockValid: false } }).text).toMatch(/waiting for network time/);
    expect(minerNowText({ ...base, standby: { mode: 'manual_off' } }).text).toMatch(/will not start it/);
    expect(minerNowText({ ...base, standby: { mode: 'run' }, safety: { state: 'off', hashboard: 'off: no pool configured' } }).text).toBe('Board off · no pool configured');
    expect(minerNowText({ ...base, standby: { mode: 'standby' }, safety: { state: 'fault' } }).key).toBe('fault');
    expect(minerNowText(null).text).toBe('—');
  });
  it('describes the next power change', () => {
    const mm = { standby: { clockValid: true, nextChangeLocal: loc(22, 0), nextChange: 'standby' } };
    expect(nextPowerText(mm, true)).toMatch(/^Standby starts \w{3} 22:00$/);
    expect(nextPowerText({ standby: { clockValid: true, nextChangeLocal: loc(7, 0), nextChange: 'run' } }, true)).toMatch(/^Mining resumes \w{3} 07:00$/);
    expect(nextPowerText(mm, false)).toBe('schedules off');
    expect(nextPowerText({ standby: { clockValid: false } }, true)).toBe('waiting for network time');
    expect(nextPowerText({ standby: { clockValid: true, nextChangeLocal: null } }, true)).toBe('no standby in the next 8 days');
    expect(STANDBY_NOTE).toMatch(/same safe shutdown as the Shut down button/);
    expect(STANDBY_NOTE).toMatch(/fans stay at 25 %/);
  });
  it('dashboard: scheduled standby replaces SAFE TO UNPLUG, manual shutdown unchanged', () => {
    const v = shutdownView({ shutdown: { phase: 'safe', railMv: 120, lastPowerOff: 'clean' }, standby: { mode: 'standby', window: 'Night standby', inStandbyWindow: true, nextChangeLocal: loc(7, 0) } });
    expect(v.active && v.standby && v.safe).toBe(true);
    expect(v.resume).toBe('07:00');
    expect(v.text).toMatch(/fans are at 25 %/);
    const h = shutdownView({ shutdown: { phase: 'none' }, safety: { state: 'off' }, standby: { mode: 'hold', clockValid: false } });
    expect(h.active && h.standby).toBe(true);
    expect(h.text).toMatch(/Waiting for network time/);
    const m = shutdownView({ shutdown: { phase: 'safe', railMv: 80 }, standby: { mode: 'manual_off' } });
    expect(m.standby).toBeUndefined(); expect(m.safe).toBe(true); expect(m.text).toMatch(/Safe to unplug/);
    // while the scheduled shutdown is still running the normal progress steps are shown
    expect(shutdownView({ shutdown: { phase: 'cooling' }, standby: { mode: 'standby' } }).step).toBe(2);
  });
  it('the page has the Standby controls, status lines and note; Start mining uses the override start', () => {
    const page = fs.readFileSync(new URL('../src/pages/Schedules40.svelte', import.meta.url), 'utf8');
    for (const id of ['miner-now', 'next-power', 'window-mode', 'standby-note', 'add-standby', 'save-warn']) expect(page).toContain('data-testid="' + id + '"');
    expect(page).toMatch(/weekGrid40/);
    expect(page).toMatch(/api\.startMining\(\)/);
    const dash = fs.readFileSync(new URL('../src/pages/Dashboard.svelte', import.meta.url), 'utf8');
    expect(dash).toMatch(/api\.startMining\(\)/);
    expect(dash).toMatch(/SCHEDULED STANDBY/);
    const api = fs.readFileSync(new URL('../src/lib/api.js', import.meta.url), 'utf8');
    expect(api).toMatch(/restart\?normal=1&start=1/);
  });
});
