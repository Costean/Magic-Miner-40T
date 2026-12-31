# Can the stock bootloader boot Costean OS? (Magic Miner 40T, ESP32-P4)

**Verdict: YES. The stock ESP-IDF v5.5.3 bootloader accepts and starts our ESP-IDF v6.0.3 app.**
Every check that bootloader runs before it jumps into an app passes for our image, field for field
identical to the stock app it already boots. Espressif also supports a newer app on an older
bootloader on purpose, because OTA updates can never replace the bootloader. What is still unproven
is the app's own start-up on this exact board (drivers, PSRAM, the C5 Wi-Fi link). That is a hardware
step, and nothing in it can touch the bootloader, the partition table or stock ota_0.

Nothing here needs a different sdkconfig: the header and descriptor already match what the stock
bootloader expects, so no rebuild was required.

## What was compared
| item | source |
|---|---|
| stock bootloader | backup 0x2000..0xB000 (`stock_bootloader.bin`), ESP-IDF v5.5.3-dirty, built Nov 3 2026 09:55:01 |
| stock app | backup ota_0 0x720000, 4 MB: `magicminer-HQ01` v1.0.1, IDF v5.5.3-dirty (factory 0x20000 holds v1.0.0) |
| our app | `build-mm40t/esp-miner.bin`, `esp-miner` 1.0.0-40t.1, IDF v6.0.3 |
| chip (read-only eFuse dump, Dec 8) | ESP32-P4 **v3.2**, eFuse block rev **v1.2**, secure boot off, flash encryption off, no "disable version major" bits |
| bootloader logic | ESP-IDF **v5.5.3** sources: `esp_image_format.c`, `bootloader_common_loader.c`, `bootloader_utility.c` |

The comparison used esptool image-info output for the stock bootloader, the stock app and our app (all checksums and hashes valid), a byte-for-byte comparison of both app descriptors, `tools/mm40t_bootcompat.py` (an offline port of the v5.5.3 loader checks), and the log strings compiled into the stock bootloader, which show what features are built in. The stock bootloader and stock app came from a full backup of a stock miner; those stock dumps are not redistributed here.

## Check by check (v5.5.3 loader order)
| v5.5.3 check | what it requires | stock app | our app | result |
|---|---|---|---|---|
| image magic | 0xE9 | 0xE9 | 0xE9 | pass |
| `check_chip_validity`: chip id | 18 (ESP32-P4) | 18 | 18 | pass |
| min chip rev ≤ chip (v3.2) | `min_chip_rev_full` | 301 | 301 | pass |
| chip ≤ max chip rev | `max_chip_rev_full` | 399 | 399 | pass |
| segment count ≤ 16 | | 8 | 8 | pass |
| header flash settings | DIO, 16 MB, 80 MHz (byte 0x4f), WP 0xee | same | same | pass (the bootloader keeps its own flash setup; the app re-inits flash) |
| app descriptor at segment 0 | magic 0xABCD5432 | yes | yes | pass |
| `check_efuse_blk_validity` | blk rev min ≤ v1.2 ≤ max | 0 .. 199 | 0 .. 199 | pass |
| secure_version / anti-rollback | only when `CONFIG_BOOTLOADER_APP_ANTI_ROLLBACK` | 0 | 0 | not compiled in (no anti-rollback strings); 0 would pass anyway |
| MMU page size | P4 is fixed at 64 KB (`SOC_MMU_PAGE_SIZE_CONFIGURABLE` unset) | 64 KB | 64 KB | pass |
| mapped segment alignment | `(flash offset % 64K) == (vaddr % 64K)` | ok at 0x720000 and 0xB20000 | ok at 0x720000 and 0xB20000 | pass |
| mapped vaddr range | 0x40000000..0x44000000, 1 DROM + 1 IROM | 0x40130020 / 0x40000020 | 0x40150020 / 0x40000020 | pass |
| MMU pages needed | free cache pages | 40 | 33 | pass (ours is smaller) |
| `verify_load_addresses`: RAM | no overlap with bootloader data/loader IRAM 0x4ffac2c0..0x4ffb7688 or the stack check window 0x4ffb4fc0..0x4ffbcfc0 | top 0x4ff3b6a8 | top 0x4ff36708 | pass, about 470 KB margin (ours uses less RAM than stock) |
| TCM / LP-RAM segments | 0x30100000.., 0x50108000.. allowed | 0x30100000 (0x1b8 B), 0x50108080 | 0x30100000 (0x278 B), 0x501080cc | pass (same regions stock already uses) |
| checksum byte | XOR of the segment data | valid | valid | pass |
| appended SHA-256 | the bootloader recomputes it (no secure boot) | valid | valid | pass |
| image fits partition | ≤ 4 MB | 2.52 MB | 2.08 MB (0x2142f0) | pass |

