import { describe, it, expect } from 'vitest';
import { customProfileBody, scheduledProfileBanner, profileLabel } from '../src/lib/mm40t.js';
import { blankProfileWindow, profileChoices40, validateScreenSchedule, withPower, weekGrid40, minerNowText, setWindowMode } from '../src/lib/schedule40.js';
import fs from 'node:fs';

const loc = (h, m) => 1797000000 - (1797000000 % 86400) + h * 3600 + m * 60;

describe('40t.5 scheduled performance profiles + saved Custom profile', () => {
  it('validates and builds customProfile PATCH body within 40T limits', () => {
    expect(customProfileBody({ frequency: 550, coreVoltage: 11200 }, { saved: false })).toEqual({
      body: { customProfile: { frequency: 550, coreVoltage: 11200 } },
    });
    expect(customProfileBody({ frequency: 550, coreVoltage: 11200 }, { saved: true, frequency: 550, coreVoltage: 11200 })).toEqual({
      body: {},
    });
    expect(customProfileBody({ frequency: 900, coreVoltage: 11200 }, null).error).toMatch(/850 MHz/);
    expect(customProfileBody({ frequency: 550, coreVoltage: 11800 }, null).error).toMatch(/11700 mV/);
    expect(customProfileBody({ frequency: 553, coreVoltage: 11200 }, null).error).toMatch(/6.25 MHz/);
  });

  it('profile choices show saved Custom values or disable Custom until saved', () => {
    const unsaved = profileChoices40({ saved: false });
    expect(unsaved.find(c => c.key === 'custom').disabled).toBe(true);
    expect(unsaved.find(c => c.key === 'custom').label).toMatch(/save on Power & Tuning first/);

    const saved = profileChoices40({ saved: true, frequency: 550, coreVoltage: 11200 });
    expect(saved.find(c => c.key === 'custom').disabled).toBe(false);
    expect(saved.find(c => c.key === 'custom').label).toBe('Custom (550 MHz / 11200 mV)');
  });

  it('validates profile-only windows, rejects unsaved Custom, and clears profile on Standby', () => {
    const ps = blankProfileWindow('power_saving');
    expect(validateScreenSchedule([ps], false)).toBeNull();
    const cu = blankProfileWindow('custom');
    expect(validateScreenSchedule([cu], false)).toMatch(/save a Custom profile/);
    expect(validateScreenSchedule([cu], true)).toBeNull();

    const sb = setWindowMode(ps, 'standby');
    expect(sb.power).toBe('standby');
    expect(sb.profile).toBe('none');

    const norm = withPower({ enabled: true, windows: [ps, sb] });
    expect(norm.windows[0].profile).toBe('power_saving');
    expect(norm.windows[1].profile).toBe('none');
  });

  it('week grid marks profiles with lowest-power precedence and standby winning over profiles', () => {
    const nightPs = { on: true, days: 127, start: 22 * 60, end: 7 * 60, profile: 'power_saving', lcd: 'dim', power: 'run' };
    const dayPerf = { on: true, days: 127, start: 6 * 60, end: 18 * 60, profile: 'performance', lcd: 'normal', power: 'run' };
    const stby = { on: true, days: 127, start: 1 * 60, end: 4 * 60, profile: 'none', lcd: 'off', power: 'standby' };
    const g = weekGrid40([nightPs, dayPerf, stby]);
    expect(g[2][23]).toEqual({ lcd: 'dim', standby: false, profile: 'power_saving' });
    expect(g[2][2]).toEqual({ lcd: 'off', standby: true, profile: null });          // standby wins over Power Saving
    expect(g[2][6]).toEqual({ lcd: 'dim', standby: false, profile: 'power_saving' }); // lowest-power wins over Performance
    expect(g[2][10]).toEqual({ lcd: null, standby: false, profile: 'performance' });
  });

  it('describes scheduled profile status in Miner now and Power & Tuning banner', () => {
    const mm = {
      profile: 'balanced', frequency: 600, coreVoltage: 11500,
      shutdown: { phase: 'none' }, safety: { state: 'running', hashboard: 'running' },
      standby: { mode: 'run', clockValid: true },
      scheduledProfile: {
        mode: 'scheduled', active: true, profile: 'power_saving',
        effectiveProfile: 'power_saving', effectiveFrequency: 500, effectiveVoltage: 11000,
        window: 'Night Power Saving', nextChangeLocal: loc(7, 0), nextChangeHHMM: '07:00',
      },
    };
    expect(minerNowText(mm)).toMatchObject({ key: 'scheduled_profile', text: 'Scheduled: Power Saving until 07:00' });
    const b = scheduledProfileBanner(mm);
    expect(b.title).toMatch(/Power Saving/);
    expect(b.text).toMatch(/Balanced \(600 MHz \/ 11500 mV\)/);
    expect(b.text).toMatch(/until 07:00/);

    const ov = { ...mm, scheduledProfile: { ...mm.scheduledProfile, mode: 'override', active: false } };
    expect(minerNowText(ov).text).toBe('Manual override (Balanced) until 07:00');
    expect(scheduledProfileBanner(ov).title).toMatch(/Manual override active until 07:00/);
    expect(profileLabel('performance')).toBe('Performance');
  });

  it('Schedules40.svelte no longer says schedules never change the mining profile', () => {
    const page = fs.readFileSync(new URL('../src/pages/Schedules40.svelte', import.meta.url), 'utf8');
    expect(page).not.toMatch(/never change the mining profile/i);
    expect(page).toContain('data-testid="window-profile"');
    expect(page).toContain('data-testid="profile-note"');
    const power = fs.readFileSync(new URL('../src/pages/Power.svelte', import.meta.url), 'utf8');
    expect(power).toContain('data-testid="custom-profile-card"');
    expect(power).toContain('data-testid="save-custom-profile"');
  });
});
