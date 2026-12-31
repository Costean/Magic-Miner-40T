/* Host unit tests for 1.0.0-40t.6:
 * - Forgiving Stratum reconnect grace period & backoff (stratum_handoff.h)
 * - Multi-packet V1 recovery probe (stratum_handoff.h)
 * - Failover/standby orphaned-shutdown adoption race (mm40t_standby.h + mm40t_failover.h)
 * - Persistent event timeline ring buffer & clock back-fill (event_log_core.h)
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "tasks/stratum_handoff.h"
#include "mm40t/mm40t_standby.h"
#include "mm40t/mm40t_failover.h"
#include "costean/event_log_core.h"

static int g_checks = 0;
#define CHECK(c) do { g_checks++; if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

static int test_retry_policy(void)
{
    stratum_retry_state_t r;
    stratum_retry_init(&r);
    CHECK(!r.was_healthy);
    CHECK(stratum_retry_max_attempts(&r) == STRATUM_RETRY_MAX_INITIAL);
    CHECK(!stratum_retry_exhausted(&r));

    /* Cold/initial pool: 5 attempts with 2, 4, 6, 8, 10 s backoff */
    const uint32_t exp_init[] = { 2000, 4000, 6000, 8000, 10000 };
    for (int i = 0; i < 5; i++) {
        CHECK(!stratum_retry_exhausted(&r));
        stratum_retry_record_failure(&r);
        CHECK(stratum_retry_backoff_ms(&r) == exp_init[i]);
    }
    CHECK(stratum_retry_exhausted(&r));

    /* Previously healthy session: 8 attempts with 2, 3, 5, 5, 8, 10, 12, 15 s backoff */
    stratum_retry_mark_healthy(&r);
    CHECK(r.was_healthy);
    CHECK(r.attempts == 0);
    CHECK(stratum_retry_max_attempts(&r) == STRATUM_RETRY_MAX_ESTABLISHED);

    /* Survive a 4-attempt rental-end pool handoff and reconnect cleanly */
    const uint32_t exp_est[] = { 2000, 3000, 5000, 5000, 8000, 10000, 12000, 15000 };
    for (int i = 0; i < 4; i++) {
        stratum_retry_record_failure(&r);
        CHECK(stratum_retry_backoff_ms(&r) == exp_est[i]);
        CHECK(!stratum_retry_exhausted(&r));
    }
    stratum_retry_mark_healthy(&r);
    CHECK(r.attempts == 0 && r.was_healthy);

    /* Genuine outage on established session still exhausts at 8 attempts (~60 s wait) */
    uint32_t total_ms = 0;
    for (int i = 0; i < 8; i++) {
        CHECK(!stratum_retry_exhausted(&r));
        stratum_retry_record_failure(&r);
        uint32_t b = stratum_retry_backoff_ms(&r);
        CHECK(b == exp_est[i]);
        total_ms += b;
    }
    CHECK(stratum_retry_exhausted(&r));
    CHECK(total_ms == 60000);
    return 0;
}

