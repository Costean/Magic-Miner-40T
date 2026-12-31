# Flashing Costean OS onto the Magic Miner 40T

> **Read this whole page first.** Costean OS for the Magic Miner 40T is installed over USB with esptool. It writes only
> two places: the app slot **ota_1 at 0xB20000** and **otadata at 0xF20000**. Everything else on the flash stays exactly
> as it is, including the stock firmware in ota_0, which stays your fallback.

**Not affiliated with, or endorsed by, Magic Miner.** For the **Magic Miner 40T (board HQ01, ESP32-P4 + ESP32-C5, 30x BM1370, 16 MB flash)** only.

## Before you start

1. **Make your own full 16 MB backup over USB and check it.** Keep it somewhere safe. It is the only way to put every byte back.
   ```sh
   esptool.py --chip esp32p4 -p PORT -b 115200 read_flash 0x0 0x1000000 my-magicminer40t-backup.bin
   esptool.py --chip esp32p4 -p PORT -b 115200 verify_flash 0x0 my-magicminer40t-backup.bin
   ```
   Replace `PORT` with your serial port (`/dev/cu.usbmodem…` on macOS, `/dev/ttyACM0` on Linux, `COMx` on Windows).
2. Download the release files and check them:
   ```sh
   sha256sum -c SHA256SUMS.txt        # macOS: shasum -a 256 -c SHA256SUMS.txt
   ```
   Every line must say `OK`.
3. Check which chip and which MAC you are connected to (read-only):
   ```sh
   esptool.py --chip esp32p4 -p PORT -b 115200 read_mac
   esptool.py --chip esp32p4 -p PORT -b 115200 flash_id
   ```

Download mode is entered by the ESP32-P4 USB-Serial/JTAG port. There is no BOOT button and none is needed.
**Opening the USB serial port can reset the ESP32-P4**, so do not open it just to watch logs. Read logs from the web UI
(Diagnostics & Logs) or `GET /api/system/logs` instead.

> **Check the addresses before you write.** The firmware `.bin` goes to **0xB20000** (ota_1) and `otadata_boot_ota1.bin` goes to **0xF20000**.
> **0x2000 is the stock bootloader and 0xB000 is the partition table.** They are *not* the firmware addresses, even though some
> ESP32 guides use 0x1000 or 0x2000 for the bootloader of a full image. Writing the firmware there can stop the miner from booting.

## Flash layout (stock partition table at 0xB000, never rewritten)

| offset | size | content | Costean OS install |
|---|---|---|---|
| 0x2000 | to 0xB000 | stock bootloader (ESP-IDF v5.5.3) | **untouched** |
| 0xB000 | 4 KB | partition table | **untouched** |
| 0xC000 | 64 KB | nvs (Wi-Fi and settings) | **untouched** (Costean OS reads Wi-Fi, hostname and the stock pools from it on first boot) |
| 0x20000 | 4 MB | factory: stock | **untouched** |
| 0x420000 | 2 MB | webui (stock web pages) | **untouched** |
| 0x620000 | 1 MB | images | **untouched** |
| 0x720000 | 4 MB | ota_0: stock v1.0.1 | **untouched = your fallback** |
| **0xB20000** | 4 MB | ota_1 | **Costean OS app goes here** |
| **0xF20000** | 8 KB | otadata | **rewritten to select ota_1** |
| 0xF22000 | 64 KB | coredump | untouched |

The Costean web UI is built into the app binary. There is **no separate www.bin** to flash.

## Install (USB, esptool)

Write the app first and verify it. Only then switch otadata. If anything stops halfway, otadata still points at
stock ota_0 and the miner boots stock as before.

