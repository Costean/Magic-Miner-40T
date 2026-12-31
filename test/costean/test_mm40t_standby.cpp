// 40t.3 scheduled standby: the decision logic the 40T power task runs once a second (mm40t_standby.h), driven by the
// real schedule evaluator (scheduler.cpp) in America/Toronto, plus the standby LCD screen (mm40t_lcd_text.c).
#include "check.h"
#include <string.h>
#include <string>
#include "../../main/mm40t/mm40t_standby.h"
#include "../../main/mm40t/mm40t_lcd_screen.h"
#include "../../main/costean/scheduler.h"
extern "C" {
#include "mm40t_core.h"
#include "mm40t_lcd_text.h"
}
using namespace costean;

static int64_t utcOf(int y, int mo, int d, int h, int mi) { return daysFromCivil(y, mo, d) * 86400 + h * 3600 + mi * 60; }
static const Zone &TOR() { return *zoneById("America/Toronto"); }
// Toronto local wall time -> UTC (EST -5 / EDT -4; the caller picks a time that exists)
static int64_t tor(int y, int mo, int d, int h, int mi)
{
    int64_t guess = utcOf(y, mo, d, h, mi) + 5 * 3600;
    if (toLocal(guess, TOR()) != utcOf(y, mo, d, h, mi)) guess -= 3600;
    return guess;
}

static Window win(uint16_t start, uint16_t end, PowerMode p, LcdMode l = LcdMode::NORMAL, uint8_t days = 0x7f, const char *name = "Night")
{
    Window w; w.enabled = true; w.days = days; w.start = start; w.end = end; w.power = p; w.lcd = l;
    snprintf(w.name, sizeof w.name, "%s", name);
    return w;
}

// The power task around the state machine: shutdown takes 20 s to reach SAFE, a restart is a reboot, NVS holds the marker.
struct Sim {
    Schedule sch;
    mm40t_sb_t sb{};
    bool nvsMarker = false, nvsOverride = false;
    int sd = MM40T_SD_NONE; int64_t sdT0 = 0;
    bool fault = false, loaded = true, clockValid = true;
    bool boardOn = true;      // the hashboard is powered and mining
    int shutdowns = 0, restarts = 0, releases = 0;
    int64_t nowMs = 0;
    std::string log;

    void boot(int64_t utc) {
        (void) utc;
        bool ovr = nvsOverride; nvsOverride = false;    // one-shot: erased by the boot that reads it
        mm40t_sb_boot(&sb, nvsMarker, ovr, nowMs);
        sd = MM40T_SD_NONE; fault = false;
        boardOn = !mm40t_sb_holds_board(&sb);
    }
    ScheduleResult eval(int64_t utc) const { return sch.enabled ? sch.evaluate(utc, TOR()) : ScheduleResult(); }
    mm40t_sb_act_t tick(int64_t utc) {
        nowMs += 1000;
        if (sd != MM40T_SD_NONE && sd != MM40T_SD_SAFE && sd != MM40T_SD_FAILED && nowMs - sdT0 >= 20000) sd = MM40T_SD_SAFE;
        ScheduleResult r = eval(utc);
        mm40t_sb_in_t in{};
        in.sched_known = loaded && clockValid;
        in.want_standby = loaded && clockValid && sch.enabled && r.power == PowerMode::STANDBY;
        in.fault = fault || sd == MM40T_SD_FAILED;
        in.sd_phase = sd;
        in.now_ms = nowMs;
        mm40t_sb_act_t a = mm40t_sb_step(&sb, &in);
        nvsMarker = sb.marker;
        if (a == MM40T_SB_ACT_SHUTDOWN) { shutdowns++; if (sd == MM40T_SD_NONE) { sd = MM40T_SD_REQUESTED; sdT0 = nowMs; } boardOn = false; log += "S"; }
        if (a == MM40T_SB_ACT_RELEASE) { releases++; boardOn = true; log += "L"; }
        if (a == MM40T_SB_ACT_RESTART) { restarts++; log += "R"; boot(utc); }
        return a;
    }
    // run once a second from t0 to t1 inclusive
    void run(int64_t t0, int64_t t1) { for (int64_t t = t0; t <= t1; t++) tick(t); }
    void manualShutdown() { mm40t_sb_manual_shutdown(&sb); nvsMarker = sb.marker; if (sd == MM40T_SD_NONE) { sd = MM40T_SD_REQUESTED; sdT0 = nowMs; } boardOn = false; }
    // "Start mining": the flag is only saved inside a standby window (mm40t_standby_manual_start), then a restart
    void manualStart(int64_t utc) {
        ScheduleResult r = eval(utc);
        if (sb.mode == MM40T_SB_STANDBY || sb.mode == MM40T_SB_HOLD || (sch.enabled && r.power == PowerMode::STANDBY)) nvsOverride = true;
        boot(utc);
    }
};

