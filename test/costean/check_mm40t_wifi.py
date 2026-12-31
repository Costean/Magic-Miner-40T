#!/usr/bin/env python3
"""Source checks for the 40T Wi-Fi start path (40t.11). Fails on 40t.10, where wifi_init() returned early while Ethernet
had an IP (Wi-Fi never started, scans failed) and with no Ethernet IP and no saved network (no setup hotspot), and a
single esp_wifi_init() failure was never retried. Usage: check_mm40t_wifi.py"""
import os, re, sys
base = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
src = open(os.path.join(base, "components/connect/connect.c")).read()
eth = open(os.path.join(base, "components/connect/eth_mm40t.c")).read()
code = re.sub(r'//[^\n]*|/\*.*?\*/', '', src, flags=re.S)
bad = []

m = re.search(r'void wifi_init\(GlobalState \* GLOBAL_STATE\)\s*\{(.*?)\n\}\n', code, re.S)
if not m:
    bad.append("wifi_init not found")
else:
    body = m.group(1)
    a = body.find("#ifdef CONFIG_COSTEAN_BOARD_MM40T"); b = body.find("#endif", a)
    blk = body[a:b] if 0 <= a < b else ""
    if not blk: bad.append("40T block in wifi_init not found")
    t = blk.find("wifi_start_task")
    if t < 0: bad.append("40T wifi_init must start the Wi-Fi start task")
    elif "return" in blk[:t]: bad.append("40T wifi_init returns before Wi-Fi is started (the 40t.10 bug)")

if re.search(r'ESP_ERROR_CHECK\s*\(\s*esp_wifi_(init|start|set_mode|set_config)', code):
    bad.append("Wi-Fi calls must never be ESP_ERROR_CHECK'd (the C5 may not answer)")
t = re.search(r'static void wifi_start_task\(void \*arg\)\s*\{(.*?)\n\}\n', code, re.S)
if not t or "for (" not in t.group(1) or "vTaskDelay" not in t.group(1):
    bad.append("wifi_start_task must retry esp_wifi_init with a delay")

for line in code.splitlines():
    lm = re.search(r'ESP_LOG\w\(\s*\w+\s*,\s*"(?:[^"\\]|\\.)*"(.*)', line)
    if lm and re.search(r'pass', lm.group(1)):
        bad.append("a log line mentions a password: " + line.strip()[:100])

if "esp_netif_set_route_prio(s_netif" not in eth:
    bad.append("Ethernet must outrank the Wi-Fi station as default route (route_prio)")
if re.search(r'is_connected\s*=\s*false;\s*\n\s*s_ap_off_at_us', code):
    bad.append("a Wi-Fi disconnect must not mark the miner offline while Ethernet is up")
if '"Costean_%02X%02X"' not in src and '"Costean"' not in src:
    bad.append("40T setup hotspot must be named Costean_XXXX")

for x in bad: print("FAILED:", x)
print("mm40t Wi-Fi start path:", "FAILED" if bad else "ok")
sys.exit(1 if bad else 0)