static int test_v1_probe(void)
{
    /* 1. Multi-packet split response (the exact bug that broke pool recovery) */
    stratum_v1_probe_t p;
    stratum_v1_probe_init(&p, 2);

    /* Subscribe response containing ["mining.notify", "sub_id"] tuple must NOT falsely pass as a job! */
    const char *sub_tuple = "{\"id\":1,\"result\":[[[\"mining.set_difficulty\",\"sub0\"],[\"mining.notify\",\"ae6812eb4cd7735a302a8a9dd95cf71f\"]],\"08000002\",4],\"error\":null}\n";
    CHECK(stratum_v1_probe_feed(&p, sub_tuple, strlen(sub_tuple)) == STRATUM_PROBE_CONTINUE);
    CHECK(!p.saw_notify);

    const char *auth_ok = "{\"id\":2,\"result\":true,\"error\":null}\n";
    CHECK(stratum_v1_probe_feed(&p, auth_ok, strlen(auth_ok)) == STRATUM_PROBE_CONTINUE);
    CHECK(p.auth_ok);

    const char *diff_line = "{\"id\":null,\"method\":\"mining.set_difficulty\",\"params\":[4096]}\n";
    CHECK(stratum_v1_probe_feed(&p, diff_line, strlen(diff_line)) == STRATUM_PROBE_CONTINUE);

    /* Split mining.notify across two TCP chunks right in the middle of the method name */
    const char *notify_a = "{\"id\":null,\"method\":\"mining.no";
    const char *notify_b = "tify\",\"params\":[\"job1\",\"0000\"]}\n";
    CHECK(stratum_v1_probe_feed(&p, notify_a, strlen(notify_a)) == STRATUM_PROBE_CONTINUE);
    CHECK(stratum_v1_probe_feed(&p, notify_b, strlen(notify_b)) == STRATUM_PROBE_OK);
    CHECK(p.saw_notify);

    /* 2. Auth rejection: result=false */
    stratum_v1_probe_init(&p, 2);
    const char *auth_false = "{\"id\": 2, \"result\": false, \"error\": null}\n";
    CHECK(stratum_v1_probe_feed(&p, auth_false, strlen(auth_false)) == STRATUM_PROBE_AUTH_FAIL);

    /* 3. Auth rejection: non-null error array */
    stratum_v1_probe_init(&p, 2);
    const char *auth_err = "{\"id\":2,\"result\":null,\"error\":[24,\"Unauthorized worker\",null]}\n";
    CHECK(stratum_v1_probe_feed(&p, auth_err, strlen(auth_err)) == STRATUM_PROBE_AUTH_FAIL);

    /* 4. Unterminated mining.notify at EOF */
    stratum_v1_probe_init(&p, 2);
    const char *eof_notify = "{\"id\":null,\"method\":\"mining.notify\",\"params\":[\"j2\"]}";
    CHECK(stratum_v1_probe_feed(&p, eof_notify, strlen(eof_notify)) == STRATUM_PROBE_CONTINUE);
    CHECK(stratum_v1_probe_finish(&p) == STRATUM_PROBE_OK);

    /* 5. Oversized non-notify line drains cleanly and following mining.notify still succeeds */
    stratum_v1_probe_init(&p, 2);
    char big[3000];
    memset(big, 'x', sizeof(big) - 2);
    big[sizeof(big) - 2] = '\n';
    big[sizeof(big) - 1] = '\0';
    CHECK(stratum_v1_probe_feed(&p, big, strlen(big)) == STRATUM_PROBE_CONTINUE);
    const char *after_big = "{\"method\":\"mining.notify\",\"params\":[]}\n";
    CHECK(stratum_v1_probe_feed(&p, after_big, strlen(after_big)) == STRATUM_PROBE_OK);

    return 0;
}

static int test_failover_standby_adoption(void)
{
    mm40t_fo_t fo;
    mm40t_sb_t sb;
    mm40t_fo_init(&fo);
    mm40t_sb_boot(&sb, false, false, 0);

    /* 1. Miner on fallback for 30 min -> probe succeeds -> failover enters SHUTTING_DOWN */
    mm40t_fo_in_t fin = {};
    fin.reboot_min = 30;
    fin.on_fallback = true;
    fin.primary_configured = true;
    fin.mining_connected = true;
    fin.now_s = 1000;
    CHECK(mm40t_fo_step(&fo, &fin) == MM40T_FO_ACT_NONE);
    CHECK(fo.state == MM40T_FO_TRACKING);

    fin.now_s = 1000 + 30 * 60;
    CHECK(mm40t_fo_step(&fo, &fin) == MM40T_FO_ACT_PROBE);
    CHECK(fo.state == MM40T_FO_PROBING);

    fin.now_s += 2;
    fin.probe_done = true;
    fin.probe_ok = true;
    CHECK(mm40t_fo_step(&fo, &fin) == MM40T_FO_ACT_SHUTDOWN);
    CHECK(fo.state == MM40T_FO_SHUTTING_DOWN);

    /* 2. While shutdown is cooling (sd_phase = 4), standby window starts! */
    mm40t_sb_in_t sin = {};
    sin.sched_known = true;
    sin.want_standby = true;
    sin.fault = false;
    sin.sd_phase = 4; /* MM40T_SD_COOLING */
    sin.now_ms = 2802000;
    sin.adopt_shutdown = (fo.state == MM40T_FO_SHUTTING_DOWN);

    /* Standby adopts the shutdown without calling mm40t_request_shutdown again */
    CHECK(mm40t_sb_step(&sb, &sin) == MM40T_SB_ACT_NONE);
    CHECK(sb.mode == MM40T_SB_STANDBY);
    CHECK(sb.marker == true);

    /* Failover sees standby_active and resets cleanly */
    fin.probe_done = false;
    fin.standby_active = true;
    CHECK(mm40t_fo_step(&fo, &fin) == MM40T_FO_ACT_NONE);
    CHECK(fo.state == MM40T_FO_IDLE);

    /* Shutdown finishes to SAFE while still in standby window -> stays in standby */
    sin.sd_phase = MM40T_SB_SD_SAFE;
    sin.adopt_shutdown = false;
    CHECK(mm40t_sb_step(&sb, &sin) == MM40T_SB_ACT_NONE);
    CHECK(sb.mode == MM40T_SB_STANDBY);

    /* Standby window ends -> standby restarts the miner! (No longer orphaned in SAFE!) */
    sin.want_standby = false;
    CHECK(mm40t_sb_step(&sb, &sin) == MM40T_SB_ACT_RESTART);
    CHECK(sb.mode == MM40T_SB_RUN);
    CHECK(sb.marker == false);

    /* 3. Manual shutdown still wins over standby even if adopt_shutdown were true */
    mm40t_sb_boot(&sb, false, false, 0);
    mm40t_sb_manual_shutdown(&sb);
    sin.want_standby = true;
    sin.sd_phase = MM40T_SB_SD_SAFE;
    sin.adopt_shutdown = true;
    CHECK(mm40t_sb_step(&sb, &sin) == MM40T_SB_ACT_NONE);
    CHECK(sb.mode == MM40T_SB_MANUAL_OFF);

    /* 4. FAULT / SD_FAILED still wins and is never adopted */
    mm40t_sb_boot(&sb, false, false, 0);
    sin.fault = false;
    sin.sd_phase = MM40T_SB_SD_FAILED;
    sin.adopt_shutdown = true;
    CHECK(mm40t_sb_step(&sb, &sin) == MM40T_SB_ACT_NONE);
    CHECK(sb.mode == MM40T_SB_RUN);

    sin.fault = true;
    sin.sd_phase = 4;
    CHECK(mm40t_sb_step(&sb, &sin) == MM40T_SB_ACT_NONE);
    CHECK(sb.mode == MM40T_SB_RUN);

    return 0;
}

