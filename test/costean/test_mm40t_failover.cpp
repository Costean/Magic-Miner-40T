// Costean OS - host tests for Magic Miner 40T failover auto-reboot (main/mm40t/mm40t_failover.h).
#include <cstdio>
#include <cstring>
#include "mm40t_failover.h"

static int g_checks = 0, g_fails = 0;
#define CHECK(cond, msg) do { g_checks++; if (!(cond)) { std::printf("FAIL: %s (line %d)\n", msg, __LINE__); g_fails++; } } while (0)

static mm40t_fo_in_t base_in(int64_t now_s)
{
    mm40t_fo_in_t in;
    std::memset(&in, 0, sizeof in);
    in.reboot_min = 30;
    in.on_fallback = true;
    in.primary_configured = true;
    in.mining_connected = true;
    in.now_s = now_s;
    return in;
}

static void test_validation()
{
    CHECK(mm40t_fo_valid_min(0), "0 (off) is valid");
    CHECK(mm40t_fo_valid_min(5), "5 min is valid");
    CHECK(mm40t_fo_valid_min(30), "30 min is valid");
    CHECK(mm40t_fo_valid_min(1440), "1440 min (24h) is valid");
    CHECK(!mm40t_fo_valid_min(-1), "-1 invalid");
    CHECK(!mm40t_fo_valid_min(1), "1 invalid");
    CHECK(!mm40t_fo_valid_min(4), "4 invalid");
    CHECK(!mm40t_fo_valid_min(1441), "1441 invalid");
}

static void test_disabled()
{
    mm40t_fo_t s; mm40t_fo_init(&s);
    auto in = base_in(1000);
    in.reboot_min = 0;
    CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_NONE, "disabled: no action at start");
    CHECK(s.state == MM40T_FO_IDLE, "disabled: stays idle");
    in.now_s = 10000;
    CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_NONE, "disabled: no action after hours");
    CHECK(s.on_fallback_s == 0, "disabled: timer stays 0");
    CHECK(mm40t_fo_next_probe_s(&s, in.now_s) == 0, "disabled: next_probe_s 0");
}

static void test_timer_and_reset_on_primary()
{
    mm40t_fo_t s; mm40t_fo_init(&s);
    auto in = base_in(600);
    CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_NONE, "enters tracking");
    CHECK(s.state == MM40T_FO_TRACKING, "state tracking");
    CHECK(mm40t_fo_next_probe_s(&s, 600) == 1800, "next probe in 1800s");

    in.now_s = 1200;
    CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_NONE, "10 min on fallback");
    CHECK(s.on_fallback_s == 600, "accumulated 600s");
    CHECK(mm40t_fo_next_probe_s(&s, 1200) == 1200, "next probe in 1200s");

    // Return to primary -> immediate reset
    in.now_s = 1201;
    in.on_fallback = false;
    CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_NONE, "primary return: no action");
    CHECK(s.state == MM40T_FO_IDLE, "primary return: idle");
    CHECK(s.on_fallback_s == 0, "primary return: timer reset");

    // Fall back again -> fresh timer from 2000
    in.now_s = 2000;
    in.on_fallback = true;
    CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_NONE, "re-enter tracking");
    CHECK(s.fallback_since_s == 2000, "fresh fallback_since_s");
}

static void test_min_uptime_guard()
{
    mm40t_fo_t s; mm40t_fo_init(&s);
    auto in = base_in(10);
    in.reboot_min = 5;   // 300s threshold
    CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_NONE, "start at t=10");
    // At t=299: uptime < 300s AND on_fallback=289s -> no probe
    in.now_s = 299;
    CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_NONE, "t=299 blocked");
    // Even if fallback_since_s were 0 (started at boot), t=299 is still < MIN_UPTIME_S
    mm40t_fo_init(&s);
    in.now_s = 0;
    mm40t_fo_step(&s, &in);
    in.now_s = 299;
    CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_NONE, "uptime guard holds at 299s");
    in.now_s = 300;
    CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_PROBE, "probes at 300s");
}

