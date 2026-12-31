#!/bin/bash
# Costean OS for Magic Miner 40T: firmware build (ESP-IDF 6.0.x, target esp32p4). Never flashes anything.
set -e
cd "$(dirname "$0")"
# Uses an ESP-IDF environment that is already exported (idf.py on PATH). Otherwise set IDF_PATH
# (and optionally IDF_TOOLS_PATH) to your ESP-IDF v6.0.x install before running this script.
if ! command -v idf.py >/dev/null 2>&1; then
    if [ -z "${IDF_PATH:-}" ] || [ ! -f "$IDF_PATH/export.sh" ]; then
        echo "ESP-IDF not found: export an ESP-IDF v6.0.x environment first, or set IDF_PATH to it." >&2
        exit 1
    fi
    . "$IDF_PATH/export.sh" >/dev/null
fi
export GITHUB_ACTIONS=true   # embed the dist/ below as-is...
# ...so rebuild the web UI first. Without this the app embedded a stale dist (40t.5 app shipped the 40t.4 UI and the
# dashboard showed "Version mismatch"). Also refuse to build if the dist's version.json disagrees with package.json.
( cd main/http_server/costean-ui && npm run build >/dev/null ) || { echo "web UI build failed"; exit 1; }
ui_v=$(node -p "JSON.parse(require('fs').readFileSync('main/http_server/costean-ui/dist/axe-os/version.json')).www")
pkg_v=$(node -p "require('./main/http_server/costean-ui/package.json').version")
app_v=$(sed -n 's/^set(PROJECT_VER "\(.*\)")/\1/p' CMakeLists.txt)
if [ "$ui_v" != "$pkg_v" ] || [ "$ui_v" != "$app_v" ]; then
    echo "version mismatch: UI dist $ui_v, package.json $pkg_v, firmware PROJECT_VER $app_v"; exit 1
fi
idf.py -B build-mm40t -D IDF_TARGET=esp32p4 -D SDKCONFIG=sdkconfig.mm40t -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.mm40t" "${@:-build}"
