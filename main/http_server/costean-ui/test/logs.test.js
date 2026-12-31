import { describe, it, expect } from 'vitest';
import {
  stripAnsi,
  fmtUptimeMs,
  fmtWallTime,
  parseLogText,
  formatEventRow,
  filterParsedLogs,
  buildLogExport,
} from '../src/lib/logs.js';

describe('40t.6 logs & timeline helpers', () => {
  it('strips ANSI escape codes and bare SGR tokens', () => {
    const raw = '\u001b[0;32mI (51506199) asic_result: ID: 66fe-624, diff 303.6 of 24145.\u001b[0m';
    expect(stripAnsi(raw)).toBe('I (51506199) asic_result: ID: 66fe-624, diff 303.6 of 24145.');
    const bare = '[0;33mW (51507000) RPC_WRAP: Hosted RPC_Resp [0x126][0m';
    expect(stripAnsi(bare)).toBe('W (51507000) RPC_WRAP: Hosted RPC_Resp [0x126]');
  });

  it('converts uptime ms to wall-clock time in configured timezone and back-fills pre-sync lines', () => {
    // Dec 27, 2026 00:00:00 America/Toronto (UTC-5) = 2026-12-27T05:00:00Z = 1798347600
    const bootEpochS = 1798347600;
    const raw = [
      '\u001b[0;32mI (1200) bitaxe: Booting Costean OS\u001b[0m',
      '\u001b[0;32mI (3600000) stratum_v1_task: Connected to pool.example:3333\u001b[0m',
    ].join('\n');
    const rows = parseLogText(raw, {
      clockValid: true,
      bootEpochS,
      timeZone: 'America/Toronto',
      tzOffsetMin: -300,
    });
    expect(rows).toHaveLength(2);
    expect(rows[0].timeSynced).toBe(true);
    expect(rows[0].timeText).toContain('00:00:01');
    expect(rows[1].timeText).toContain('01:00:00');
  });

  it('labels lines as uptime when clock is not synced', () => {
    const raw = 'I (51506199) asic_result: share accepted';
    const rows = parseLogText(raw, { clockValid: false, bootEpochS: 0, timeZone: 'America/Toronto' });
    expect(rows[0].timeSynced).toBe(false);
    expect(rows[0].timeText).toBe('up +14:18:26');
    expect(rows[0].isShare).toBe(true);
  });

  it('never misattributes previous-boot lines after SYSTEM RESTART', () => {
    const prevBootS = 1798300000;
    const curBootS  = 1798347600;
    const raw = [
      'I (10000) stratum_v1_task: Old boot line',
      '--- SYSTEM RESTART ---',
      'I (2000) bitaxe: New boot line',
    ].join('\n');

    // Without previous boot segment epoch -> previous boot shows uptime, NOT current boot wall clock
    const rowsNoPrev = parseLogText(raw, {
      clockValid: true,
      bootEpochS: curBootS,
      timeZone: 'America/Toronto',
      segments: [{ bootId: 2, startPos: 100, bootEpochS: curBootS }],
    });
    expect(rowsNoPrev[0].prevBoot).toBe(true);
    expect(rowsNoPrev[0].timeSynced).toBe(false);
    expect(rowsNoPrev[0].timeText).toBe('up +00:00:10');
    expect(rowsNoPrev[1].kind).toBe('restart');
    expect(rowsNoPrev[2].prevBoot).toBe(false);
    expect(rowsNoPrev[2].timeSynced).toBe(true);

    // With previous boot segment epoch -> uses previous boot epoch, distinct from current boot
    const rowsWithPrev = parseLogText(raw, {
      clockValid: true,
      bootEpochS: curBootS,
      timeZone: 'America/Toronto',
      segments: [
        { bootId: 1, startPos: 0, bootEpochS: prevBootS },
        { bootId: 2, startPos: 100, bootEpochS: curBootS },
      ],
    });
    expect(rowsWithPrev[0].prevBoot).toBe(true);
    expect(rowsWithPrev[0].timeSynced).toBe(true);
    expect(rowsWithPrev[0].epochMs).toBe(prevBootS * 1000 + 10000);
    expect(rowsWithPrev[2].epochMs).toBe(curBootS * 1000 + 2000);
  });

  it('hides asic_result share noise by default and supports level/category/search filters', () => {
    const raw = [
      'I (1000) asic_result: ID: 66fe-624, diff 303.6 of 24145.',
      'I (2000) asic_result: ID: 66fe-625, diff 512.1 of 24145.',
      'W (3000) RPC_WRAP: Hosted RPC_Resp [0x126], uid [22607], resp code [12303]',
      'E (4000) stratum_v1_task: Failed to receive JSON-RPC line, reconnecting...',
    ].join('\n');
    const rows = parseLogText(raw, { clockValid: false });

    const def = filterParsedLogs(rows, { showShares: false });
    expect(def.hiddenShares).toBe(2);
    expect(def.visible).toHaveLength(2);

    const withShares = filterParsedLogs(rows, { showShares: true });
    expect(withShares.hiddenShares).toBe(0);
    expect(withShares.visible).toHaveLength(4);

    const onlyErr = filterParsedLogs(rows, { level: 'error', showShares: true });
    expect(onlyErr.visible).toHaveLength(1);
    expect(onlyErr.visible[0].tag).toBe('stratum_v1_task');

    const searchRpc = filterParsedLogs(rows, { search: '12303', showShares: false });
    expect(searchRpc.visible).toHaveLength(1);
    expect(searchRpc.visible[0].tag).toBe('RPC_WRAP');
  });

  it('formats timeline events and exports clean ANSI-free text', () => {
    const meta = {
      clockValid: true,
      nowUtc: 1798351200,
      uptimeMs: 3600000,
      bootId: 5,
      bootEpochS: 1798347600,
      timeZone: 'America/Toronto',
      tzOffsetMin: -300,
    };
    const ev = formatEventRow({
      seq: 1,
      bootId: 5,
      uptimeMs: 5000,
      epochS: 0, // recorded before SNTP synced -> back-filled!
      severity: 'info',
      category: 'system',
      code: 'boot',
      message: 'Boot #5 (software restart)',
    }, meta);
    expect(ev.timeSynced).toBe(true);
    expect(ev.timeText).toContain('00:00:05');

    const rows = parseLogText('\u001b[0;32mI (5000) bitaxe: Ready\u001b[0m', meta);
    const txt = buildLogExport([ev], rows, meta);
    expect(txt).toContain('=== EVENT TIMELINE ===');
    expect(txt).toContain('Boot #5 (software restart)');
    expect(txt).toContain('=== SYSTEM LOGS ===');
    expect(txt).not.toContain('\u001b');
  });
});
