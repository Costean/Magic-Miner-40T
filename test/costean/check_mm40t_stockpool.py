#!/usr/bin/env python3
"""Source checks for the stock Magic Miner pool carry-over (40t.10): boot order, read-only access to stock keys,
no values in log lines, default pool unchanged. Fails on 40t.9 (no migration)."""
import os, re, sys
root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
main = open(os.path.join(root, "main/main.c")).read()
power = open(os.path.join(root, "main/mm40t/mm40t_power.c")).read()
bad = []

# 1. app_main order: nvs_config_init -> migrate -> SYSTEM_init_system (loads the pools) -> mm40t_settings_boot (sets the done flag)
pos = {n: main.find(n + "(") for n in ("nvs_config_init", "mm40t_stock_pool_migrate", "SYSTEM_init_system", "mm40t_settings_boot")}
if min(pos.values()) < 0 or not (pos["nvs_config_init"] < pos["mm40t_stock_pool_migrate"] < pos["SYSTEM_init_system"] < pos["mm40t_settings_boot"]):
    bad.append("boot order wrong or migration call missing: %r" % pos)

# 2. the migration section only reads stock NVS
a = power.find("/* ---------------- stock pool carry-over")
b = power.find("void mm40t_settings_boot")
sec = power[a:b] if 0 <= a < b else ""
if not sec:
    bad.append("stock pool section not found")
else:
    if "NVS_READONLY" not in sec: bad.append("migration must open the namespace NVS_READONLY")
    if re.search(r"nvs_(set|erase|commit)", sec): bad.append("migration must not write/erase/commit stock NVS keys")
    if "MM40T_NVS_FLAG_INIT" not in sec: bad.append("migration must be gated on the first-boot flag")
    if "our_slot_configured(0)" not in sec: bad.append("migration must skip when pool slot 1 is already configured")
    for m in re.finditer(r"ESP_LOG[EWIDV]\s*\(([^;]*);", sec):
        args = m.group(1)
        fmt_end = args.rfind('"')
        rest = args[fmt_end + 1:]
        if re.search(r"\b(url|user|pass|cert|host|js)\b", rest):
            bad.append("log line may carry a value: ESP_LOG(" + args[:70] + ")")
# 3. the default pool stays public-pool.io
kc = open(os.path.join(root, "main/Kconfig.projbuild")).read()
if 'default "public-pool.io"' not in kc: bad.append("Kconfig default pool changed")
print("FAIL: " + "; ".join(bad) if bad else "ok: mm40t stock pool carry-over source checks")
sys.exit(1 if bad else 0)
