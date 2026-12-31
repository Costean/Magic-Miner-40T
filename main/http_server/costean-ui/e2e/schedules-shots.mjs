// 40t.2 Schedules tab shots against the DEMO mock (MM40T=1). Never talks to a real miner.
import { chromium } from '/node_modules/playwright-core/index.mjs';
import { spawn } from 'node:child_process'; import fs from 'node:fs';
const OUT = process.env.SCREENS || 'screens-out'; fs.mkdirSync(OUT, { recursive: true });
let fail = 0; const ok = (c, m) => { console.log(c ? '  ok' : '  FAIL', m); if (!c) fail++; };
const browser = await chromium.launch({ executablePath: '/usr/bin/google-chrome', args: ['--no-sandbox'] });
async function run(port, vp, env, fn) {
  const srv = spawn('node', ['e2e/mock-server.mjs'], { stdio: 'ignore', env: { ...process.env, PORT: String(port), MM40T: '1', SINGLE: '1', ...env } });
  await new Promise(r => setTimeout(r, 900));
  const ctx = await browser.newContext({ viewport: vp }); const page = await ctx.newPage();
  const errs = []; page.on('pageerror', e => errs.push(String(e)));
  try { await page.goto('http://127.0.0.1:' + port + '/'); await page.waitForSelector('[data-testid=demo]', { timeout: 15000 }).catch(() => {}); await page.waitForTimeout(2500); await fn(page); ok(!errs.length, 'no page errors ' + errs.join(' | ')); }
  finally { await ctx.close(); srv.kill(); }
}
const nav = async page => (await page.locator('aside nav').innerText()).replace(/\s+/g, ' ');
await run(8141, { width: 1280, height: 900 }, {}, async page => {
  const n = await nav(page); ok(n.includes('Schedules'), 'nav shows Schedules: ' + n);
  await page.click('aside nav a[href="#/schedules"]'); await page.waitForSelector('[data-testid=sched-status]'); await page.waitForTimeout(1200);
  ok((await page.locator('.ttl').innerText()) === 'Schedules', 'title Schedules');
  console.log('  clock:', await page.textContent('[data-testid=miner-clock]'), '|', await page.textContent('[data-testid=miner-zone]'));
  console.log('  screen now:', await page.textContent('[data-testid=screen-now]'), '|', await page.textContent('[data-testid=timeout-left]'));
  console.log('  tz:', await page.locator('[data-testid=sched-tz]').inputValue(), 'timeout:', await page.locator('[data-testid=screen-timeout]').inputValue(), 'windows:', await page.locator('[data-testid=windows] .win').count());
  ok(await page.locator('[data-testid=sched-tz]').inputValue() === 'America/Toronto', 'zone America/Toronto');
  ok(await page.locator('[data-testid=screen-timeout]').inputValue() === '15', 'timeout 15');
  ok(!(await page.locator('[data-testid=windows]').innerText()).includes('Profile'), 'no Profile column');
  await page.screenshot({ path: OUT + '/40t2-schedules-desktop.png', fullPage: true });
  // change timeout to 30 -> dirty -> save
  await page.selectOption('[data-testid=screen-timeout]', '30'); await page.waitForTimeout(200);
  ok(await page.locator('[data-testid=save-sched]').isEnabled(), 'save enabled after timeout change');
  await page.click('[data-testid=save-sched]'); await page.waitForTimeout(2500);
  ok(await page.locator('[data-testid=screen-timeout]').inputValue() === '30', 'timeout select shows 30 after save');
  const info = await (await page.request.get('http://127.0.0.1:8141/api/system/info')).json();
  ok(info.displayTimeout === 30, 'timeout saved via PATCH /api/system: ' + info.displayTimeout);
  await page.selectOption('[data-testid=sched-tz]', 'America/New_York'); await page.waitForTimeout(200);
  await page.click('[data-testid=save-sched]'); await page.waitForSelector('[data-testid=confirm]'); await page.click('[data-testid=confirm-ok]'); await page.waitForTimeout(2500);
  const c = await (await page.request.get('http://127.0.0.1:8141/api/costean')).json();
  ok(c.config.schedule.tz === 'America/New_York', 'zone saved: ' + c.config.schedule.tz);
  await page.click('[data-testid=wake-screen]'); await page.waitForTimeout(500);
});
await run(8142, { width: 390, height: 844 }, {}, async page => {
  await page.goto('http://127.0.0.1:8142/#/schedules'); await page.waitForSelector('[data-testid=sched-status]'); await page.waitForTimeout(1500);
  await page.screenshot({ path: OUT + '/40t2-schedules-mobile.png', fullPage: true });
  await page.click('.burger'); await page.waitForTimeout(500);
  ok((await nav(page)).includes('Schedules'), 'mobile menu shows Schedules');
  await page.screenshot({ path: OUT + '/40t2-schedules-mobile-menu.png' });
});
await run(8143, { width: 1280, height: 900 }, {}, async page => {
  await page.goto('http://127.0.0.1:8143/#/system'); await page.waitForSelector('[data-testid=screen-card]'); await page.waitForTimeout(1500);
  console.log('  system:', (await page.locator('[data-testid=screen-card]').innerText()).replace(/\s+/g, ' '));
  await page.locator('[data-testid=screen-card]').scrollIntoViewIfNeeded();
  await page.screenshot({ path: OUT + '/40t2-system-screen-card.png', fullPage: true });
});
await run(8144, { width: 1280, height: 900 }, { SCENARIO: 'block' }, async page => {
  await page.goto('http://127.0.0.1:8144/#/schedules'); await page.waitForSelector('[data-testid=screen-now]'); await page.waitForTimeout(1200);
  console.log('  block scenario screen now:', await page.textContent('[data-testid=screen-now]'));
  await page.screenshot({ path: OUT + '/40t2-schedules-block-found.png', fullPage: true });
});
await browser.close();
console.log(fail ? 'FAILED ' + fail : 'schedules shots: all ok'); process.exit(fail ? 1 : 0);
