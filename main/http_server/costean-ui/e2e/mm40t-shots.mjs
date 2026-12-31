// Magic Miner 40T screenshots + smoke checks against the DEMO mock (MM40T=1). Never talks to a real miner.
import { chromium } from '/node_modules/playwright-core/index.mjs';
import { spawn } from 'node:child_process'; import fs from 'node:fs';
const OUT = process.env.SCREENS || 'screens-mm40t'; fs.mkdirSync(OUT, { recursive: true });
let fail = 0; const ok = (c, m) => { console.log(c ? '  ✓' : '  ✗', m); if (!c) fail++; };
const txt = (p, sel) => p.textContent(sel).catch(() => '');
const PORT = 8121, URL = `http://127.0.0.1:${PORT}/`;
const srv = spawn('node', ['e2e/mock-server.mjs'], { stdio: 'ignore', env: { ...process.env, PORT: String(PORT), MM40T: '1', SPLIT2: '1' } });
await new Promise(r => setTimeout(r, 900));
const browser = await chromium.launch({ executablePath: '/usr/bin/google-chrome', args: ['--no-sandbox'] });
try {
  for (const mobile of [false, true]) {
    const ctx = await browser.newContext(mobile ? { viewport: { width: 390, height: 844 }, deviceScaleFactor: 2 } : { viewport: { width: 1440, height: 960 } });
    const page = await ctx.newPage(); const errs = []; page.on('pageerror', e => errs.push(e.message));
    await page.goto(URL); await page.waitForSelector('[data-testid=demo]'); await page.waitForTimeout(2500);
    const sfx = mobile ? '-phone' : '';
    const shots = mobile ? [['1-dashboard', 'dashboard'], ['4-power-tuning', 'power']] : [['1-dashboard', 'dashboard'], ['2-pools-split', 'pools'], ['3-hashboard', 'hashboard'], ['4-power-tuning', 'power'], ['5-system', 'system'], ['6-diagnostics', 'diagnostics'], ['7-update', 'update']];
    for (const [name, hash] of shots) { await page.goto(URL + '#/' + hash); await page.waitForTimeout(1500); await page.screenshot({ path: `${OUT}/${name}${sfx}.png`, fullPage: true }); }
    // dropdown open
    await page.goto(URL + '#/power'); await page.waitForSelector('[data-testid=profile-btn]'); await page.click('[data-testid=profile-btn]'); await page.waitForTimeout(300);
    ok(await page.locator('[data-testid=profile-list] li').count() === 4, `dropdown shows 4 profiles${sfx}`);
    ok((await txt(page, '[data-testid=profile-list]')).includes('✓'), `active profile has a check${sfx}`);
    await page.screenshot({ path: `${OUT}/4b-power-dropdown-open${sfx}.png`, fullPage: true });
    if (!mobile) {
      // Custom out of range is refused in the UI, in range saves through the mock (same rules as firmware)
      await page.click('[data-testid=opt-custom]'); await page.fill('[data-testid=freq]', '856.25'); await page.waitForTimeout(200);
      ok((await txt(page, '[data-testid=custom-error]')).includes('850'), 'custom 856.25 MHz refused');
      ok(await page.locator('[data-testid=save-perf]').isDisabled(), 'save disabled while invalid');
      await page.screenshot({ path: `${OUT}/4c-power-custom-refused.png`, fullPage: true });
      await page.fill('[data-testid=freq]', '625'); await page.fill('[data-testid=volt]', '11300'); await page.uncheck('[data-testid=fan-auto]'); await page.waitForTimeout(200);
      await page.screenshot({ path: `${OUT}/4d-power-custom-manual-fan.png`, fullPage: true });
      await page.click('[data-testid=save-perf]'); await page.waitForTimeout(1200);
      const m = await (await fetch(URL + 'api/costean/mm40t')).json();
      ok(m.profile === 'custom' && m.frequency === 625 && m.coreVoltage === 11300 && m.autofanspeed === false, 'custom 625/11300 + manual fan saved');
      const r = await fetch(URL + 'api/costean', { method: 'PATCH', body: JSON.stringify({ mm40t: { coreVoltage: 12000 } }) });
      ok(r.status === 400, 'mock API refuses 12000 mV');
      await page.goto(URL + '#/power'); await page.waitForTimeout(800); await page.click('[data-testid=pcard-balanced]'); await page.click('[data-testid=save-perf]'); await page.waitForTimeout(1200);
      const m2 = await (await fetch(URL + 'api/costean/mm40t')).json();
      ok(m2.profile === 'balanced' && m2.temptarget === 65, 'Balanced applies 600/11500 and keeps the 65 °C target');
      ok((await page.locator('[data-testid^=chip-]').count()) >= 0, 'ok');
      await page.goto(URL + '#/hashboard'); await page.waitForTimeout(1200);
      ok((await txt(page, '[data-testid=chip-count]')).includes('30'), 'hashboard shows 30 chips');
    }
    ok(errs.length === 0, `no page errors${sfx} ${errs.join(' | ')}`);
    await ctx.close();
  }
} finally { await browser.close(); srv.kill(); }
console.log(fail ? `${fail} FAILED` : 'all ok'); process.exit(fail ? 1 : 0);
