#!/usr/bin/env python3
"""Guard for the 40t.8 bug: a body {"mm40t":{...}} sent to PATCH /api/system was validated (mm40t_check_system_patch) and then
ignored, so lcdTestBlock (and every other mm40t.* key) returned HTTP 200 and did nothing. Every PATCH handler that accepts the
"mm40t" key must hand it to mm40t_patch(). Usage: check_mm40t_routes.py [path to http_server.c]"""
import re, sys, pathlib
root = pathlib.Path(__file__).resolve().parents[2]
src = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else root / 'main/http_server/http_server.c'
s = re.sub(r'//[^\n]*|/\*.*?\*/', '', src.read_text(), flags=re.S)
bad = 0
for name in ('PATCH_update_settings', 'PATCH_costean'):
    m = re.search(r'static esp_err_t ' + name + r'\(httpd_req_t \* ?req\)\s*\{(.*?)\n\}\n', s, re.S)
    if not m: print(f'FAILED: {name} not found'); bad = 1; continue
    if 'mm40t_patch(' not in m.group(1):
        print(f'FAILED: {name} never calls mm40t_patch(): the "mm40t" key is accepted and silently dropped'); bad = 1
print('mm40t PATCH routes guard:', 'FAILED' if bad else 'ok')
sys.exit(bad)
