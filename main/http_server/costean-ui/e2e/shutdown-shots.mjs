// 40t.17 dashboard shots for the safe shutdown + trip banner, against the DEMO mock (MM40T=1). Never talks to a real miner.
import { chromium } from '/node_modules/playwright-core/index.mjs';
import { spawn } from 'node:child_process'; import fs from 'node:fs';
const OUT = process.env.SCREENS || 'screens-shutdown'; fs.mkdirSync(OUT, { recursive: true });
let fail = 0; const ok = (c, m) => { console.log(c ? '  ok' : '  FAIL', m); if (!c) fail++; };
const browser = await chromium.launch({ executablePath: '/usr/bin/google-chrome', args: ['--no-sandbox'] });
async function run(port, env, fn) {
  const srv = spawn('node', ['e2e/mock-server.mjs'], { stdio: 'ignore', env: { ...process.env, PORT: String(port), MM40T: '1', SINGLE: '1', ...env } });
  await new Promise(r => setTimeout(r, 900));
  const ctx = await browser.newContext({ viewport: { width: 1440, height: 960 } }); const page = await ctx.newPage();
  try { await page.goto('http://127.0.0.1:' + port + '/'); await page.waitForSelector('[data-testid=demo]'); await page.waitForTimeout(2500); await fn(page); }
  finally { await ctx.close(); srv.kill(); }
}
await run(8131, {}, async page => {
  ok(await page.locator('[data-testid=shutdown-btn]').isVisible(), 'Shut down button on the dashboard');
  await page.locator('[data-testid=shutdown-btn]').scrollIntoViewIfNeeded();
  await page.screenshot({ path: OUT + '/1-dashboard-shutdown-button.png', fullPage: true });
  await page.click('[data-testid=shutdown-btn]'); await page.waitForTimeout(300);
  ok((await page.textContent('body')).includes('You can unplug the miner once it says Safe to unplug.'), 'confirm dialog text');
  await page.screenshot({ path: OUT + '/2-confirm-dialog.png' });
  await page.click('[data-testid=confirm-ok]'); await page.waitForTimeout(5500);
  ok(await page.locator('[data-testid=shutdown-card]').isVisible(), 'progress card shown');
  ok(await page.locator('[data-testid=shutdown-btn]').isDisabled(), 'button disabled while shutting down');
  await page.screenshot({ path: OUT + '/3-progress-cooling.png', fullPage: true });
  await page.waitForTimeout(11000);
  ok((await page.textContent('[data-testid=shutdown-title]')).includes('Safe to unplug'), 'safe state reached');
  ok(await page.locator('[data-testid=start-mining]').isVisible(), 'Start mining button');
  await page.screenshot({ path: OUT + '/4-safe-to-unplug.png', fullPage: true });
});
await run(8132, { TRIP: 'cooling' }, async page => {
  const t = await page.textContent('[data-testid=trip-banner]');
  ok(t.includes('Overheat protection tripped: ASIC above 80 C') && !t.includes('Manual profile'), 'thermal trip banner');
  await page.screenshot({ path: OUT + '/5-trip-banner-thermal.png' });
});
await run(8133, { TRIP: 'fault' }, async page => {
  const t = await page.textContent('[data-testid=trip-banner]');
  ok(t.includes('Safety shutdown: temperature sensor unavailable') && !/[Oo]verheat/.test(t), 'non-thermal trip banner');
  await page.screenshot({ path: OUT + '/6-trip-banner-fault.png' });
});
await browser.close();
console.log(fail ? 'FAILED ' + fail : 'shutdown shots: all ok'); process.exit(fail ? 1 : 0);