static int test_event_log_store(void)
{
    costean_event_store_t st;
    memset(&st, 0xA5, sizeof(st)); /* uninitialized PSRAM garbage */

    /* Cold init */
    CHECK(!costean_event_store_init(&st));
    CHECK(st.boot_id == 1);
    CHECK(st.count == 0);

    /* Push event before clock sync */
    costean_event_store_push(&st, COSTEAN_EV_INFO, COSTEAN_EV_CAT_SYSTEM, "boot", "Boot #1 (power on)", 1000, 0);
    costean_event_store_push(&st, COSTEAN_EV_WARN, COSTEAN_EV_CAT_POOL, "pool_dropped", "Disconnected from pool.example:3333", 5000, 0);
    CHECK(st.count == 2);
    CHECK(st.items[0].epoch_s == 0);
    CHECK(st.items[1].epoch_s == 0);

    /* Sync clock at uptime 20s, UTC 1766840020 -> boot_epoch_s = 1766840000 */
    costean_event_store_sync_clock(&st, 1766840020, 20000);
    CHECK(st.boot_epoch_s == 1766840000);
    CHECK(st.items[0].epoch_s == 1766840001);
    CHECK(st.items[1].epoch_s == 1766840005);

    /* Warm reboot preserves events and increments boot_id */
    CHECK(costean_event_store_init(&st));
    CHECK(st.boot_id == 2);
    CHECK(st.count == 2);
    CHECK(st.boot_epoch_s == 0);

    /* New boot event before clock sync, then sync later -> old boot events untouched */
    costean_event_store_push(&st, COSTEAN_EV_INFO, COSTEAN_EV_CAT_SYSTEM, "boot", "Boot #2 (software restart)", 2000, 0);
    costean_event_store_sync_clock(&st, 1766850010, 10000);
    CHECK(st.boot_epoch_s == 1766850000);
    CHECK(st.items[0].epoch_s == 1766840001); /* boot 1 untouched */
    CHECK(st.items[2].epoch_s == 1766850002); /* boot 2 back-filled */

    /* Wrap-around past COSTEAN_EVENT_CAPACITY */
    for (int i = 0; i < 150; i++) {
        costean_event_store_push(&st, COSTEAN_EV_INFO, COSTEAN_EV_CAT_SCHEDULE, "profile_change", "Profile tick", 10000 + i * 1000, 1766850010 + i);
    }
    CHECK(st.count == COSTEAN_EVENT_CAPACITY);
    costean_event_t snap[COSTEAN_EVENT_CAPACITY];
    uint32_t n = costean_event_store_snapshot(&st, snap, COSTEAN_EVENT_CAPACITY);
    CHECK(n == COSTEAN_EVENT_CAPACITY);
    for (uint32_t i = 1; i < n; i++) {
        CHECK(snap[i].seq == snap[i - 1].seq + 1);
    }
    CHECK(snap[n - 1].seq == 153);

    return 0;
}

int main(void)
{
    if (test_retry_policy()) return 1;
    if (test_v1_probe()) return 1;
    if (test_failover_standby_adoption()) return 1;
    if (test_event_log_store()) return 1;
    printf("mm40t_handoff: %d checks, 0 failed\n", g_checks);
    return 0;
}
