#!/bin/bash
# Builds and runs the host LCD preview: tools/mm40t_lcd_preview/build.sh OUT_DIR
set -e
HERE=$(cd "$(dirname "$0")" && pwd); ROOT=$(cd "$HERE/../.." && pwd); OUT=${1:-$HERE/out-preview}
W=/tmp/mm40t_lcd_preview_obj; mkdir -p "$W" "$OUT" "$OUT/anim"
# host lv_conf: the firmware one with the 40T branch on, no RTOS, no ESP heap
echo '#define CONFIG_COSTEAN_BOARD_MM40T 1' > "$W/sdkconfig.h"
sed -e 's/LV_OS_FREERTOS/LV_OS_NONE/' -e '/LV_MEM_POOL_INCLUDE/d' -e '/LV_MEM_POOL_ALLOC/d' "$ROOT/main/lv_conf.h" > "$W/lv_conf.h"
LV=$ROOT/managed_components/lvgl__lvgl
CF="-O1 -w -DLV_CONF_INCLUDE_SIMPLE -I$W -I$LV -I$ROOT/main/mm40t"
if [ ! -f "$W/liblvgl.a" ] || [ "$ROOT/main/lv_conf.h" -nt "$W/liblvgl.a" ]; then
  rm -f "$W"/*.o
  find "$LV/src" -name '*.c' | grep -v -e '/drivers/' -e '/others/vg_lite_tvg/' -e '/libs/thorvg/' -e '/draw/nxp/' -e '/draw/renesas/' -e '/draw/vg_lite/' -e '/draw/espressif/' -e '/draw/sdl/' -e '/draw/opengles/' -e '/draw/dma2d/' -e '/draw/eve/' \
    | xargs -P "$(nproc)" -I{} sh -c 'gcc '"$CF"' -c "{}" -o "'"$W"'/$(echo "{}" | md5sum | cut -c1-12).o"'
  ar rcs "$W/liblvgl.a" "$W"/*.o
fi
gcc $CF -std=gnu11 "$HERE/preview.c" "$ROOT/main/mm40t/mm40t_lcd_pages.c" "$ROOT/main/mm40t/mm40t_lcd_text.c" "$ROOT/main/mm40t/mm40t_core.c" "$W/liblvgl.a" -lm -o "$W/preview"
"$W/preview" "$OUT"
python3 - "$OUT" <<'PY'
import sys, glob, os
from PIL import Image
out = sys.argv[1]
ims = []
for p in sorted(glob.glob(os.path.join(out, '*.ppm'))):
    im = Image.open(p).convert('RGB'); base = p[:-4]
    im.save(base + '-320x170.png'); im.resize((960, 510), Image.NEAREST).save(base + '-960x510.png'); os.remove(p)
    ims.append((os.path.basename(base), im))
cols = 3; pad = 18; lab = 26; cw, ch = 960, 510
rows = (len(ims) + cols - 1) // cols
from PIL import ImageDraw
sheet = Image.new('RGB', (cols * cw + (cols + 1) * pad, rows * (ch + lab) + (rows + 1) * pad), (16, 16, 18))
d = ImageDraw.Draw(sheet)
for i, (n, im) in enumerate(ims):
    r, c = divmod(i, cols); x = pad + c * (cw + pad); y = pad + r * (ch + lab + pad)
    sheet.paste(im.resize((cw, ch), Image.NEAREST), (x, y)); d.text((x, y + ch + 4), n, fill=(230, 220, 210))
sheet.save(os.path.join(out, 'contact-sheet.png'))
print('preview:', out, len(ims), 'pages')
PY
