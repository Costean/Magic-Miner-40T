import { describe, it, expect } from 'vitest';
import { FAILOVER_REBOOT_OPTIONS, failoverLabel, failoverOptions, failoverDuration, failoverStatusText } from '../src/lib/mm40t.js';

describe('40t.4 failover auto-reboot UI helpers', () => {
  it('exposes the standard preset options', () => {
    expect(FAILOVER_REBOOT_OPTIONS.map(o => o.value)).toEqual([0, 15, 30, 60, 120]);
    expect(failoverLabel(0)).toBe('Off');
    expect(failoverLabel(30)).toBe('30 min');
    expect(failoverLabel(60)).toBe('60 min');
    expect(failoverLabel(120)).toBe('2 hr');
  });

  it('includes a custom saved value in sorted order', () => {
    const opts = failoverOptions(45);
    expect(opts.map(o => o.value)).toEqual([0, 15, 30, 45, 60, 120]);
    expect(opts.find(o => o.value === 45).label).toBe('45 min');
    expect(failoverOptions(30)).toBe(FAILOVER_REBOOT_OPTIONS);
  });

  it('formats durations cleanly', () => {
    expect(failoverDuration(42)).toBe('42 s');
    expect(failoverDuration(300)).toBe('5 min');
    expect(failoverDuration(185)).toBe('3m 5s');
    expect(failoverDuration(3600)).toBe('1 hr');
    expect(failoverDuration(3900)).toBe('1h 5m');
  });

  it('describes live failover states clearly', () => {
    expect(failoverStatusText(null)).toBe('');
    expect(failoverStatusText({ rebootMin: 0, state: 'idle' })).toBe('');
    expect(failoverStatusText({ rebootMin: 30, state: 'idle' })).toBe('');
    expect(failoverStatusText({ rebootMin: 30, state: 'tracking', onFallbackSeconds: 600, nextProbeSeconds: 1200 }))
      .toContain('On fallback for 10 min');
    expect(failoverStatusText({ rebootMin: 30, state: 'probing', onFallbackSeconds: 1800 }))
      .toContain('checking if the main pool is reachable');
    expect(failoverStatusText({ rebootMin: 30, state: 'waiting_retry', onFallbackSeconds: 1800, nextProbeSeconds: 240 }))
      .toContain('no reboot');
    expect(failoverStatusText({ rebootMin: 30, state: 'shutting_down', onFallbackSeconds: 2100 }))
      .toContain('ramping the hashboard down safely');
  });
});
