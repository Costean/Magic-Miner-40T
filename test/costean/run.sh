#!/bin/bash
# Costean OS host unit tests: pool split + failover (V1, V1+TLS and SV2 mixed), scheduler, governor/auto-tune, long history,
# Bitaxe 602 profile values, the 128x32 OLED renderer, the boot-loop guard and Wi-Fi failure reasons.
# usage: test/costean/run.sh   (from the repository root). Needs g++/gcc with AddressSanitizer.
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd); W=${TMPDIR:-/tmp}/costean-unit; mkdir -p $W
F="-g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer"
S=$ROOT/main/costean; T=$ROOT/test/costean; rc=0
g++ -std=c++17 $F $T/test_pool_split.cpp $S/poolsplit.cpp -o $W/t_split
g++ -std=c++17 $F $T/test_scheduler.cpp $S/scheduler.cpp $S/tuning.cpp -o $W/t_sched
g++ -std=c++17 $F $T/test_tuning.cpp $S/tuning.cpp $S/rollup.cpp -o $W/t_tune
g++ -std=c++17 $F $T/test_searcher.cpp $S/tuning.cpp -o $W/t_search
g++ -std=c++17 $F $T/test_board602.cpp $S/board602.cpp $S/tuning.cpp -o $W/t_602
gcc -std=c11 $F -I$S $T/test_lode_oled.c $S/lode_oled.c $S/lode_font.c -o $W/t_oled
gcc -std=c11 $F -I$S $T/test_ota_check.c $S/ota_check.c -o $W/t_ota
gcc -std=c11 $F -I$S -I$ROOT/components/connect/include $T/test_boot_guard.c $S/boot_guard_logic.c -o $W/t_guard
gcc -std=c11 $F -I$ROOT/components/stratum/include -I$ROOT/main $ROOT/test/host/test_request_timing.c -o $W/t_reqtiming
gcc -std=c11 $F -I$ROOT/components/stratum/include $ROOT/test/host/test_tls_error.c -o $W/t_tlserr
I2="-I$ROOT/main -I$S -I$ROOT/components/stratum_v2/include -I$ROOT/components/stratum/include"
gcc -std=c11 $F $I2 -c $ROOT/main/pool_split_sv2_core.c -o $W/psv2.o
gcc -std=c11 $F $I2 -c $ROOT/components/stratum_v2/sv2_protocol.c -o $W/sv2p.o
gcc -std=c11 $F $I2 -c $ROOT/main/pool_split_core.c -o $W/psc.o
g++ -std=c++17 $F $I2 $T/test_split_sv2.cpp $S/costean_split.cpp $S/poolsplit.cpp $W/psv2.o $W/sv2p.o $W/psc.o -o $W/t_split_sv2 -lm
gcc -std=c11 $F -I$ROOT/main $ROOT/test/host/test_pool_split_core.c -o $W/t_split_core
gcc -std=c11 $F -c $ROOT/main/mm40t/mm40t_core.c -o $W/mm40t_core.o && gcc -std=c11 $F -c $ROOT/main/mm40t/mm40t_lcd_text.c -o $W/mm40t_lcd_text.o && g++ -std=c++17 $F -I$ROOT/main/mm40t $T/test_mm40t.cpp $W/mm40t_core.o $W/mm40t_lcd_text.o -o $W/t_mm40t -lm
gcc -std=c11 $F -I$ROOT/main/mm40t $T/test_mm40t_stockpool.c $W/mm40t_core.o -o $W/t_stockpool -lm
g++ -std=c++17 $F -I$ROOT/main/mm40t $T/test_mm40t_screen.cpp $S/scheduler.cpp $S/tuning.cpp -o $W/t_screen40t
g++ -std=c++17 $F -I$ROOT/main/mm40t $T/test_mm40t_standby.cpp $S/scheduler.cpp $S/tuning.cpp $W/mm40t_core.o $W/mm40t_lcd_text.o -o $W/t_standby40t -lm
g++ -std=c++17 $F -I$ROOT/main/mm40t $T/test_mm40t_failover.cpp -o $W/t_failover40t
g++ -std=c++17 $F -I$ROOT/main $T/test_mm40t_handoff.cpp -o $W/t_handoff40t
g++ -std=c++17 $F -I$ROOT/main/mm40t $T/test_mm40t_sched_profile.cpp $S/scheduler.cpp $S/tuning.cpp $W/mm40t_core.o -o $W/t_schedprof40t -lm
gcc -std=c11 $F -I$ROOT/main/mm40t $T/test_mm40t_lcdnet.c $W/mm40t_core.o $W/mm40t_lcd_text.o -o $W/t_lcdnet -lm
gcc -std=c11 $F -I$ROOT/main/mm40t $T/test_mm40t_die_temp.c $ROOT/main/mm40t/mm40t_die_temp_core.c -o $W/t_dietemp40t -lm
gcc -std=c11 $F -I$ROOT/main/mm40t $T/test_mm40t_chips.c $ROOT/main/mm40t/mm40t_chips_core.c -o $W/t_chips40t -lm
for t in t_chips40t t_dietemp40t t_handoff40t t_schedprof40t t_failover40t t_standby40t t_screen40t t_lcdnet t_stockpool t_split_core t_split_sv2 t_mm40t t_tlserr t_reqtiming t_split t_sched t_tune t_search t_602 t_oled t_guard; do $W/$t || rc=1; done
# OTA upload checks, also against the last build outputs when they exist
B=$ROOT/build; FAC=$(ls $ROOT/../out-c*/esp-miner-factory-60[12]-*.bin 2>/dev/null | tail -n 1)
$W/t_ota $B/esp-miner.bin $B/www.bin "${FAC:-/nonexistent}" || rc=1
python3 $T/check_oled_polarity.py || rc=1
python3 $T/check_psram_flash.py || rc=1
python3 $T/check_split_init.py || rc=1
python3 $T/check_mm40t_routes.py || rc=1
python3 $T/check_mm40t_http_handlers.py || rc=1
python3 $T/check_mm40t_stockpool.py || rc=1
python3 $T/check_mm40t_wifi.py || rc=1
python3 $T/check_mm40t_sdio.py || rc=1
exit $rc