static void test_probe_fail_backoff_then_success_clean_restart()
{
    mm40t_fo_t s; mm40t_fo_init(&s);
    auto in = base_in(1000);
    in.reboot_min = 30;  // 1800s
    CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_NONE, "start tracking");

    in.now_s = 2799;
    CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_NONE, "1s before threshold");
    in.now_s = 2800;
    CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_PROBE, "threshold reached -> probe");
    CHECK(s.state == MM40T_FO_PROBING, "state probing");

    // While probe in flight: no action
    in.now_s = 2801;
    CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_NONE, "probe in flight");

    // Probe fails (primary still down) -> NO reboot, back off 5 min (300s)
    in.now_s = 2803;
    in.probe_done = true;
    in.probe_ok = false;
    CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_NONE, "probe failed: no reboot");
    CHECK(s.state == MM40T_FO_WAIT_RETRY, "state waiting_retry");
    CHECK(s.probe_failed_count == 1, "failed count 1");
    CHECK(mm40t_fo_next_probe_s(&s, 2803) == 300, "reprobe in 300s");

    // Before backoff expires: no probe
    in.probe_done = false;
    in.now_s = 3102;
    CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_NONE, "still in backoff");
    CHECK(mm40t_fo_next_probe_s(&s, 3102) == 1, "1s left in backoff");

    // Backoff expires -> re-probe
    in.now_s = 3103;
    CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_PROBE, "re-probe after 5 min");
    CHECK(s.state == MM40T_FO_PROBING, "state probing again");

    // Primary is back! -> request safe shutdown (NOT immediate restart!)
    in.now_s = 3104;
    in.probe_done = true;
    in.probe_ok = true;
    CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_SHUTDOWN, "probe ok -> safe shutdown");
    CHECK(s.state == MM40T_FO_SHUTTING_DOWN, "state shutting_down");
    CHECK(s.last_probe_ok, "last_probe_ok true");

    // While ramping/cooling (sd_safe == false): wait
    in.probe_done = false;
    in.probe_ok = false;
    in.mining_connected = false; // pool may disconnect during shutdown
    in.now_s = 3120;
    in.sd_safe = false;
    CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_NONE, "waiting for SAFE");

    // Once SAFE (PSU 0mV confirmed & cooled): clean restart!
    in.now_s = 3145;
    in.sd_safe = true;
    CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_RESTART, "SAFE -> clean restart");
}

static void test_guards_block_tracking_and_probe()
{
    const char *names[] = {
        "standby", "manual_shutdown", "fault", "pool_split",
        "user_chose_fallback", "no_primary", "other_shutdown", "disconnected"
    };
    for (int g = 0; g < 8; g++) {
        mm40t_fo_t s; mm40t_fo_init(&s);
        auto in = base_in(1000);
        in.reboot_min = 5;
        mm40t_fo_step(&s, &in);
        CHECK(s.state == MM40T_FO_TRACKING, "pre-guard tracking");

        in.now_s = 2000; // past threshold
        if (g == 0) in.standby_active = true;
        if (g == 1) in.manual_shutdown = true;
        if (g == 2) in.fault = true;
        if (g == 3) in.pool_split = true;
        if (g == 4) in.user_chose_fallback = true;
        if (g == 5) in.primary_configured = false;
        if (g == 6) in.other_shutdown = true;
        if (g == 7) in.mining_connected = false;

        CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_NONE, names[g]);
        CHECK(s.state == MM40T_FO_IDLE, names[g]);
    }
}

static void test_interrupt_during_shutdown()
{
    for (int k = 0; k < 3; k++) {
        mm40t_fo_t s; mm40t_fo_init(&s);
        auto in = base_in(1000);
        in.reboot_min = 5;
        mm40t_fo_step(&s, &in);
        in.now_s = 1300;
        CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_PROBE, "probe");
        in.now_s = 1301; in.probe_done = true; in.probe_ok = true;
        CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_SHUTDOWN, "shutdown started");

        in.now_s = 1310; in.probe_done = false; in.sd_safe = true;
        if (k == 0) in.manual_shutdown = true;
        if (k == 1) in.fault = true;
        if (k == 2) in.standby_active = true;
        CHECK(mm40t_fo_step(&s, &in) == MM40T_FO_ACT_NONE, "interrupt cancels restart");
        CHECK(s.state == MM40T_FO_IDLE, "interrupt resets to idle");
    }
}

static void test_strip_host()
{
    char buf[64];
    mm40t_fo_strip_host("192.0.2.224", buf, sizeof buf);
    CHECK(std::strcmp(buf, "192.0.2.224") == 0, "bare IP");
    mm40t_fo_strip_host("stratum+tcp://public-pool.io:21496", buf, sizeof buf);
    CHECK(std::strcmp(buf, "public-pool.io") == 0, "scheme + port");
    mm40t_fo_strip_host("  stratum+ssl://canada.sample-pools.nl/path ", buf, sizeof buf);
    CHECK(std::strcmp(buf, "canada.sample-pools.nl") == 0, "spaces + scheme + path");
    mm40t_fo_strip_host(nullptr, buf, sizeof buf);
    CHECK(buf[0] == 0, "null safe");
}

static void test_state_keys()
{
    CHECK(std::strcmp(mm40t_fo_state_key(MM40T_FO_IDLE), "idle") == 0, "idle");
    CHECK(std::strcmp(mm40t_fo_state_key(MM40T_FO_TRACKING), "tracking") == 0, "tracking");
    CHECK(std::strcmp(mm40t_fo_state_key(MM40T_FO_PROBING), "probing") == 0, "probing");
    CHECK(std::strcmp(mm40t_fo_state_key(MM40T_FO_WAIT_RETRY), "waiting_retry") == 0, "waiting_retry");
    CHECK(std::strcmp(mm40t_fo_state_key(MM40T_FO_SHUTTING_DOWN), "shutting_down") == 0, "shutting_down");
}

int main()
{
    test_validation();
    test_disabled();
    test_timer_and_reset_on_primary();
    test_min_uptime_guard();
    test_probe_fail_backoff_then_success_clean_restart();
    test_guards_block_tracking_and_probe();
    test_interrupt_during_shutdown();
    test_strip_host();
    test_state_keys();
    std::printf("failover40t: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
