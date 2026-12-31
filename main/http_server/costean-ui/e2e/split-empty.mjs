// Split page with 2 configured pools: 2 greyed "not set up" rows (Pool 3, Pool 4), no sliders for them. Mock only.
import { chromium } from '/node_modules/playwright-core/index.mjs';
import { spawn } from 'node:child_process';
const port = 8124, out = process.argv[2] || 'split-empty.png';
const srv = spawn('node', ['e2e/mock-server.mjs'], { stdio: 'ignore', env: { ...process.env, PORT: String(port), SCENARIO: 'normal', SPLIT2: '1' } });
await new Promise(r => setTimeout(r, 900));
const browser = await chromium.launch({ executablePath: '/usr/bin/google-chrome', args: ['--no-sandbox'] });
try {
  const page = await (await browser.newContext({ viewport: { width: 1280, height: 900 } })).newPage();
  const errs = []; page.on('pageerror', e => errs.push(e.message));
  await page.goto(`http://127.0.0.1:${port}/#/split`); await page.waitForSelector('[data-testid=split-card]', { timeout: 15000 }); await page.waitForTimeout(1500);
  const empties = await page.locator('[data-testid^=split-empty-]:not([data-testid*=link])').allTextContents();
  const sliders = await page.locator('[data-testid^=split-slider-]').count();
  const href = await page.getAttribute('[data-testid=split-empty-link-2]', 'href');
  console.log('empty rows:', empties.map(t => t.replace(/\s+/g, ' ').trim()), '| sliders:', sliders, '| link:', href, '| errors:', errs.length);
  if (empties.length !== 2 || sliders !== 2 || href !== '#/pools' || errs.length) process.exitCode = 1;
  await page.locator('[data-testid=split-card]').screenshot({ path: out });
} finally { await browser.close(); srv.kill(); }
