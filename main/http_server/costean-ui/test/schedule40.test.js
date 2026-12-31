import { describe, it, expect } from 'vitest';
import { TIMEOUT_CHOICES, timeoutValue, timeoutLabel, validateScreenSchedule, blankScreenWindow, screenStateText, fmtLeft, zoneLabel } from '../src/lib/schedule40.js';
import fs from 'node:fs';

describe('40t.2 Schedules tab helpers', () => {
  it('screen timeout choices start with Off (never) and include the minute choices', () => {
    expect(TIMEOUT_CHOICES[0]).toEqual([-1, 'Off (never)']);
    expect(TIMEOUT_CHOICES.map(c => c[0])).toEqual([-1, 5, 10, 15, 30, 60]);
    expect(timeoutValue(-1)).toBe(-1); expect(timeoutValue(0)).toBe(-1); expect(timeoutValue(undefined)).toBe(-1);
    expect(timeoutValue(15)).toBe(15);
    expect(timeoutLabel(-1)).toBe('Off (never)'); expect(timeoutLabel(30)).toBe('30 minutes'); expect(timeoutLabel(7)).toBe('7 minutes');
  });
  it('screen windows must dim or switch the screen off', () => {
    const w = blankScreenWindow();
    expect(w).toMatchObject({ days: 127, start: 1320, end: 420, lcd: 'dim', profile: 'none', name: 'Night' });
    expect(validateScreenSchedule([w])).toBeNull();
    expect(validateScreenSchedule([{ ...w, lcd: 'off' }])).toBeNull();
    expect(validateScreenSchedule([{ ...w, lcd: 'normal' }])).toMatch(/pick a profile, screen mode, or Standby/);
    expect(validateScreenSchedule([{ ...w, days: 0 }])).toMatch(/pick at least one day/);
    expect(validateScreenSchedule(Array(9).fill(w))).toBe('at most 8 windows');
  });
  it('describes the current screen state and why', () => {
    expect(screenStateText({ screen: 'normal', screenReason: 'normal' }).text).toBe('On · normal');
    expect(screenStateText({ screen: 'dim', screenReason: 'schedule', scheduleWindow: 'Night' }).text).toBe('Dimmed · “Night” window');
    expect(screenStateText({ screen: 'off', screenReason: 'schedule', scheduleWindow: 'Night off' }).text).toBe('Off · “Night off” window');
    expect(screenStateText({ screen: 'off', screenReason: 'timeout', timeoutMin: 15 }).text).toBe('Off · screen timeout (15 min)');
    expect(screenStateText({ screen: 'normal', screenReason: 'block' }).text).toMatch(/BLOCK FOUND/);
    expect(screenStateText({ screen: 'normal', screenReason: 'fault' }).text).toMatch(/FAULT/);
    expect(screenStateText({ screen: 'normal', screenReason: 'shutdown' }).text).toMatch(/shutdown/);
    expect(fmtLeft(45)).toBe('45 s'); expect(fmtLeft(900)).toBe('15 min'); expect(fmtLeft(61)).toBe('1 min 1 s');
    expect(zoneLabel('America/Argentina/Buenos_Aires')).toBe('America/Argentina/Buenos Aires');
  });
  it('the 40T nav has a Schedules tab and the page has no profile column or button-press text', () => {
    const app = fs.readFileSync(new URL('../src/App.svelte', import.meta.url), 'utf8');
    expect(app).toMatch(/\['schedules', 'Schedules'\]/);
    expect(app).toMatch(/schedules: Schedules/);
    const page = fs.readFileSync(new URL('../src/pages/Schedules40.svelte', import.meta.url), 'utf8');
    expect(page).not.toMatch(/button press/i);
    expect(page).toMatch(/data-testid="window-profile"/);
    expect(page).toMatch(/data-testid="sched-tz"/);
    expect(page).toMatch(/data-testid="screen-timeout"/);
    expect(page).toMatch(/BLOCK FOUND/); expect(page).toMatch(/SAFE TO UNPLUG/);
  });
});
