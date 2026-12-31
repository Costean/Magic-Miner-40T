#include "check.h"
#include <string.h>
#include "../../main/mm40t/mm40t_lcd_screen.h"
#include "../../main/mm40t/mm40t_lcd_blockstate.h"
#include "../../main/costean/scheduler.h"
using namespace costean;

static const int64_t S = 1000000;
static const int64_t MIN = 60 * S;
static int64_t utcOf(int y, int mo, int d, int h, int mi) { return daysFromCivil(y, mo, d) * 86400 + h * 3600 + mi * 60; }

// run the evaluator once a second from t0 to t1 (inclusive), returning the mode at t1
static uint8_t run(mm40t_scr_t &s, int64_t &t, int64_t until, uint8_t sched, int32_t tmo, bool fault = false, bool sd = false, bool blk = false, uint32_t wk = 0)
{
    uint8_t m = s.mode;
    for (; t <= until; t += S) m = mm40t_scr_eval(&s, sched, tmo, fault, sd, blk, wk, t);
    return m;
}

TEST(timeout_off_never_turns_the_screen_off) {
    mm40t_scr_t s{}; int64_t t = 0;
    CHECK_EQ(run(s, t, 48 * 60 * MIN, 0, -1), 0);
    CHECK(s.reason == MM40T_SCR_NORMAL);
    mm40t_scr_t z{}; t = 0;
    CHECK_EQ(run(z, t, 48 * 60 * MIN, 0, 0), 0);          // 0 is treated as never too
    CHECK_EQ(mm40t_scr_timeout_left_s(&s, -1, t), -1);
}

TEST(timeout_turns_backlight_off_after_n_minutes_from_boot) {
    mm40t_scr_t s{}; int64_t t = 10 * S;
    CHECK_EQ(run(s, t, 10 * S + 15 * MIN - S, 0, 15), 0);   // 14:59 after boot: still on
    CHECK_EQ(mm40t_scr_timeout_left_s(&s, 15, t - S), 1);
    CHECK_EQ(run(s, t, t, 0, 15), 2);                        // 15:00: off
    CHECK(s.reason == MM40T_SCR_TIMEOUT);
    CHECK_EQ(mm40t_scr_timeout_left_s(&s, 15, t), 0);
    CHECK(!strcmp(mm40t_scr_reason_key(s.reason), "timeout"));
}

TEST(wake_now_lights_the_screen_and_restarts_the_timeout) {
    mm40t_scr_t s{}; int64_t t = 0;
    CHECK_EQ(run(s, t, 20 * MIN, 0, 15), 2);
    CHECK_EQ(run(s, t, t, 0, 15, false, false, false, 1), 0);   // "Wake screen now"
    CHECK_EQ(run(s, t, t + 15 * MIN - 2 * S, 0, 15, false, false, false, 1), 0);
    CHECK_EQ(run(s, t, t, 0, 15, false, false, false, 1), 2);
}

TEST(schedule_change_wakes_a_timed_out_screen) {
    mm40t_scr_t s{}; int64_t t = 0;
    CHECK_EQ(run(s, t, 20 * MIN, 0, 15), 2);
    // 22:00 window starts: dim. The window start is a wake moment, so dim shows for the timeout period...
    int64_t w0 = t;
    CHECK_EQ(run(s, t, t, 1, 15), 1);
    CHECK(s.reason == MM40T_SCR_SCHEDULE);
    CHECK_EQ(run(s, t, w0 + 15 * MIN - S, 1, 15), 1);
    // ...then the timeout (darkest) wins over the scheduled dim
    CHECK_EQ(run(s, t, t, 1, 15), 2);
    CHECK(s.reason == MM40T_SCR_TIMEOUT);
    // 07:00 window ends: normal, and the screen lights for the timeout period
    int64_t w1 = t;
    CHECK_EQ(run(s, t, t, 0, 15), 0);
    CHECK_EQ(run(s, t, w1 + 15 * MIN - S, 0, 15), 0);
    CHECK_EQ(run(s, t, t, 0, 15), 2);
}

TEST(scheduled_off_reports_schedule_reason) {
    mm40t_scr_t s{}; int64_t t = 0;
    CHECK_EQ(run(s, t, 5 * MIN, 2, -1), 2);
    CHECK(s.reason == MM40T_SCR_SCHEDULE);
}