static Sim nightly() { Sim s; s.sch.enabled = true; s.sch.count = 1; s.sch.windows[0] = win(22 * 60, 7 * 60, PowerMode::STANDBY); return s; }

TEST(window_start_runs_the_safe_shutdown_once) {
    Sim s = nightly(); s.boot(0);
    s.run(tor(2026, 12, 17, 21, 58), tor(2026, 12, 17, 21, 59) + 59);
    CHECK_EQ(s.shutdowns, 0); CHECK(s.boardOn); CHECK(!s.nvsMarker);
    s.run(tor(2026, 12, 17, 22, 0), tor(2026, 12, 17, 22, 5));
    CHECK_EQ(s.shutdowns, 1); CHECK(!s.boardOn); CHECK(s.nvsMarker);
    CHECK(s.sb.mode == MM40T_SB_STANDBY); CHECK_EQ(s.sd, MM40T_SD_SAFE);
    CHECK(!strcmp(mm40t_sb_mode_key(s.sb.mode), "standby"));
}

TEST(window_end_restarts_like_start_mining) {
    Sim s = nightly(); s.boot(0);
    s.run(tor(2026, 12, 17, 21, 59), tor(2026, 12, 18, 6, 59) + 59);
    CHECK_EQ(s.shutdowns, 1); CHECK_EQ(s.restarts, 0);
    s.tick(tor(2026, 12, 18, 7, 0));
    CHECK_EQ(s.restarts, 1);
    CHECK(!s.nvsMarker);                 // cleared before the restart, so the boot is a normal one
    CHECK(s.sb.mode == MM40T_SB_RUN); CHECK(s.boardOn);
    s.run(tor(2026, 12, 18, 7, 0) + 1, tor(2026, 12, 18, 21, 59));
    CHECK_EQ(s.shutdowns, 1); CHECK_EQ(s.restarts, 1);
    s.run(tor(2026, 12, 18, 22, 0), tor(2026, 12, 18, 22, 1));
    CHECK_EQ(s.shutdowns, 2);            // the next night applies normally
    CHECK(s.log == "SRS");
}

TEST(window_end_waits_until_the_shutdown_is_safe) {
    Sim s; s.sch.enabled = true; s.sch.count = 1; s.sch.windows[0] = win(22 * 60, 22 * 60 + 1, PowerMode::STANDBY);
    s.boot(0);
    s.run(tor(2026, 12, 17, 22, 0), tor(2026, 12, 17, 22, 1) + 5);   // the window is over 60 s in, cooling took 20 s
    CHECK_EQ(s.restarts, 1);
    Sim q; q.sch = s.sch; q.boot(0);
    q.run(tor(2026, 12, 17, 22, 0), tor(2026, 12, 17, 22, 0) + 1);
    q.sdT0 = q.nowMs + 1000000;          // still cooling when the window ends
    q.run(tor(2026, 12, 17, 22, 1), tor(2026, 12, 17, 22, 3));
    CHECK_EQ(q.restarts, 0); CHECK(q.sb.mode == MM40T_SB_STANDBY);
    q.sd = MM40T_SD_SAFE; q.tick(tor(2026, 12, 17, 22, 3) + 1);
    CHECK_EQ(q.restarts, 1);
}

