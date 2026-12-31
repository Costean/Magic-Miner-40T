# Magic Miner 40T

**Costean OS for the Magic Miner 40T**

> [!WARNING]
> **For the Magic Miner 40T only (board HQ01, ESP32-P4 + ESP32-C5 Wi-Fi, 30x BM1370, 16 MB flash).** Do not flash it on any other miner.
>
> **Flash at your own risk.** Make your own full 16 MB backup over USB before installing (see [Install](#install-usb-esptool)). Costean OS is installed over USB and writes only the second app slot and otadata, so the stock firmware stays on the miner as a fallback.
>
> **Do not use web UI OTA on the 40T.** See [Updates and web UI OTA](#updates-and-web-ui-ota).

Costean OS is a custom, open-source firmware for the Magic Miner 40T. (A *costean*, pronounced COS-teen, is an old mining word for a trench dug to find the lode.) It is based on the open-source [bitaxeorg/ESP-Miner](https://github.com/bitaxeorg/ESP-Miner) firmware (GPL-3.0), ported to the 40T's ESP32-P4 board, with a Costean OS web UI and 40T-specific power, safety, schedule and LCD code. It is the Magic Miner 40T sibling of [Costean OS for the Bitaxe Gamma 602](https://github.com/Costean/costean-os), [Costean OS for the NerdOctAxe Gamma](https://github.com/Costean/costean-os-nerdoctaxe) and [Costean OS for the NexusL1](https://github.com/Costean/costean-os-nexusl1).

Version: **1.0.0-40t.6**, built with **ESP-IDF v6.0.3** for `esp32p4`.

**Not affiliated with, or endorsed by, Magic Miner or the Bitaxe project.**

![Dashboard](docs/screenshots/web-dashboard-40t5.png)

## Features (1.0.0-40t.6)

- **Safe rails-off shutdown.** The dashboard **Shut down** button ramps the clock down, switches the PSU output off, confirms the output is off, and cools the board. The LCD then shows **SAFE TO UNPLUG**. A manual shutdown stays shut down until you press Start.
- **Schedules tab** in the web UI:
  - **Screen windows** by day and time: Normal, Dim or Screen off (up to 8 windows, the darkest wins).
  - **Screen timeout**: the LCD turns off after a set idle time and wakes again on request or on an event.
  - **Time zone** setting used by every window, with daylight-saving rules.
  - **Standby windows**: the hashboard is shut down safely at the start of the window (fans stay at 25 %) and starts again at the end, like Start mining.
  - **Scheduled performance profiles**: a window can run **Power Saving** (500 MHz / 11,000 mV), **Balanced** (600 MHz / 11,500 mV), **Performance** (675 MHz / 11,500 mV) or your **saved Custom profile**. The saved Custom profile is stored separately, so switching presets or rebooting does not erase it. Scheduled profiles never overwrite your baseline profile; when the window ends the miner ramps smoothly back to it. Standby always wins over profile windows.
- **Failover pool auto-reboot.** If the miner stays on the fallback pool for a set time (default 30 minutes, can be turned off), it checks that the primary pool is reachable, shuts the hashboard down safely and restarts so it reconnects to the primary pool. It never restarts while the primary pool is unreachable, so it cannot cause a reboot loop.
- **More forgiving pool reconnects (new in 1.0.0-40t.6).** If a pool that was working drops, the miner retries it up to 8 times with increasing waits (about a minute plus connect timeouts) before switching to the fallback pool or pausing, so a short pool restart or pool handoff does not drop it to the fallback. A pool that never connected gets 5 attempts. The check that looks for the primary pool coming back now reads the pool's reply across split packets and several lines, and treats a rejected login as a failed check.
- **Diagnostics & Logs with an Event Timeline (new in 1.0.0-40t.6).** The Diagnostics & Logs page shows a timeline of up to 128 events (boots, pool connects, drops, failover and recovery, standby, scheduled profile changes, safety trips) and the firmware log with real date and time in the miner's time zone. Colour codes are removed, the frequent share lines are hidden by default, and the page adds filters, search, auto-refresh and a `.txt` download.
- **Block Found LCD screen.** When the miner finds a block, the front LCD shows the Block Found celebration screen until it is dismissed from the web UI.
- **Wi-Fi and Ethernet.** Ethernet is the main connection when the cable has an IP address; Wi-Fi (through the ESP32-C5 co-processor, stock co-processor firmware unchanged) is also supported, including the setup hotspot.
- **Costean OS web UI** (Svelte), built into the firmware: Dashboard (with Shut down / Start), Pools & Split, Hashboard (30-chip map), Power & Tuning (profiles and saved Custom profile), Schedules, System, Diagnostics & Logs, Update & Recovery.
- **Safety limits kept in firmware**: hard limits on voltage (10,500 to 11,700 mV) and frequency (400 to 850 MHz), start-up gates (sensors, PSU link, all 30 chips), and trips for over-temperature, fan failure, PSU read errors and unreadable sensors. Every clamp and trip is listed in [`docs/mm40t/SAFETY.md`](docs/mm40t/SAFETY.md).
- **Open source**, licensed GPL-3.0.
- **No dev fee.** The default pool is `public-pool.io` (fallback `solo.ckpool.org`) with the placeholder wallet, so set **your own pool and wallet**. On first boot Costean OS carries over the Wi-Fi, hostname and pool settings already saved by the stock firmware, without changing them.

More screenshots (demo data) are in [`docs/screenshots/`](docs/screenshots/) and [`main/http_server/costean-ui/screens-mm40t/`](main/http_server/costean-ui/screens-mm40t/).

![Schedules tab](docs/screenshots/web-schedules-40t5.png)

![Power & Tuning with saved Custom profile](docs/screenshots/web-power-custom-40t5.png)

## Downloads

Get the files from the [Releases](../../releases) page.

| File | What it is |
|------|------------|
| `esp-miner-MagicMiner40T-1.0.0-40t.6.bin` | Costean OS app image. Written to **ota_1 at 0xB20000** over USB. The Costean web UI is built in; there is no separate www.bin. |
| `otadata_boot_ota1.bin` | 8 KB otadata image that makes the stock bootloader start ota_1 (Costean OS). Written to **0xF20000**. |
| `SHA256SUMS.txt` | SHA-256 of the two files above. Check with `sha256sum -c SHA256SUMS.txt`. |

There is **no factory image** for the 40T, on purpose: a factory image written at 0x0 would overwrite the stock bootloader and partition table.

## Install (USB, esptool)

Full instructions: [`docs/mm40t/FLASHING.md`](docs/mm40t/FLASHING.md). Read that page first.

**Initial installation from stock requires USB (`esptool.py`).** The stock Magic Miner firmware has no web update page.

1. Make your own full backup and check it:
   ```sh
   esptool.py --chip esp32p4 -p PORT -b 115200 read_flash 0x0 0x1000000 my-magicminer40t-backup.bin
   esptool.py --chip esp32p4 -p PORT -b 115200 verify_flash 0x0 my-magicminer40t-backup.bin
   ```
   Replace `PORT` with your serial port (`/dev/cu.usbmodem…` on macOS, `/dev/ttyACM0` on Linux, `COMx` on Windows).
2. Check the downloads: `sha256sum -c SHA256SUMS.txt` (macOS: `shasum -a 256 -c SHA256SUMS.txt`).
3. Write the app into ota_1, verify it, and only then switch otadata:

```sh
# 1. Write the Costean OS app into ota_1
esptool.py --chip esp32p4 -p PORT -b 115200 --before default_reset --after no_reset \
    write_flash --flash_mode keep --flash_freq keep --flash_size keep \
    0xB20000 esp-miner-MagicMiner40T-1.0.0-40t.6.bin

# 2. Verify it
esptool.py --chip esp32p4 -p PORT -b 115200 --before default_reset --after no_reset \
    verify_flash --flash_mode keep --flash_freq keep --flash_size keep \
    0xB20000 esp-miner-MagicMiner40T-1.0.0-40t.6.bin

# 3. Only after step 2 says "verify OK": point otadata at ota_1
esptool.py --chip esp32p4 -p PORT -b 115200 --before default_reset --after hard_reset \
    write_flash --flash_mode keep --flash_freq keep --flash_size keep \
    0xF20000 otadata_boot_ota1.bin
```

Then unplug and reconnect the miner. If anything stops halfway, otadata still points at stock ota_0 and the miner boots stock as before.

### Flash layout (stock partition table at 0xB000, never rewritten)

| offset | partition | Costean OS install |
|---|---|---|
| 0x2000 | stock bootloader (ESP-IDF v5.5.3) | untouched |
| 0xB000 | partition table | untouched |
| 0xC000 | nvs (Wi-Fi and settings) | untouched |
| 0x20000 | factory (stock) | untouched |
| 0x420000 | webui (stock web pages) | untouched |
| 0x620000 | images | untouched |
| 0x720000 | ota_0: stock v1.0.1 | untouched, your fallback |
| **0xB20000** | **ota_1** | **Costean OS app** |
| **0xF20000** | **otadata** | **rewritten to select ota_1** |

### Never do this

- Never run `erase_flash`, `erase_region` or "Erase Flash / Erase All" in any tool.
- Never burn eFuses. Never run `burn_efuse`, `burn_key` or any `espefuse` write command.
- Never write the **bootloader (0x2000)**, the **partition table (0xB000)**, **`factory`**, **`ota_0`**, **`nvs`** or **`webui`**.
- Never write address **0x0**.
- Never flash the **ESP32-C5** Wi-Fi co-processor.
- Always use `-b 115200` and `--flash_mode keep --flash_freq keep --flash_size keep`.
- Opening the USB serial port can reset the ESP32-P4, so do not open it just to watch logs. Use Diagnostics & Logs in the web UI.

## Updates and web UI OTA

- **Do not use web UI OTA on a running Costean OS 40T.** An OTA upload writes the *other* app slot. While Costean OS runs from ota_1, that other slot is **ota_0, the stock fallback**, so a web UI OTA would overwrite the stock copy.
- **Always update over USB to `0xB20000`**: write the new app with the command from step 1 above and run `verify_flash`. otadata already selects ota_1, so it does not need to be written again.

## Back to stock

Write back only the otadata from **your own** backup (bytes 0xF20000 to 0xF22000 of your 16 MB backup), so the bootloader starts stock ota_0 again:

```sh
dd if=my-magicminer40t-backup.bin of=my-stock-otadata.bin bs=1 skip=$((0xF20000)) count=$((0x2000))
esptool.py --chip esp32p4 -p PORT -b 115200 --before default_reset --after hard_reset \
    write_flash --flash_mode keep --flash_freq keep --flash_size keep \
    0xF20000 my-stock-otadata.bin
```

See [`docs/mm40t/FLASHING.md`](docs/mm40t/FLASHING.md) for the full-backup restore if the miner does not boot.

## Build from source

```bash
git clone --recursive https://github.com/Costean/Magic-Miner-40T.git
cd Magic-Miner-40T/main/http_server/costean-ui
npm ci && npm test && npm run build      # web UI -> dist/axe-os
cd ../../..
# ESP-IDF v6.0.x environment (built with v6.0.3), or set IDF_PATH to it
./build-mm40t.sh
```

`build-mm40t.sh` rebuilds the web UI, checks that the UI and firmware versions match, and builds `build-mm40t/esp-miner.bin`. It never flashes anything. `--recursive` brings in the `components/libsecp256k1/libsecp256k1` submodule (bitcoin-core/secp256k1).

Host tests: `test/costean/run.sh` (needs g++/gcc with AddressSanitizer). `npm run mock` in the web UI folder starts a demo API. `tools/mm40t_otadata.py ota_1 otadata_boot_ota1.bin` recreates the otadata file.

## Documentation

- [`docs/mm40t/FLASHING.md`](docs/mm40t/FLASHING.md): USB install, updates, back to stock.
- [`docs/mm40t/SAFETY.md`](docs/mm40t/SAFETY.md): every clamp, start-up gate and trip.
- [`docs/mm40t/CHANGELOG.md`](docs/mm40t/CHANGELOG.md): changes per version.
- [`docs/mm40t/BOOTLOADER_COMPAT.md`](docs/mm40t/BOOTLOADER_COMPAT.md): why the stock bootloader can start this app.
- [`docs/ESP-MINER-UPSTREAM-README.md`](docs/ESP-MINER-UPSTREAM-README.md): the upstream ESP-Miner README.

## Credits and license

Costean OS for the Magic Miner 40T is based on [bitaxeorg/ESP-Miner](https://github.com/bitaxeorg/ESP-Miner) by the Bitaxe / OSMU contributors (GPL-3.0). The firmware is licensed under the GNU General Public License v3.0, and so is Costean OS; see [LICENSE](LICENSE). The Costean web UI is GPL-3.0-or-later.

This is an unofficial firmware and is not affiliated with or endorsed by Magic Miner or the Bitaxe project. All product names belong to their owners.