TEST(timeout_expired_then_block_found_lights_the_screen_until_dismissed) {
    // timeout expired -> block found -> screen lit (user requirement)
    mm40t_blk_state_t b{}; mm40t_blk_evt_t e{};
    mm40t_scr_t s{}; int64_t t = 0;
    CHECK_EQ(run(s, t, 30 * MIN, 0, 15), 2);
    CHECK(s.reason == MM40T_SCR_TIMEOUT);
    mm40t_blk_post(&e, false, 0, 200e12, 140e12, 1797500000);   // real block
    bool is_new = false;
    bool show_banner = true;
    bool due = mm40t_blk_poll(&b, &e, t, show_banner, &is_new);
    CHECK(due); CHECK(is_new);
    CHECK_EQ(mm40t_scr_eval(&s, 0, 15, false, false, due, 0, t), 0);
    CHECK(s.reason == MM40T_SCR_BLOCK);
    // stays lit for hours while the banner is not dismissed, also inside a scheduled-off window
    for (int i = 0; i < 6 * 3600; i++) {
        t += S;
        due = mm40t_blk_poll(&b, &e, t, show_banner, &is_new);
        CHECK_EQ(mm40t_scr_eval(&s, 2, 15, false, false, due, 0, t), 0);
    }
    CHECK(s.reason == MM40T_SCR_BLOCK);
    // dismissed in the web UI: block screen ends, screen stays on for the timeout period, then off again
    show_banner = false;
    t += S;
    due = mm40t_blk_poll(&b, &e, t, show_banner, &is_new);
    CHECK(!due);
    int64_t end = t;
    CHECK_EQ(mm40t_scr_eval(&s, 0, 15, false, false, due, 0, t), 0);
    t += S;
    CHECK_EQ(run(s, t, end + 15 * MIN - S, 0, 15), 0);
    CHECK_EQ(run(s, t, t, 0, 15), 2);
}

TEST(block_found_test_screen_also_wakes_a_dark_screen) {
    mm40t_scr_t s{}; int64_t t = 0;
    CHECK_EQ(run(s, t, 5 * MIN, 2, -1), 2);     // scheduled off
    CHECK_EQ(run(s, t, t + 30 * S, 2, -1, false, false, true), 0);
    CHECK(s.reason == MM40T_SCR_BLOCK);
    CHECK_EQ(run(s, t, t, 2, -1), 2);            // test over: back to scheduled off
}

TEST(fault_and_shutdown_beat_schedule_and_timeout) {
    mm40t_scr_t s{}; int64_t t = 0;
    CHECK_EQ(run(s, t, 30 * MIN, 1, 15), 2);
    CHECK_EQ(run(s, t, t + 60 * MIN, 1, 15, true), 0);          // FAULT / COOLING (overheat trip)
    CHECK(s.reason == MM40T_SCR_FAULT);
    int64_t end = t;
    CHECK_EQ(run(s, t, t, 1, 15), 1);                           // cleared: dim window shows again
    CHECK_EQ(run(s, t, end + 15 * MIN - S, 1, 15), 1);
    CHECK_EQ(run(s, t, t, 1, 15), 2);

    mm40t_scr_t d{}; t = 0;
    CHECK_EQ(run(d, t, 30 * MIN, 2, 15), 2);
    CHECK_EQ(run(d, t, t + 120 * S, 2, 15, false, true), 0);    // SHUTTING DOWN / SAFE TO UNPLUG
    CHECK(d.reason == MM40T_SCR_SHUTDOWN);
    CHECK_EQ(run(d, t, t + 10 * S, 2, 15, true, true), 0);      // failed shutdown = FAULT, still lit
    CHECK(d.reason == MM40T_SCR_FAULT);
    // priority among overrides: FAULT > shutdown > block
    CHECK_EQ(run(d, t, t, 2, 15, false, true, true), 0); CHECK(d.reason == MM40T_SCR_SHUTDOWN);
    CHECK_EQ(run(d, t, t, 2, 15, false, false, true), 0); CHECK(d.reason == MM40T_SCR_BLOCK);
}

TEST(darkest_screen_wins_between_windows) {
    Schedule s; s.enabled = true; s.count = 2;
    Window a; a.enabled = true; a.days = 0x7f; a.start = 22 * 60; a.end = 7 * 60; a.lcd = LcdMode::DIM; strcpy(a.name, "Night");
    Window b = a; b.start = 23 * 60; b.end = 6 * 60; b.lcd = LcdMode::OFF; strcpy(b.name, "Deep night");
    s.windows[0] = a; s.windows[1] = b;
    const Zone &tor = *zoneById("America/Toronto");
    ScheduleResult r = s.evaluate(utcOf(2026, 12, 18, 3, 30), tor);     // 22:30 EST
    CHECK(r.lcd == LcdMode::DIM); CHECK_EQ(r.lcdWindow, 0);
    r = s.evaluate(utcOf(2026, 12, 18, 4, 30), tor);                   // 23:30 EST: both active, off wins
    CHECK(r.lcd == LcdMode::OFF); CHECK_EQ(r.lcdWindow, 1);
    // reversed order: still the darkest
    s.windows[0] = b; s.windows[1] = a;
    r = s.evaluate(utcOf(2026, 12, 18, 4, 30), tor);
    CHECK(r.lcd == LcdMode::OFF); CHECK_EQ(r.lcdWindow, 0);
    r = s.evaluate(utcOf(2026, 12, 18, 17, 0), tor);                   // 12:00 EST
    CHECK(r.lcd == LcdMode::NORMAL); CHECK_EQ(r.lcdWindow, -1);
}

