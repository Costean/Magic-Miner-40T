<script>
  import { app, save, toast, refresh } from '../lib/store.svelte.js';
  import { api } from '../lib/api.js';
  import { screenStateText, timeoutLabel, zoneLabel } from '../lib/schedule40.js';
  let hostname = $state('');
  let ssid = $state('');
  let pass = $state('');
  let loaded = false;   // fill the form once; the 2 s live refresh must not overwrite what you type
  $effect(() => {
    if (app.info && !loaded) {
      loaded = true;
      hostname = app.info.hostname || hostname;
      ssid = app.info.ssid || ssid;
    }
  });
  const i = $derived(app.info || {});
  // Miner screen colors: applied by the firmware within a few seconds, no restart
  const inverted = $derived(Number(i.invertscreen) === 1);
  let colorBusy = $state(false);
  async function setColors(inv) {
    if (colorBusy || inv === inverted) return;
    colorBusy = true;
    try {
      await api.patch({ invertscreen: inv ? 1 : 0 });
      await refresh();
      if ((Number(app.info?.invertscreen) === 1) === inv) toast(inv ? 'Screen colors: Inverted (applies in a few seconds)' : 'Screen colors: Normal (applies in a few seconds)');
      else toast('The miner did not keep the screen setting', 'err');
    } catch (e) { toast('Not saved: ' + e.message, 'err'); }
    finally { colorBusy = false; }
  }
  // 40T front LCD rotation. Preset bits: bit0 = mirror X, bit1 = mirror Y. Real glass (Dec 10): 1 is upright, 3 mirrored left-right,
  // 2 upside down and mirrored, so 0 is upside down. Saved in the miner and applied live.
  const ROT = [{ label: 'Normal', preset: 1 }, { label: 'Mirrored', preset: 3 }, { label: 'Upside down', preset: 0 }, { label: 'Upside down mirrored', preset: 2 }];
  const lcd = $derived(app.mm40t?.lcd);
  let rotBusy = $state(false);
  async function setRotation(n) {
    if (rotBusy || n === Number(lcd?.orientation)) return;
    rotBusy = true;
    try {
      await api.patchMm40t({ lcdOrientation: n });
      await refresh();
      const now = Number(app.mm40t?.lcd?.orientation);
      toast(now === n ? `Screen rotation: ${ROT.find(r => r.preset === n)?.label} (applied)` : 'The miner did not keep the screen rotation', now === n ? undefined : 'err');
    } catch (e) { toast('Not saved: ' + e.message, 'err'); }
    finally { rotBusy = false; }
  }
  async function apply() {
    const body = { hostname };
    if (ssid) body.ssid = ssid;
    if (pass) body.wifiPass = pass;
    if (await save(body, true)) { pass = ''; }
  }
</script>
<div class="row small" style="margin-bottom:10px"><span class="mute">More:</span><a href="#/history">History</a><a href="#/block">Block found</a><a href="#/alerts">Alerts</a></div>
<div class="grid g2">
  <div class="card">
    <h2>Device</h2>
    <div class="row"><span>Firmware</span><span class="sp"></span><b class="mono">{i.firmwareName || 'Costean OS'} {i.version || ''}</b></div>
    <div class="row"><span>Board</span><span class="sp"></span><b class="mono">{i.boardVersion || '—'}</b></div>
    <div class="row"><span>ASIC</span><span class="sp"></span><b class="mono">{i.ASICModel || 'BM1370'}</b></div>
    <div class="row"><span>MAC</span><span class="sp"></span><b class="mono">{i.macAddr || i.mac || '—'}</b></div>
    <label class="f"><span>Hostname</span><input bind:value={hostname} /></label>
  </div>
  <div class="card">
    <h2>Network</h2>
    <div class="row"><span>Network</span><span class="sp"></span><b>{i.netInterface === 'ethernet' ? 'Ethernet' : i.netInterface === 'wifi' ? 'Wi-Fi' : i.netInterface === 'hotspot' ? 'Setup hotspot' : (i.netInterface || '—')}</b></div>
    <div class="row"><span>IPv4</span><span class="sp"></span><b class="mono">{i.ipv4 || i.ipAddress || '—'}</b></div>
    <div class="row"><span>Wi-Fi RSSI</span><span class="sp"></span><b class="mono">{i.wifiRSSI ?? '—'} dBm</b></div>
    <a class="btn wifi-pick" href="#/wifi" data-testid="choose-wifi">Choose Wi-Fi network…</a>
    <label class="f"><span>SSID</span><input bind:value={ssid} /></label>
    <label class="f"><span>Wi-Fi password</span><input type="password" bind:value={pass} placeholder="unchanged if blank" /></label>
  </div>
</div>
<div class="card" data-testid="screen-card">
  <h2>Miner screen</h2>
  <div class="row"><span>Screen colors</span><span class="sp"></span>
    <div class="seg" role="radiogroup" aria-label="Screen colors">
      <button role="radio" aria-checked={!inverted} class:on={!inverted} disabled={colorBusy} onclick={() => setColors(false)} data-testid="screen-normal">Normal</button>
      <button role="radio" aria-checked={inverted} class:on={inverted} disabled={colorBusy} onclick={() => setColors(true)} data-testid="screen-inverted">Inverted</button>
    </div>
  </div>
  <p class="small mute">Normal = light text on a black screen (recommended). Inverted = dark text on a lit screen. Saved on the miner and applied within a few seconds, no restart.</p>
  {#if app.mm40t}
  <div class="row" data-testid="lcd-rotation-row"><span>Screen rotation</span><span class="sp"></span>
    <select class="rot" disabled={rotBusy || !lcd?.running} value={Number(lcd?.orientation ?? 1)} onchange={(e) => setRotation(Number(e.currentTarget.value))} data-testid="lcd-rotation">
      {#each ROT as r}<option value={r.preset}>{r.label}</option>{/each}
    </select>
  </div>
  <p class="small mute">{lcd?.running ? 'Front LCD. Applies immediately and is saved on the miner.' : 'Front LCD not detected.'}</p>
  <!-- 40t.2: screen state, timeout and time zone (changed on the Schedules tab) -->
  <div class="row" data-testid="sys-screen-state"><span>Screen now</span><span class="sp"></span><b>{lcd?.running ? screenStateText(lcd).text : '—'}</b></div>
  <div class="row" data-testid="sys-screen-timeout"><span>Screen timeout</span><span class="sp"></span><b>{timeoutLabel(i.displayTimeout)}</b></div>
  <div class="row" data-testid="sys-timezone"><span>Time zone</span><span class="sp"></span><b>{lcd?.timeZone ? zoneLabel(lcd.timeZone) : '—'}</b></div>
  <p class="small mute">Screen timeout, time zone and night windows are set on the <a href="#/schedules">Schedules</a> tab.</p>
  {/if}
</div>
<button class="pri" onclick={apply}>Save system</button>
<style>.seg{display:inline-flex;border:1px solid var(--line);border-radius:10px;overflow:hidden}.seg button{border:0;border-radius:0;padding:6px 14px;background:transparent}.seg button.on{background:var(--acc);color:#1a0f06;font-weight:700}
.rot{background:#0e1013;border:1px solid var(--line2);border-radius:9px;padding:6px 10px;color:var(--text);font:inherit}
.wifi-pick{display:inline-block;text-decoration:none;justify-self:start;margin:6px 0}</style>
