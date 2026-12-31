#!/usr/bin/env python3
"""40t.12: the 40T's ESP-Hosted SDIO link must match the stock Magic Miner app (HQ01 v1.0.1, stock_ota0.bin).
Values read from the stock app: its esp_hosted default SDIO config (72-byte struct at 0x40183c50, returned by
esp_hosted_get_default_sdio_config @0x40025358), the fallback stores in hosted_sdio_init (@0x400255a0..0x400255d2), the
reset sequence in ensure_slave_bus_ready (@0x4002408a: out, 1, 10 ms, 0, 10 ms, 1, 1500 ms = active high) and the
expected slave id 0x17 (ESP32-C5). 40t.2..40t.11 had CLK/CMD swapped (18/19), which fails here.
Checks sdkconfig.defaults.mm40t, sdkconfig.mm40t and, when present, build-mm40t/config/sdkconfig.h."""
import os, re, sys
base = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
STOCK = {
    "ESP_HOSTED_SDIO_HOST_INTERFACE": "y", "ESP_HOSTED_CP_TARGET_ESP32C5": "y", "ESP_HOSTED_SDIO_SLOT": "1",
    "ESP_HOSTED_SDIO_BUS_WIDTH": "4", "ESP_HOSTED_SDIO_CLOCK_FREQ_KHZ": "40000",
    "ESP_HOSTED_SDIO_PIN_CLK": "19", "ESP_HOSTED_SDIO_PIN_CMD": "18",
    "ESP_HOSTED_SDIO_PIN_D0": "14", "ESP_HOSTED_SDIO_PIN_D1": "15", "ESP_HOSTED_SDIO_PIN_D2": "16", "ESP_HOSTED_SDIO_PIN_D3": "17",
    "ESP_HOSTED_SDIO_GPIO_RESET_SLAVE": "54", "ESP_HOSTED_SDIO_RESET_ACTIVE_HIGH": "y", "ESP_HOSTED_SDIO_RESET_DELAY_MS": "1500",
    "ESP_HOSTED_SDIO_OPTIMIZATION_RX_STREAMING_MODE": "y", "ESP_HOSTED_SDIO_TX_Q_SIZE": "20", "ESP_HOSTED_SDIO_RX_Q_SIZE": "20",
}
OFF = ["ESP_HOSTED_SD_PWR_CTRL_LDO_INTERNAL_IO", "ESP_HOSTED_SDIO_RESET_ACTIVE_LOW"]   # stock has no on-chip LDO code
bad = []
def kv(path):
    d = {}
    for line in open(path):
        m = re.match(r'CONFIG_(\w+)=("?)(.*?)\2\s*$', line)
        if m: d[m.group(1)] = m.group(3)
    return d
cfg = kv(os.path.join(base, "sdkconfig.mm40t"))
for k, v in STOCK.items():
    if cfg.get(k) != v: bad.append("sdkconfig.mm40t: CONFIG_%s=%s, stock has %s" % (k, cfg.get(k), v))
for k in OFF:
    if cfg.get(k) == "y": bad.append("sdkconfig.mm40t: CONFIG_%s must be off (stock)" % k)
dfl = kv(os.path.join(base, "sdkconfig.defaults.mm40t"))
# ESP_HOSTED_SDIO_PIN_* have no Kconfig prompt (derived from PRIV_*_SLOT_1), so a defaults file must set the PRIV ones;
# setting the derived ones is silently ignored (how 40t.2..40t.11 got CLK/CMD swapped).
PRIV = {"ESP_HOSTED_PRIV_SDIO_PIN_CLK_SLOT_1": "19", "ESP_HOSTED_PRIV_SDIO_PIN_CMD_SLOT_1": "18",
        "ESP_HOSTED_PRIV_SDIO_PIN_D0_SLOT_1": "14", "ESP_HOSTED_PRIV_SDIO_PIN_D1_4BIT_BUS_SLOT_1": "15",
        "ESP_HOSTED_PRIV_SDIO_PIN_D2_4BIT_BUS_SLOT_1": "16", "ESP_HOSTED_PRIV_SDIO_PIN_D3_4BIT_BUS_SLOT_1": "17",
        "ESP_HOSTED_SDIO_GPIO_RESET_SLAVE": "54", "ESP_HOSTED_SDIO_CLOCK_FREQ_KHZ": "40000"}
for k, v in PRIV.items():
    if dfl.get(k) != v: bad.append("sdkconfig.defaults.mm40t: CONFIG_%s=%s, stock has %s" % (k, dfl.get(k), v))
    if cfg.get(k) != v: bad.append("sdkconfig.mm40t: CONFIG_%s=%s, stock has %s" % (k, cfg.get(k), v))
for k in ("ESP_HOSTED_SDIO_PIN_CLK", "ESP_HOSTED_SDIO_PIN_CMD", "ESP_HOSTED_SDIO_PIN_D0"):
    if k in dfl: bad.append("sdkconfig.defaults.mm40t sets CONFIG_%s, which Kconfig ignores (set the PRIV_*_SLOT_1 one)" % k)
h = os.path.join(base, "build-mm40t", "config", "sdkconfig.h")
if os.path.exists(h):
    hd = dict(re.findall(r'#define CONFIG_(\w+) (\S+)', open(h).read()))
    for k, v in STOCK.items():
        want = "1" if v == "y" else v
        if hd.get(k) != want: bad.append("build sdkconfig.h: CONFIG_%s=%s, stock has %s" % (k, hd.get(k), want))
for x in bad: print("FAILED:", x)
print("mm40t ESP-Hosted SDIO config vs stock:", "FAILED" if bad else "ok")
sys.exit(1 if bad else 0)