TEST(reboot_inside_window_boots_held_and_stays_off) {
    Sim s = nightly(); s.boot(0);
    s.run(tor(2026, 12, 17, 22, 0), tor(2026, 12, 17, 22, 1));
    CHECK(s.nvsMarker);
    // power cut at 02:00; the miner comes back without network time for 40 s
    s.nowMs = 0; s.clockValid = false; s.boot(tor(2026, 12, 18, 2, 0));
    CHECK(mm40t_sb_holds_board(&s.sb)); CHECK(!s.boardOn);
    s.run(tor(2026, 12, 18, 2, 0), tor(2026, 12, 18, 2, 0) + 40);
    CHECK_EQ(s.releases, 0); CHECK(!s.boardOn); CHECK(s.sb.mode == MM40T_SB_HOLD);
    s.clockValid = true;
    s.tick(tor(2026, 12, 18, 2, 1));
    CHECK(s.sb.mode == MM40T_SB_STANDBY); CHECK(!s.boardOn); CHECK(s.nvsMarker);
    CHECK_EQ(s.shutdowns, 2);            // the same shutdown entry confirms the rail off and shows standby
    s.run(tor(2026, 12, 18, 2, 1) + 1, tor(2026, 12, 18, 6, 59));
    CHECK_EQ(s.releases, 0); CHECK_EQ(s.restarts, 0); CHECK(!s.boardOn);
    s.tick(tor(2026, 12, 18, 7, 0));
    CHECK_EQ(s.restarts, 1); CHECK(s.boardOn);
}

TEST(power_back_after_the_window_starts_like_a_normal_boot) {
    Sim s = nightly(); s.nvsMarker = true;
    s.boot(tor(2026, 12, 18, 8, 15));
    CHECK(!s.boardOn);
    s.tick(tor(2026, 12, 18, 8, 15));
    CHECK_EQ(s.releases, 1); CHECK(s.boardOn); CHECK(!s.nvsMarker); CHECK(s.sb.mode == MM40T_SB_RUN);
    CHECK(!s.sb.hold_timed_out);
}

TEST(manual_shutdown_is_never_started_by_the_schedule) {
    Sim s = nightly(); s.boot(0);
    s.run(tor(2026, 12, 17, 20, 0), tor(2026, 12, 17, 20, 1));
    s.manualShutdown();
    s.run(tor(2026, 12, 17, 20, 1) + 1, tor(2026, 12, 18, 9, 0));
    CHECK_EQ(s.shutdowns, 0); CHECK_EQ(s.restarts, 0); CHECK(!s.boardOn);
    CHECK(s.sb.mode == MM40T_SB_MANUAL_OFF); CHECK(!s.nvsMarker);
    // Shut down pressed during scheduled standby: it is the user's now, the window end does not start it
    Sim q = nightly(); q.boot(0);
    q.run(tor(2026, 12, 17, 22, 0), tor(2026, 12, 17, 23, 0));
    CHECK_EQ(q.shutdowns, 1);
    q.manualShutdown();
    q.run(tor(2026, 12, 17, 23, 0) + 1, tor(2026, 12, 18, 7, 30));
    CHECK_EQ(q.restarts, 0); CHECK(!q.boardOn); CHECK(!q.nvsMarker);
}

