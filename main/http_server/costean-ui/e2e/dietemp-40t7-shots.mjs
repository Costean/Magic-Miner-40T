// 1.0.0-40t.7 Hashboard Per-Chip Die Temperature preview screenshots (example data only, IP 192.168.1.50).
import { chromium } from '/node_modules/playwright-core/index.mjs';
import { spawn } from 'node:child_process';
import fs from 'node:fs';

const OUT = process.env.SCREENS || '/workspace/40t-preview';
fs.mkdirSync(OUT, { recursive: true });

const browser = await chromium.launch({ executablePath: '/usr/bin/google-chrome', args: ['--no-sandbox'] });
const port = 8147;
const srv = spawn('node', ['e2e/mock-server.mjs'], {
  stdio: 'ignore',
  env: { ...process.env, PORT: String(port), MM40T: '1', SINGLE: '1', DEMO_IP: '192.168.1.50', FW_VERSION: '1.0.0-40t.7' },
});
await new Promise(r => setTimeout(r, 900));

try {
  const ctx = await browser.newContext({ viewport: { width: 1360, height: 1180 } });
  const page = await ctx.newPage();
  const errs = [];
  page.on('pageerror', e => errs.push(String(e)));

  await page.goto('http://127.0.0.1:' + port + '/#/hashboard');
  await page.waitForSelector('[data-testid=die-temp-card]', { timeout: 15000 });
  await page.waitForTimeout(700);
  await page.screenshot({ path: OUT + '/40t.7-hashboard-grid.png', fullPage: true });

  await page.getByRole('button', { name: 'Raw Table' }).click();
  await page.waitForTimeout(400);
  await page.screenshot({ path: OUT + '/40t.7-hashboard-table.png', fullPage: true });

  if (errs.length) {
    console.error('PAGE ERRORS:', errs);
    process.exitCode = 1;
  } else {
    console.log('Captured 40t.7 preview screenshots cleanly');
  }
} finally {
  srv.kill();
  await browser.close();
}
