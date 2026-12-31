#!/usr/bin/env bash
# Assemble the Magic Miner 40T flash artifacts + docs + SHA256SUMS. Writes files only; never touches a device.
# usage: tools/mm40t_artifacts.sh OUT_DIR STOCK_DUMP_DIR
#   STOCK_DUMP_DIR holds stock_bootloader.bin (0x2000..0xB000) and stock_ota0.bin, cut from your own 16 MB stock backup.
set -euo pipefail
OUT=${1:?out dir}; STOCK=${2:?stock dump dir}
ROOT=$(cd "$(dirname "$0")/.." && pwd); B="$ROOT/build-mm40t"
mkdir -p "$OUT/docs"
cp "$B/esp-miner.bin"                          "$OUT/costean-40t-app.bin"
cp "$B/bootloader/bootloader.bin"              "$OUT/bootloader-idf6.0.3.bin"
cp "$B/partition_table/partition-table.bin"    "$OUT/partition-table.bin"
cp "$B/ota_data_initial.bin"                   "$OUT/ota_data_initial.bin"
cp "$STOCK/stock_bootloader.bin"               "$OUT/stock-bootloader-0x2000.bin"
python3 "$ROOT/tools/mm40t_otadata.py" ota_1 "$OUT/otadata-boot-ota1.bin"
python3 "$ROOT/tools/mm40t_otadata.py" ota_0 "$OUT/stock-otadata-boot-ota0.bin"
SIZE=$(stat -c %s "$OUT/costean-40t-app.bin")
if [ "$SIZE" -ge $((0x400000)) ]; then echo "app ($SIZE bytes) does not fit the 4 MB ota_1 slot" >&2; exit 1; fi
python3 "$ROOT/tools/mm40t_bootcompat.py" "$OUT/stock-bootloader-0x2000.bin" "$STOCK/stock_ota0.bin" \
    "$OUT/costean-40t-app.bin" "$OUT/otadata-boot-ota1.bin" > "$OUT/docs/bootcompat_check.txt"
for d in FLASHING SAFETY CHANGELOG BOOTLOADER_COMPAT; do cp "$ROOT/docs/mm40t/$d.md" "$OUT/docs/"; done
cp "$ROOT/docs/mm40t/FLASHING.md" "$OUT/FLASHING.md"
{ echo "app size: $SIZE bytes (0x$(printf %x "$SIZE")) of 4194304 (ota_1 slot), $((SIZE*100/4194304)) %";
  echo "built from: $(git -C "$ROOT" rev-parse --short HEAD) (ESP-IDF 6.0.3, target esp32p4"; } > "$OUT/BUILD_INFO.txt"
( cd "$OUT" && find . -type f ! -name SHA256SUMS ! -path './screens/*' | sed 's#^\./##' | sort | xargs sha256sum > SHA256SUMS )
echo "OK: $OUT"