`tools/mm40t_bootcompat.py` repeats these checks offline. It rejects a corrupted copy of our app
(checksum and hash fail) and a copy patched to need chip v3.3 (chip revision check fails), so the
checks are not vacuous.

## OTA data, fallback and rollback in the stock bootloader
- **otadata format.** The entry is 32 bytes per 4 KB sector: `ota_seq`, a 20-byte label, `ota_state`, and `crc = crc32_le(0xFFFFFFFF, ota_seq)`. The bootloader boots slot `(max valid ota_seq - 1) % 2`.
  - Stock otadata has `[0] seq 1 (crc 0x4743989a, valid)` and `[1]` erased, so it boots ota_0.
  - `tools/mm40t_otadata.py ota_0` reproduces the stock otadata byte for byte, which proves the format matches.
  - `tools/mm40t_otadata.py ota_1` adds `[1] seq 2`, and the checker resolves it to **ota_1**.
- **App rollback is not compiled into the stock bootloader.** The rollback-only strings `"otadata[%d] is selected as new and marked PENDING_VERIFY state"` and `"... marking as ABORTED"` are absent. `ota_state` is therefore never acted on, and our app's existing "mark valid if PENDING_VERIFY" call in `main.c` is a harmless no-op.
- **If our ota_1 image fails validation** (corrupt write, wrong chip revision and so on), `bootloader_utility_load_boot_image` tries the slots downwards: ota_1, then **ota_0 (stock v1.0.1)**, then factory (stock v1.0.0). It then writes the slot that worked back to otadata (the `"Set actual ota_seq=%lu in otadata[0]"` string is present). The miner boots stock with no help.
- **If our app passes validation but crashes or hangs while starting**, the bootloader keeps starting it, because there is no rollback. Recovery is over the same USB-C port used for the backup:
  - Write the stock otadata (8 KB at 0xF20000) and the miner boots stock ota_0 again. The flash is otherwise untouched.
  - Download mode is entered by the USB-Serial/JTAG peripheral, worked on Dec 8 with no BOOT button, and does not depend on the app.
  - Our app keeps USB-Serial/JTAG enabled (secondary console) and does not use its pins.
  - Once our app is running, Pools/System can also switch the boot partition back to stock (`esp_ota_set_boot_partition`).
- **Do not flash our IDF 6.0 bootloader.** Espressif states the bootloader "does not support booting apps from older versions of ESP-IDF", so our 6.0 bootloader is not guaranteed to boot the stock 5.5.3 apps. It is shipped only as a last-resort fallback. A full restore of the 16 MB backup puts the stock bootloader back.

## Espressif's compatibility policy (ESP-IDF v6.0 docs, api-guides/bootloader.rst)
> "The OTA (over the air) update process can flash new apps in the field but cannot flash a new
> bootloader. For this reason, the bootloader supports booting apps built from newer versions of
> ESP-IDF. The bootloader does not support booting apps from older versions of ESP-IDF."

## Remaining risk, and why it cannot brick the miner
- **Runtime start-up of our app on this board** (C5 SDIO Wi-Fi, PSRAM, I2C) is only provable on the bench. The worst case is that our app does not come up, and the fix is the 8 KB otadata write above.
- **The ROM download mode is in mask ROM** and is unaffected by anything written to flash. eFuses are never written.
- **We never write** the bootloader (0x2000), the partition table (0xB000), NVS (0xC000), factory (0x20000) or stock ota_0 (0x720000) in the app-only path.
