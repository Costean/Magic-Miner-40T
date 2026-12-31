#!/usr/bin/env python3
"""Guard against the 40t.10 dashboard failure: 32 URI handlers were registered with a limit of 30,
so the final GET /* handler was dropped and every web page redirected in a loop.
Counts every URI registration in the 40T build, including theme_api.c and other modules."""
import pathlib, re, subprocess, sys

root = pathlib.Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else pathlib.Path(__file__).resolve().parents[2]
MARGIN = 6
TOKEN = re.compile(r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|/\*.*?\*/|//[^\n]*', re.S)

def strip_comments(s):
    return TOKEN.sub(lambda m: '\n' * m.group(0).count('\n') if m.group(0).startswith('/') and not m.group(0).startswith('//') else
                     ('' if m.group(0).startswith('//') else m.group(0)), s)

failed = []
def fail(msg):
    failed.append(msg)

routes = []
scans = []
for base in ('main', 'components', 'managed_components'):
    p = root / base
    if p.exists():
        for ext in ('*.c', '*.h', '*.cpp', '*.hpp', '*.cc'):
            scans.extend(x for x in p.rglob(ext) if 'node_modules' not in x.parts)

limits = []
for p in sorted(set(scans)):
    raw = p.read_text(errors='replace')
    if not re.search(r'httpd_register_uri_handler|costean_register_uri|max_uri_handlers', raw):
        continue
    rel = str(p.relative_to(root))
    s = strip_comments(raw)
    # Preprocess only the file itself, with the 40T build flag, removing unrelated includes.
    pre = re.sub(r'^\s*#\s*(include|pragma)\b[^\n]*', '', s, flags=re.M)
    proc = subprocess.run(['gcc', '-E', '-P', '-x', 'c', '-DCONFIG_COSTEAN_BOARD_MM40T=1', '-'],
                          input=pre, text=True, capture_output=True)
    if proc.returncode:
        fail(f'{rel}: preprocessing failed: {proc.stderr.strip()}')
        continue
    s = proc.stdout
    for m in re.finditer(r'max_uri_handlers\s*=\s*([^;]+);', s):
        try:
            limits.append(int(m.group(1).strip(), 0))
        except ValueError:
            fail(f'{rel}: cannot parse max_uri_handlers = {m.group(1)}')

    if rel == 'main/http_server/uri_register.h':
        continue
    for m in re.finditer(r'\bhttpd_register_uri_handlers?\s*\(', s):
        fail(f'{rel}: unchecked direct URI registration; use costean_register_uri()')

    inserts = []
    for m in re.finditer(r'\bcostean_register_uri\s*\(([^;]*?)\)\s*(?:\)|;)', s):
        args = [a.strip() for a in m.group(1).split(',')]
        if len(args) != 3 or not args[1].startswith('&'):
            fail(f'{rel}: unsupported registration: {m.group(0)}')
            continue
        name = args[1][1:]
        desc = re.search(r'\bhttpd_uri_t\s+' + re.escape(name) + r'\s*=\s*\{(.*?)\}\s*;', s, re.S)
        if not desc:
            fail(f'{rel}: no descriptor for {name}')
            continue
        uri = re.search(r'\.uri\s*=\s*"([^"]*)"', desc.group(1))
        method = re.search(r'\.method\s*=\s*(HTTP_\w+)', desc.group(1))
        if not uri or not method:
            fail(f'{rel}: cannot parse descriptor {name}')
            continue
        routes.append((method.group(1), uri.group(1), rel))
    calls = len(re.findall(r'\bcostean_register_uri\s*\(', s))
    counted = sum(1 for r in routes if r[2] == rel)
    if calls != counted:
        fail(f'{rel}: found {calls} registration calls but counted {counted}')

helper = root / 'main/http_server/uri_register.h'
hs = strip_comments(helper.read_text()) if helper.exists() else ''
if not re.search(r'ESP_LOGE\s*\(', hs) or not re.search(r'httpd_register_uri_handler\s*\(', hs):
    fail('registration wrapper must call httpd_register_uri_handler and log failures with ESP_LOGE')

if len(limits) != 1:
    fail(f'expected one max_uri_handlers setting, found {limits}')
limit = limits[0] if limits else 0
if len(routes) > limit - MARGIN:
    fail(f'{len(routes)} URI registrations exceed max_uri_handlers {limit} minus margin {MARGIN} (= {limit - MARGIN})')
common = [i for i, r in enumerate(routes) if r[0] == 'HTTP_GET' and r[1] == '/*']
if len(common) != 1:
    fail(f'expected one GET /* handler, found {len(common)}')
seen = set()
for method, uri, rel in routes:
    if (method, uri) in seen:
        fail(f'duplicate route {method} {uri} ({rel})')
    seen.add((method, uri))

# Simulate the fixed-size ESP-IDF table in registration order.
table = routes[:limit]
if not failed:
    if ('HTTP_GET', '/*', 'main/http_server/http_server.c') not in table:
        fail('GET /* is not registered within the limit')

n_main = sum(1 for r in routes if r[2] == 'main/http_server/http_server.c')
print(f'mm40t HTTP handlers: {len(routes)} registered / {limit} limit, {limit - len(routes)} free (required margin {MARGIN}); http_server.c {n_main}, other modules {len(routes) - n_main}')
if common:
    print(f'mm40t HTTP handlers: GET /* is registered within the limit: {"yes" if len(routes) <= limit else "depends on order"}')
for msg in failed:
    print('FAILED:', msg)
if not failed:
    print('mm40t HTTP handler limit guard: ok')
sys.exit(1 if failed else 0)
