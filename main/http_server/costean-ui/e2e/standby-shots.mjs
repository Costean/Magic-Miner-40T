// 40t.3 standby mockups against the DEMO mock (MM40T=1). Never talks to a real miner.
import { chromium } from '/node_modules/playwright-core/index.mjs';
import { spawn } from 'node:child_process'; import fs from 'node:fs';
const OUT = process.env.SCREENS || 'screens-out'; fs.mkdirSync(OUT, { recursive: true });
let fail = 0; const ok = (c, m) => { console.log(c ? '  ok' : '  FAIL', m); if (!c) fail++; };
const browser = await chromium.launch({ executablePath: '/usr/bin/google-chrome', args: ['--no-sandbox'] });
async function run(port, vp, env, fn) {
  const srv = spawn('node', ['e2e/mock-server.mjs'], { stdio: 'ignore', env: { ...process.env, PORT: String(port), MM40T: '1', SINGLE: '1', SCHED: 'standby', ...env } });
  await new Promise(r => setTimeout(r, 900));
  const ctx = await browser.newContext({ viewport: vp }); const page = await ctx.newPage();
  const errs = []; page.on('pageerror', e => errs.push(String(e)));
  try { await page.goto('http://127.0.0.1:' + port + '/'); await page.waitForSelector('[data-testid=demo]', { timeout: 15000 }).catch(() => {}); await page.waitForTimeout(2000); await fn(page, port); ok(!errs.length, 'no page errors ' + errs.join(' | ')); }
  finally { await ctx.close(); srv.kill(); }
}
const sched = async (page, port) => { await page.goto('http://127.0.0.1:' + port + '/#/schedules'); await page.waitForSelector('[data-testid=sched-status]'); await page.waitForTimeout(1500); };
const dump = async page => { for (const id of ['miner-clock', 'miner-now', 'next-power', 'screen-now']) console.log('  ' + id + ':', (await page.textContent('[data-testid=' + id + ']')).trim()); };

// 1. desktop, daytime: Night screen dim + Night standby window
await run(8151, { width: 1280, height: 900 }, { MOCK_CLOCK: '14:00' }, async (page, port) => {
  await sched(page, port); await dump(page);
  const modes = await page.locator('[data-testid=window-mode]').evaluateAll(els => els.map(e => e.value));
  ok(modes.join(',') === 'dim,standby', 'window modes: ' + modes.join(','));
  ok(await page.locator('.cell.sb').count() > 0, 'week grid shows standby cells: ' + await page.locator('.cell.sb').count());
  ok((await page.textContent('[data-testid=miner-now]')).trim() === 'Mining', 'miner now: Mining');
  ok((await page.textContent('[data-testid=next-power]')).includes('Standby starts'), 'next power change');
  await page.screenshot({ path: OUT + '/40t3-schedules-desktop.png', fullPage: true });
});
// 2. mobile, daytime
await run(8152, { width: 390, height: 844 }, { MOCK_CLOCK: '14:00' }, async (page, port) => {
  await sched(page, port);
  const sw = await page.evaluate(() => document.documentElement.scrollWidth); ok(sw <= 390, 'no horizontal overflow on mobile: ' + sw);
  await page.screenshot({ path: OUT + '/40t3-schedules-mobile.png', fullPage: true });
});
// 3. status card while in standby (02:30)
await run(8153, { width: 1280, height: 900 }, { MOCK_CLOCK: '02:30' }, async (page, port) => {
  await sched(page, port); await dump(page);
  ok((await page.textContent('[data-testid=miner-now]')).trim() === 'Scheduled standby until 07:00', 'miner now: scheduled standby');
  ok(await page.locator('[data-testid=start-now]').isVisible(), 'Start mining now offered');
  await page.locator('[data-testid=sched-status]').screenshot({ path: OUT + '/40t3-status-card-standby.png' });
  await page.screenshot({ path: OUT + '/40t3-schedules-desktop-standby.png', fullPage: true });
  // manual start override
  await page.click('[data-testid=start-now]'); await page.waitForSelector('[data-testid=confirm]'); await page.click('[data-testid=confirm-ok]'); await page.waitForTimeout(6000);
  await sched(page, port); await dump(page);
  ok((await page.textContent('[data-testid=miner-now]')).trim() === 'Manual override until 07:00', 'manual override shown');
  await page.locator('[data-testid=sched-status]').screenshot({ path: OUT + '/40t3-status-card-override.png' });
});
// 4. dashboard while in standby
await run(8154, { width: 1280, height: 900 }, { MOCK_CLOCK: '02:30' }, async (page, port) => {
  await page.goto('http://127.0.0.1:' + port + '/#/dashboard'); await page.waitForSelector('[data-testid=shutdown-card]'); await page.waitForTimeout(1500);
  const t = (await page.locator('[data-testid=shutdown-card]').innerText()).replace(/\s+/g, ' '); console.log('  dashboard card:', t);
  ok(t.includes('Scheduled standby until 07:00'), 'dashboard standby card');
  await page.screenshot({ path: OUT + '/40t3-dashboard-standby.png', fullPage: true });
});
// 5. mobile in standby
await run(8155, { width: 390, height: 844 }, { MOCK_CLOCK: '02:30' }, async (page, port) => {
  await sched(page, port);
  await page.screenshot({ path: OUT + '/40t3-schedules-mobile-standby.png', fullPage: true });
});
await browser.close();
console.log(fail ? 'FAILED ' + fail : 'standby shots: all ok'); process.exit(fail ? 1 : 0);