```sh
# 1. Write the Costean OS app into ota_1
esptool.py --chip esp32p4 -p PORT -b 115200 --before default_reset --after no_reset \
    write_flash --flash_mode keep --flash_freq keep --flash_size keep \
    0xB20000 esp-miner-MagicMiner40T-1.0.0-40t.11.bin

# 2. Verify it
esptool.py --chip esp32p4 -p PORT -b 115200 --before default_reset --after no_reset \
    verify_flash --flash_mode keep --flash_freq keep --flash_size keep \
    0xB20000 esp-miner-MagicMiner40T-1.0.0-40t.11.bin

# 3. Only after step 2 says "verify OK": point otadata at ota_1
esptool.py --chip esp32p4 -p PORT -b 115200 --before default_reset --after hard_reset \
    write_flash --flash_mode keep --flash_freq keep --flash_size keep \
    0xF20000 otadata_boot_ota1.bin
```

Then unplug and reconnect the miner. The stock bootloader starts ota_1 (Costean OS). Its fallback order is
ota_1, then ota_0, then factory (see [BOOTLOADER_COMPAT.md](BOOTLOADER_COMPAT.md)).

### Never do this

- **Never run `erase_flash`, `erase_region` or "Erase Flash / Erase All"** in any tool.
- **Never burn eFuses.** Never run `burn_efuse`, `burn_key` or any `espefuse` write command.
- **Never write the bootloader (0x2000), the partition table (0xB000), `factory`, `ota_0`, `nvs` or `webui`.**
- **Never write address 0x0.** A merged or factory image written at 0x0 would overwrite the bootloader and partition table.
- **Never flash the ESP32-C5** (the Wi-Fi co-processor). Costean OS uses its stock firmware unchanged.
- Always use `-b 115200` and `--flash_mode keep --flash_freq keep --flash_size keep`.

### Web flasher (esptool-js)

The stock Magic Miner web UI has no firmware update page, so a stock miner is flashed over USB. If you use
Espressif's browser flasher (esptool-js) instead of the command line:

- Baud rate **115200**. If it switches to a higher baud rate and fails, reconnect at 115200.
- Leave **Flash Mode, Flash Frequency and Flash Size on "keep"**.
- Add exactly two rows: `esp-miner-MagicMiner40T-1.0.0-40t.11.bin` at **0xB20000**, and `otadata_boot_ota1.bin` at **0xF20000**.
  Do not put 0x0 in an address field.
- Do not tick erase.

### Web UI OTA: do not use it on the 40T

- **Initial installation from stock requires USB (`esptool.py`).** The stock Magic Miner 40T firmware has no web update page.
- **Do not use web UI OTA on a running Costean OS 40T.** An OTA upload writes the *other* app slot. While Costean OS runs
  from ota_1, that other slot is **ota_0, the stock v1.0.1 fallback**, so a web UI OTA would overwrite the stock copy.
- **Always update over USB to `0xB20000`** (ota_1), with the same steps as the install above: write the new app, run
  `verify_flash`, and leave otadata as it is (it already selects ota_1).

## Back to stock

Write back only otadata so the bootloader starts stock ota_0 again. Use the otadata saved from **your own** backup
(bytes 0xF20000 to 0xF22000 of your 16 MB backup file):

```sh
dd if=my-magicminer40t-backup.bin of=my-stock-otadata.bin bs=1 skip=$((0xF20000)) count=$((0x2000))
esptool.py --chip esp32p4 -p PORT -b 115200 --before default_reset --after hard_reset \
    write_flash --flash_mode keep --flash_freq keep --flash_size keep \
    0xF20000 my-stock-otadata.bin
```

While Costean OS is running, `POST /api/system/boot` with the label `ota_0` also switches the boot slot back to stock.

If the miner does not boot at all, restore your full 16 MB backup at 0x0 (this puts back every byte, including
Wi-Fi and pool settings):

```sh
esptool.py --chip esp32p4 -p PORT -b 115200 --before default_reset --after no_reset \
    write_flash --flash_mode keep --flash_freq keep --flash_size keep 0x0 my-magicminer40t-backup.bin
esptool.py --chip esp32p4 -p PORT -b 115200 verify_flash 0x0 my-magicminer40t-backup.bin
```