TEST(manual_start_overrides_until_the_window_ends) {
    Sim s = nightly(); s.boot(0);
    s.run(tor(2026, 12, 17, 22, 0), tor(2026, 12, 18, 1, 0));
    CHECK(s.sb.mode == MM40T_SB_STANDBY);
    s.manualStart(tor(2026, 12, 18, 1, 0));
    CHECK(s.boardOn);                    // the boot after Start mines straight away
    CHECK(s.sb.mode == MM40T_SB_RUN); CHECK(s.sb.override_pending);
    s.tick(tor(2026, 12, 18, 1, 1));
    CHECK(s.sb.mode == MM40T_SB_OVERRIDE); CHECK(s.boardOn); CHECK(s.nvsMarker);
    CHECK(!strcmp(mm40t_sb_mode_key(s.sb.mode), "override"));
    s.run(tor(2026, 12, 18, 1, 1) + 1, tor(2026, 12, 18, 6, 59) + 59);
    CHECK_EQ(s.shutdowns, 1); CHECK(s.boardOn);
    s.tick(tor(2026, 12, 18, 7, 0));
    CHECK(s.sb.mode == MM40T_SB_RUN); CHECK(!s.nvsMarker); CHECK_EQ(s.restarts, 0);
    s.run(tor(2026, 12, 18, 21, 59), tor(2026, 12, 18, 22, 1));
    CHECK_EQ(s.shutdowns, 2); CHECK(!s.boardOn);      // the next window applies normally
}

TEST(override_does_not_survive_a_reboot) {
    Sim s = nightly(); s.boot(0);
    s.run(tor(2026, 12, 17, 22, 0), tor(2026, 12, 17, 22, 1));
    s.manualStart(tor(2026, 12, 17, 23, 0));
    s.tick(tor(2026, 12, 17, 23, 0));
    CHECK(s.sb.mode == MM40T_SB_OVERRIDE);
    s.boot(tor(2026, 12, 18, 3, 0));     // power cut during the override
    CHECK(mm40t_sb_holds_board(&s.sb)); CHECK(!s.boardOn);
    s.tick(tor(2026, 12, 18, 3, 0));
    CHECK(s.sb.mode == MM40T_SB_STANDBY);
    // Start mining outside any standby window saves no flag
    Sim q = nightly(); q.boot(0);
    q.manualStart(tor(2026, 12, 17, 12, 0));
    CHECK(!q.sb.override_pending);
}

TEST(fault_always_wins) {
    Sim s = nightly(); s.boot(0);
    s.fault = true;
    s.run(tor(2026, 12, 17, 22, 0), tor(2026, 12, 17, 22, 2));
    CHECK_EQ(s.shutdowns, 0);            // a latched FAULT already keeps the PSU off; the schedule stays out of it
    Sim q = nightly(); q.boot(0);
    q.run(tor(2026, 12, 17, 22, 0), tor(2026, 12, 17, 22, 1));
    q.sd = MM40T_SD_FAILED;              // the rail could not be confirmed off
    q.run(tor(2026, 12, 18, 6, 59), tor(2026, 12, 18, 7, 5));
    CHECK_EQ(q.restarts, 0); CHECK(q.sb.mode == MM40T_SB_STANDBY);
    q.sd = MM40T_SD_SAFE; q.fault = true;
    q.tick(tor(2026, 12, 18, 7, 6));
    CHECK_EQ(q.restarts, 0);
    Sim h = nightly(); h.nvsMarker = true; h.boot(tor(2026, 12, 18, 9, 0)); h.fault = true;
    h.run(tor(2026, 12, 18, 9, 0), tor(2026, 12, 18, 9, 1));
    CHECK_EQ(h.releases, 0); CHECK(!h.boardOn);
}