TEST(toronto_zone_and_dst_drive_the_night_window) {
    const Zone *tor = zoneById("America/Toronto");
    CHECK(tor != nullptr);
    CHECK(zoneById("America/New_York") != nullptr);
    CHECK_EQ(toLocal(utcOf(2026, 12, 18, 3, 0), *tor), utcOf(2026, 12, 17, 22, 0));   // EST = UTC-5
    CHECK_EQ(toLocal(utcOf(2026, 7, 1, 3, 0), *tor), utcOf(2026, 6, 30, 23, 0));       // EDT = UTC-4
    // 2027 DST: starts Sun Mar 14 07:00 UTC, ends Sun Nov 7 06:00 UTC
    CHECK(!isDst(utcOf(2027, 3, 14, 6, 59), *tor)); CHECK(isDst(utcOf(2027, 3, 14, 7, 0), *tor));
    CHECK(isDst(utcOf(2027, 11, 7, 5, 59), *tor)); CHECK(!isDst(utcOf(2027, 11, 7, 6, 0), *tor));

    Schedule s; s.enabled = true; s.count = 1;
    Window w; w.enabled = true; w.days = 0x7f; w.start = 22 * 60; w.end = 7 * 60; w.lcd = LcdMode::DIM; strcpy(w.name, "Night");
    s.windows[0] = w;
    // winter: 03:00 UTC = 22:00 EST -> window starts
    CHECK(s.evaluate(utcOf(2026, 12, 18, 2, 59), *tor).lcd == LcdMode::NORMAL);
    CHECK(s.evaluate(utcOf(2026, 12, 18, 3, 0), *tor).lcd == LcdMode::DIM);
    CHECK(s.evaluate(utcOf(2026, 12, 18, 11, 59), *tor).lcd == LcdMode::DIM);    // 06:59 EST
    CHECK(s.evaluate(utcOf(2026, 12, 18, 12, 0), *tor).lcd == LcdMode::NORMAL);  // 07:00 EST
    // summer: 02:00 UTC = 22:00 EDT -> window starts (one hour earlier in UTC)
    CHECK(s.evaluate(utcOf(2026, 7, 2, 1, 59), *tor).lcd == LcdMode::NORMAL);
    CHECK(s.evaluate(utcOf(2026, 7, 2, 2, 0), *tor).lcd == LcdMode::DIM);
    CHECK(s.evaluate(utcOf(2026, 7, 2, 11, 0), *tor).lcd == LcdMode::NORMAL);    // 07:00 EDT
    // Toronto and New York agree
    const Zone &ny = *zoneById("America/New_York");
    for (int64_t u = utcOf(2026, 1, 1, 0, 0); u < utcOf(2027, 1, 1, 0, 0); u += 3600 * 7)
        CHECK_EQ(toLocal(u, *tor), toLocal(u, ny));
}

TEST(zone_list_is_extended_with_valid_rules) {
    int n = 0; bool tor = false, ny = false;
    for (; zoneAt(n); n++) {
        const Zone &z = *zoneAt(n);
        CHECK(z.id && z.id[0]);
        CHECK(zoneById(z.id) == &z);
        CHECK(z.stdOffsetMin >= -720 && z.stdOffsetMin <= 840);
        if (!strcmp(z.id, "America/Toronto")) tor = true;
        if (!strcmp(z.id, "America/New_York")) ny = true;
        if (z.rule == DstRule::NONE) { CHECK(!isDst(utcOf(2026, 7, 1, 0, 0), z)); CHECK(!isDst(utcOf(2026, 1, 1, 0, 0), z)); }
    }
    CHECK(n >= 30); CHECK(tor); CHECK(ny);
    CHECK(!strcmp(defaultZone().id, "America/New_York"));
    CHECK_EQ(toLocal(utcOf(2026, 12, 1, 0, 0), *zoneById("Asia/Kolkata")), utcOf(2026, 12, 1, 5, 30));
    CHECK_EQ(toLocal(utcOf(2026, 7, 1, 12, 0), *zoneById("Europe/Paris")), utcOf(2026, 7, 1, 14, 0));
    CHECK_EQ(toLocal(utcOf(2026, 12, 1, 12, 0), *zoneById("Europe/Paris")), utcOf(2026, 12, 1, 13, 0));
    CHECK(zoneById("Australia/Sydney") == nullptr);   // southern DST rules are not supported, so not offered
}

int main() { return run_all("screen40t"); }
