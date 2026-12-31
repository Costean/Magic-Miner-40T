// 40t.5 scheduled performance profiles + saved Custom profile preview screenshots (DEMO mock, never touches a real miner).
import { chromium } from '/node_modules/playwright-core/index.mjs';
import { spawn } from 'node:child_process';
import fs from 'node:fs';

const OUT = process.env.SCREENS || 'screens-out';
fs.mkdirSync(OUT, { recursive: true });
let fail = 0;
const ok = (c, m) => { console.log(c ? '  ok' : '  FAIL', m); if (!c) fail++; };

const browser = await chromium.launch({ executablePath: '/usr/bin/google-chrome', args: ['--no-sandbox'] });

async function run(port, vp, env, fn) {
  const srv = spawn('node', ['e2e/mock-server.mjs'], {
    stdio: 'ignore',
    env: { ...process.env, PORT: String(port), MM40T: '1', SINGLE: '1', SCHED: 'profiles', ...env },
  });
  await new Promise(r => setTimeout(r, 900));
  const ctx = await browser.newContext({ viewport: vp });
  const page = await ctx.newPage();
  const errs = [];
  page.on('pageerror', e => errs.push(String(e)));
  try {
    await page.goto('http://127.0.0.1:' + port + '/');
    await page.waitForSelector('[data-testid=demo]', { timeout: 15000 }).catch(() => {});
    await page.waitForTimeout(1500);
    await fn(page, port);
    ok(!errs.length, 'no page errors ' + errs.join(' | '));
  } finally {
    await ctx.close();
    srv.kill();
  }
}

// 1. Schedules tab during Night Power Saving window (22:30): shows Scheduled: Power Saving until 07:00, baseline Balanced, week grid & window cards
await run(8161, { width: 1280, height: 960 }, { MOCK_CLOCK: '22:30' }, async (page, port) => {
  await page.goto('http://127.0.0.1:' + port + '/#/schedules');
  await page.waitForSelector('[data-testid=sched-status]');
  await page.waitForTimeout(1500);
  const minerNow = (await page.textContent('[data-testid=miner-now]')).trim();
  console.log('  schedules 22:30 miner-now:', minerNow);
  ok(minerNow === 'Scheduled: Power Saving until 07:00', 'miner-now shows Scheduled: Power Saving until 07:00');
  const profs = await page.locator('[data-testid=window-profile]').evaluateAll(els => els.map(e => e.value));
  ok(profs.join(',') === 'power_saving,custom', 'window profiles: ' + profs.join(','));
  await page.screenshot({ path: OUT + '/preview-schedules-40t5.png', fullPage: true });
});

// 2. Power & Tuning page during Night Power Saving window (22:30): shows active schedule banner, Saved Custom Profile card (550 MHz / 11200 mV), and dropdown
await run(8162, { width: 1280, height: 960 }, { MOCK_CLOCK: '22:30' }, async (page, port) => {
  await page.goto('http://127.0.0.1:' + port + '/#/power');
  await page.waitForSelector('[data-testid=custom-profile-card]');
  await page.waitForTimeout(1500);
  const banner = (await page.textContent('[data-testid=sched-profile-banner]')).trim();
  console.log('  power 22:30 banner:', banner.replace(/\s+/g, ' '));
  ok(banner.includes('Schedule active: Power Saving'), 'Power & Tuning shows active schedule banner');
  const ctag = (await page.textContent('[data-testid=custom-saved-tag]')).trim();
  ok(ctag === '550 MHz / 11200 mV', 'Saved Custom Profile tag: ' + ctag);
  await page.screenshot({ path: OUT + '/preview-power-custom-40t5.png', fullPage: true });
});

await browser.close();
console.log(fail ? 'FAILED ' + fail : '40t.5 preview shots: all ok');
process.exit(fail ? 1 : 0);