TEST(no_valid_clock_decides_nothing) {
    Sim s = nightly(); s.clockValid = false; s.boot(0);
    s.run(tor(2026, 12, 17, 22, 0), tor(2026, 12, 17, 23, 0));
    CHECK_EQ(s.shutdowns, 0); CHECK(s.boardOn);       // without the marker it mines normally
    s.clockValid = true; s.tick(tor(2026, 12, 17, 23, 0) + 1);
    CHECK_EQ(s.shutdowns, 1);                         // and the schedule takes over once the clock is set
    // held boot without network time: hold, at most 30 min, then mine; standby again once the clock is valid
    Sim h = nightly(); h.nvsMarker = true; h.clockValid = false; h.nowMs = 0; h.boot(0);
    h.run(tor(2026, 12, 18, 1, 0), tor(2026, 12, 18, 1, 29) + 58);
    CHECK_EQ(h.releases, 0); CHECK(!h.boardOn);
    h.run(tor(2026, 12, 18, 1, 29) + 59, tor(2026, 12, 18, 1, 31));
    CHECK_EQ(h.releases, 1); CHECK(h.boardOn); CHECK(h.sb.hold_timed_out); CHECK(!h.nvsMarker);
    h.clockValid = true; h.tick(tor(2026, 12, 18, 1, 40));
    CHECK_EQ(h.shutdowns, 1); CHECK(h.sb.mode == MM40T_SB_STANDBY);
    // config not loaded yet counts as unknown too
    Sim l = nightly(); l.loaded = false; l.nvsMarker = true; l.boot(0);
    l.run(tor(2026, 12, 18, 9, 0), tor(2026, 12, 18, 9, 0) + 10);
    CHECK_EQ(l.releases, 0);
}

TEST(overlapping_windows_standby_wins) {
    Schedule s; s.enabled = true; s.count = 3;
    s.windows[0] = win(21 * 60, 23 * 60, PowerMode::RUN, LcdMode::DIM, 0x7f, "Evening dim");
    s.windows[1] = win(22 * 60, 6 * 60, PowerMode::STANDBY, LcdMode::NORMAL, 0x7f, "Night");
    s.windows[2] = win(5 * 60, 7 * 60, PowerMode::STANDBY, LcdMode::OFF, 0x7f, "Early");
    ScheduleResult r = s.evaluate(tor(2026, 12, 17, 21, 30), TOR());
    CHECK(r.power == PowerMode::RUN); CHECK(r.lcd == LcdMode::DIM);
    CHECK_EQ(r.nextPowerChangeLocal, utcOf(2026, 12, 17, 22, 0));
    r = s.evaluate(tor(2026, 12, 17, 22, 30), TOR());
    CHECK(r.power == PowerMode::STANDBY); CHECK_EQ(r.powerWindow, 1); CHECK(r.lcd == LcdMode::DIM);
    CHECK_EQ(r.nextPowerChangeLocal, utcOf(2026, 12, 18, 7, 0));   // 22:00-06:00 + 05:00-07:00 = one standby until 07:00
    CHECK_EQ(r.nextChangeLocal, utcOf(2026, 12, 17, 23, 0));       // the screen still changes at 23:00
    r = s.evaluate(tor(2026, 12, 18, 5, 30), TOR());
    CHECK(r.power == PowerMode::STANDBY); CHECK(r.lcd == LcdMode::OFF);
    // a RUN window never cancels a standby window
    Schedule t; t.enabled = true; t.count = 2;
    t.windows[0] = win(0, 0, PowerMode::RUN, LcdMode::DIM);          // all day dim
    t.windows[1] = win(1 * 60, 2 * 60, PowerMode::STANDBY);
    CHECK(t.evaluate(tor(2026, 12, 17, 1, 30), TOR()).power == PowerMode::STANDBY);
    CHECK(t.evaluate(tor(2026, 12, 17, 2, 30), TOR()).power == PowerMode::RUN);
}

TEST(midnight_crossing_window_by_start_day) {
    Schedule s; s.enabled = true; s.count = 1;
    s.windows[0] = win(23 * 60, 2 * 60, PowerMode::STANDBY, LcdMode::NORMAL, 1 << 5, "Fri night");   // Friday only
    CHECK(s.evaluate(tor(2026, 12, 18, 23, 30), TOR()).power == PowerMode::STANDBY);   // Fri 23:30
    CHECK(s.evaluate(tor(2026, 12, 19, 1, 59), TOR()).power == PowerMode::STANDBY);    // Sat 01:59
    CHECK(s.evaluate(tor(2026, 12, 19, 2, 0), TOR()).power == PowerMode::RUN);         // Sat 02:00
    CHECK(s.evaluate(tor(2026, 12, 19, 23, 30), TOR()).power == PowerMode::RUN);       // Sat 23:30: not a Friday
    CHECK(s.evaluate(tor(2026, 12, 18, 0, 30), TOR()).power == PowerMode::RUN);        // Fri 00:30 (Thu night is not in)
    ScheduleResult r = s.evaluate(tor(2026, 12, 19, 1, 0), TOR());
    char hm[8]; mm40t_sb_hhmm(r.nextPowerChangeLocal, hm, sizeof hm);
    CHECK(!strcmp(hm, "02:00"));
    r = s.evaluate(tor(2026, 12, 19, 12, 0), TOR());
    CHECK_EQ(r.nextPowerChangeLocal, utcOf(2026, 12, 25, 23, 0));   // next Friday
}

