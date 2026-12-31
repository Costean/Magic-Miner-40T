// 1.0.0-40t.6 Diagnostics Event Timeline & Logs preview screenshots (DEMO mock, never touches a real miner).
import { chromium } from '/node_modules/playwright-core/index.mjs';
import { spawn } from 'node:child_process';
import fs from 'node:fs';

const OUT = process.env.SCREENS || 'screens-out';
fs.mkdirSync(OUT, { recursive: true });
let fail = 0;
const ok = (c, m) => { console.log(c ? '  ok' : '  FAIL', m); if (!c) fail++; };

const browser = await chromium.launch({ executablePath: '/usr/bin/google-chrome', args: ['--no-sandbox'] });

async function run(port, vp, fn) {
  const srv = spawn('node', ['e2e/mock-server.mjs'], {
    stdio: 'ignore',
    env: { ...process.env, PORT: String(port), MM40T: '1', SINGLE: '1', SCHED: 'profiles' },
  });
  await new Promise(r => setTimeout(r, 900));
  const ctx = await browser.newContext({ viewport: vp });
  const page = await ctx.newPage();
  const errs = [];
  page.on('pageerror', e => errs.push(String(e)));
  try {
    await page.goto('http://127.0.0.1:' + port + '/');
    await page.waitForSelector('[data-testid=demo]', { timeout: 15000 }).catch(() => {});
    await page.waitForTimeout(800);
    // Navigate to Diagnostics / Logs tab (open mobile drawer if needed)
    const navBtn = page.locator('nav button, aside button, a, button').filter({ hasText: /Diagnostics|Logs/i }).first();
    if (!(await navBtn.isVisible().catch(() => false))) {
      const menuBtn = page.locator('button[aria-label*="menu" i], button.menu, header button').first();
      if (await menuBtn.isVisible().catch(() => false)) await menuBtn.click();
      await page.waitForTimeout(300);
    }
    await navBtn.click({ force: true });
    await page.waitForSelector('[data-testid=event-timeline-card]', { timeout: 10000 });
    await page.waitForTimeout(800);
    await fn(page);
    ok(!errs.length, 'no page errors ' + errs.join(' | '));
  } finally {
    await ctx.close();
    srv.kill();
  }
}

await run(18461, { width: 1280, height: 1100 }, async (page) => {
  const counts = await page.locator('[data-testid=logs-counts]').textContent();
  ok(counts && counts.includes('4 share logs hidden'), 'hides asic_result shares by default: ' + counts);
  const viewerText = await page.locator('[data-testid=log-viewer]').textContent();
  ok(viewerText && !viewerText.includes('[0;32m') && !viewerText.includes('[0m'), 'ANSI codes stripped');
  ok(viewerText && viewerText.includes('pool.example:3333'), 'neutral demo pool shown');
  await page.screenshot({ path: OUT + '/diagnostics-logs-default.png', fullPage: true });

  // Filter timeline to Pool & Failover, and toggle Show share logs ON
  await page.locator('[data-testid=timeline-filters] button', { hasText: 'Pool & Failover' }).click();
  await page.locator('[data-testid=toggle-shares] input').check();
  await page.waitForTimeout(300);
  const counts2 = await page.locator('[data-testid=logs-counts]').textContent();
  ok(counts2 && !counts2.includes('hidden'), 'share logs visible when toggled: ' + counts2);
  await page.screenshot({ path: OUT + '/diagnostics-logs-shares-on.png', fullPage: true });
});


await browser.close();
console.log(fail ? `FAILED (${fail})` : 'ALL SHOTS OK');
process.exit(fail ? 1 : 0);