TEST(dst_in_toronto) {
    Sim a = nightly(); a.boot(0);
    // Nov 1 2026: clocks go back at 02:00 EDT. The night of Oct 31 starts 22:00 EDT (02:00Z) and ends 07:00 EST (12:00Z).
    a.run(utcOf(2026, 11, 1, 1, 59), utcOf(2026, 11, 1, 2, 1));
    CHECK_EQ(a.shutdowns, 1);
    a.run(utcOf(2026, 11, 1, 2, 1) + 1, utcOf(2026, 11, 1, 11, 59) + 59);
    CHECK_EQ(a.restarts, 0);
    a.tick(utcOf(2026, 11, 1, 12, 0));
    CHECK_EQ(a.restarts, 1);              // 10 h of standby that night
    // Mar 8 2026: clocks go forward at 02:00 EST. The night of Mar 7 starts 22:00 EST (03:00Z) and ends 07:00 EDT (11:00Z).
    Sim b = nightly(); b.boot(0);
    b.run(utcOf(2026, 3, 8, 2, 59), utcOf(2026, 3, 8, 3, 1));
    CHECK_EQ(b.shutdowns, 1);
    b.run(utcOf(2026, 3, 8, 3, 1) + 1, utcOf(2026, 3, 8, 10, 59) + 59);
    CHECK_EQ(b.restarts, 0);
    b.tick(utcOf(2026, 3, 8, 11, 0));
    CHECK_EQ(b.restarts, 1);              // 8 h that night
    // resume time shown during standby is local wall time
    ScheduleResult r = b.sch.evaluate(utcOf(2026, 3, 8, 5, 0), TOR());
    char hm[8]; mm40t_sb_hhmm(r.nextPowerChangeLocal, hm, sizeof hm);
    CHECK(!strcmp(hm, "07:00"));
    // a window inside the skipped hour (02:00-02:30 on Mar 8) simply does not happen that day
    Schedule g; g.enabled = true; g.count = 1; g.windows[0] = win(2 * 60, 2 * 60 + 30, PowerMode::STANDBY, LcdMode::NORMAL, 1 << 0);
    int on = 0;
    for (int64_t t = utcOf(2026, 3, 8, 5, 0); t < utcOf(2026, 3, 8, 9, 0); t += 60) on += g.evaluate(t, TOR()).power == PowerMode::STANDBY;
    CHECK_EQ(on, 0);
}

TEST(schedule_disabled_does_nothing_and_switching_off_ends_standby) {
    Sim s = nightly(); s.sch.enabled = false; s.boot(0);
    s.run(tor(2026, 12, 17, 21, 59), tor(2026, 12, 17, 23, 0));
    CHECK_EQ(s.shutdowns, 0); CHECK(s.boardOn);
    Sim q = nightly(); q.boot(0);
    q.run(tor(2026, 12, 17, 22, 0), tor(2026, 12, 17, 22, 5));
    CHECK_EQ(q.shutdowns, 1);
    q.sch.enabled = false;                // "Schedules on" unticked and saved during standby
    q.tick(tor(2026, 12, 17, 22, 6));
    CHECK_EQ(q.restarts, 1); CHECK(!q.nvsMarker); CHECK(q.boardOn);
    q.run(tor(2026, 12, 17, 22, 6) + 1, tor(2026, 12, 17, 23, 0));
    CHECK_EQ(q.shutdowns, 1);
    // a window that is switched off (on = false) does nothing either
    Sim w = nightly(); w.sch.windows[0].enabled = false; w.boot(0);
    w.run(tor(2026, 12, 17, 22, 0), tor(2026, 12, 17, 22, 2));
    CHECK_EQ(w.shutdowns, 0);
}

TEST(no_pool_hold_and_running_states_take_the_same_path) {
    // the state machine only asks for the shutdown entry; sd_begin handles RUNNING, idle, paused and no-pool alike
    Sim s = nightly(); s.boot(0); s.boardOn = false;   // e.g. "BOARD OFF: NO POOL"
    s.run(tor(2026, 12, 17, 22, 0), tor(2026, 12, 17, 22, 1));
    CHECK_EQ(s.shutdowns, 1); CHECK(s.sb.mode == MM40T_SB_STANDBY);
    // a shutdown that is not ours already under way: never stacked on top
    Sim q = nightly(); q.boot(0); q.sd = MM40T_SD_COOLING; q.sdT0 = 0;
    q.tick(tor(2026, 12, 17, 22, 0));
    CHECK_EQ(q.shutdowns, 0);
}

TEST(window_model_backward_compatible) {
    Window w;                              // a window saved before 40t.3 has no power key: RUN
    CHECK(w.power == PowerMode::RUN);
    Window n = win(22 * 60, 7 * 60, PowerMode::RUN, LcdMode::DIM, 0x7f, "Night screen");
    CHECK(Schedule::validate(n) == nullptr);
    Window sb = win(22 * 60, 7 * 60, PowerMode::STANDBY);    // standby with a normal screen is a real window
    CHECK(Schedule::validate(sb) == nullptr);
    Window none = win(22 * 60, 7 * 60, PowerMode::RUN, LcdMode::NORMAL);
    CHECK(Schedule::validate(none) != nullptr);
    Window bad = sb; bad.power = (PowerMode) 7;
    CHECK(Schedule::validate(bad) != nullptr);
    // the user's saved "Night screen" dim window keeps working exactly as before and never stops mining
    Sim s; s.sch.enabled = true; s.sch.count = 1; s.sch.windows[0] = n; s.boot(0);
    s.run(tor(2026, 12, 17, 21, 59), tor(2026, 12, 18, 7, 1));
    CHECK_EQ(s.shutdowns, 0); CHECK(s.boardOn);
    ScheduleResult r = s.sch.evaluate(tor(2026, 12, 17, 23, 0), TOR());
    CHECK(r.lcd == LcdMode::DIM); CHECK_EQ(r.lcdWindow, 0); CHECK(r.power == PowerMode::RUN);
    CHECK_EQ(r.nextChangeLocal, utcOf(2026, 12, 18, 7, 0)); CHECK_EQ(r.nextPowerChangeLocal, 0);
}

TEST(hhmm_helper) {
    char hm[8];
    mm40t_sb_hhmm(utcOf(2026, 12, 18, 7, 0), hm, sizeof hm); CHECK(!strcmp(hm, "07:00"));
    mm40t_sb_hhmm(utcOf(2026, 12, 18, 23, 59), hm, sizeof hm); CHECK(!strcmp(hm, "23:59"));
    mm40t_sb_hhmm(0, hm, sizeof hm); CHECK(!strcmp(hm, ""));
}

static mm40t_lcd_view_t view()
{
    mm40t_lcd_view_t v{};
    v.ip = "192.0.2.40"; v.iface = "ethernet"; v.hostname = "MagicMiner40T"; v.profile = "Power Saving";
    v.freq_mhz = 500; v.volt_mv = 11000; v.board_c = 38.5f; v.target_c = 65; v.fan_pct = 25;
    v.safety_state = MM40T_STATE_OFF; v.resume_min = -1;
    return v;
}

TEST(lcd_standby_screen) {
    char L[MM40T_LCD_LINES][MM40T_LCD_LINE_LEN];
    mm40t_lcd_gauges_t g;
    auto v = view();
    v.standby = 1; v.sd_phase = MM40T_SD_SAFE; v.sd_rail_mv = 120; v.resume_min = 7 * 60;
    mm40t_lcd_format(&v, L, &g);
    CHECK(g.shutdown && g.sd_standby && !g.sd_safe && !g.fault);
    CHECK(!strcmp(L[E_S_TITLE], "STANDBY"));
    CHECK(strstr(L[E_S_SUB], "Scheduled") != nullptr);
    CHECK(strstr(L[E_S_DETAIL], "Resumes at 07:00") != nullptr);
    CHECK(strstr(L[E_S_DETAIL], "fans 25%") != nullptr);
    CHECK(strstr(L[E_S_FOOT], "192.0.2.40") != nullptr);
    CHECK(mm40t_lcd_lines_fit(L));
    // held at boot, clock not set yet
    v.sd_phase = MM40T_SD_NONE; v.standby = 2; v.resume_min = -1;
    mm40t_lcd_format(&v, L, &g);
    CHECK(g.shutdown && g.sd_standby);
    CHECK(strstr(L[E_S_DETAIL], "Waiting for network time") != nullptr);
    CHECK(mm40t_lcd_lines_fit(L));
    // while the shutdown still runs it is the usual (always lit) SHUTTING DOWN screen
    v.standby = 1; v.sd_phase = MM40T_SD_COOLING; v.sd_cool_s = 9;
    mm40t_lcd_format(&v, L, &g);
    CHECK(g.shutdown && !g.sd_standby);
    CHECK(!strcmp(L[E_S_TITLE], "SHUTTING DOWN"));
    // FAULT wins over standby; standby outranks a pinned block screen
    v.sd_phase = MM40T_SD_SAFE; v.block_show = true; v.block_count = 1;
    mm40t_lcd_format(&v, L, &g);
    CHECK(g.sd_standby && !g.block);
    v.safety_state = MM40T_STATE_FAULT; v.last_trip = MM40T_TRIP_PSU_OFF_FAIL;
    mm40t_lcd_format(&v, L, &g);
    CHECK(g.fault && !g.shutdown && !g.sd_standby);
    // a manual SAFE TO UNPLUG is unchanged
    auto m = view(); m.sd_phase = MM40T_SD_SAFE;
    mm40t_lcd_format(&m, L, &g);
    CHECK(g.sd_safe && !g.sd_standby); CHECK(!strcmp(L[E_S_TITLE], "SAFE TO UNPLUG"));
    // no standby, no shutdown: normal pages
    auto n = view(); n.safety_state = MM40T_STATE_RUNNING;
    mm40t_lcd_format(&n, L, &g);
    CHECK(!g.shutdown && !g.sd_standby);
}

TEST(standby_screen_follows_dim_off_and_timeout) {
    // the LCD driver passes "shutdown" = false for the standby screen, so the schedule and the timeout apply
    mm40t_scr_t s{}; int64_t t = 0; const int64_t S = 1000000;
    uint8_t m = 0;
    for (; t <= 10 * S; t += S) m = mm40t_scr_eval(&s, 1, -1, false, false, false, 0, t);
    CHECK_EQ(m, 1);
    for (; t <= 20 * S; t += S) m = mm40t_scr_eval(&s, 2, -1, false, false, false, 0, t);
    CHECK_EQ(m, 2);
    // ... while the SHUTTING DOWN phase before it is still forced on
    mm40t_scr_t q{}; t = 0;
    for (; t <= 5 * S; t += S) m = mm40t_scr_eval(&q, 2, -1, false, true, false, 0, t);
    CHECK_EQ(m, 0); CHECK(q.reason == MM40T_SCR_SHUTDOWN);
    for (; t <= 10 * S; t += S) m = mm40t_scr_eval(&q, 2, -1, false, false, false, 0, t);
    CHECK_EQ(m, 2);
}

int main() { return run_all("standby40t"); }
