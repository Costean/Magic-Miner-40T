// Host unit tests for 40t.5 scheduled performance profiles + saved Custom profile.
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "mm40t_core.h"
#include "mm40t_sched_profile.h"
#include "../costean/scheduler.h"

using namespace costean;

static int checks = 0;
#define CHK(cond) do { checks++; if (!(cond)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #cond); return 1; } } while (0)
#define FEQ(a, b) (fabsf((a) - (b)) < 1e-3f)

static int64_t utcOf(int hour, int min)
{
    // 2026-12-21 (Monday) in UTC (zone UTC+0) -> unix epoch
    // 2026-12-21 00:00:00 UTC = 1797811200
    return 1797811200LL + hour * 3600LL + min * 60LL;
}

static uint8_t profCode(Profile p)
{
    switch (p) {
    case Profile::ECO: return MM40T_SP_CODE_POWER_SAVING;
    case Profile::STOCK: return MM40T_SP_CODE_BALANCED;
    case Profile::TURBO: return MM40T_SP_CODE_PERFORMANCE;
    case Profile::CUSTOM: return MM40T_SP_CODE_CUSTOM;
    default: return MM40T_SP_CODE_NONE;
    }
}

int main()
{
    const Zone *utcZ = zoneById("UTC");
    CHK(utcZ != nullptr);

    // 1. Overnight Power Saving 22:00-07:00 returning to Balanced (600 / 11500)
    {
        Schedule sch;
        sch.enabled = true;
        sch.count = 1;
        Window &w = sch.windows[0];
        w.enabled = true; w.days = 0x7f; w.start = 22 * 60; w.end = 7 * 60;
        w.profile = Profile::ECO; w.lcd = LcdMode::NORMAL; w.power = PowerMode::RUN;
        strcpy(w.name, "Night PS");
        CHK(Schedule::validate(w) == nullptr);

        mm40t_sp_state_t st;
        mm40t_sp_init(&st, 600.0f, 11500);

        // 21:59 -> outside window -> Balanced baseline
        ScheduleResult r = sch.evaluate(utcOf(21, 59), *utcZ);
        CHK(r.clockValid && r.profile == Profile::NONE && r.profileWindow == -1);
        CHK(r.nextProfileChangeLocal == utcOf(22, 0));

        mm40t_sp_in_t in{};
        in.sched_loaded = true; in.clock_valid = true; in.sched_enabled = true;
        in.sched_profile = profCode(r.profile); in.sched_window = (int8_t) r.profileWindow;
        in.baseline_freq = 600.0f; in.baseline_mv = 11500;
        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_BASELINE);
        CHK(FEQ(st.effective_freq, 600.0f) && st.effective_mv == 11500);
        CHK(st.effective_profile == MM40T_PROFILE_BALANCED);

        // 22:00 -> inside window -> Power Saving (500 / 11000)
        r = sch.evaluate(utcOf(22, 0), *utcZ);
        CHK(r.profile == Profile::ECO && r.profileWindow == 0);
        CHK(r.nextProfileChangeLocal == utcOf(31, 0)); // next day 07:00
        in.sched_profile = profCode(r.profile); in.sched_window = (int8_t) r.profileWindow;
        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_SCHEDULED);
        CHK(FEQ(st.effective_freq, 500.0f) && st.effective_mv == 11000);
        CHK(st.effective_profile == MM40T_PROFILE_POWER_SAVING);

        // 02:30 next day -> still Power Saving
        r = sch.evaluate(utcOf(26, 30), *utcZ);
        CHK(r.profile == Profile::ECO && r.profileWindow == 0);
        in.sched_profile = profCode(r.profile); in.sched_window = (int8_t) r.profileWindow;
        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_SCHEDULED && FEQ(st.effective_freq, 500.0f) && st.effective_mv == 11000);

        // 07:00 next day -> window ends -> returns to Balanced baseline (baseline never overwritten)
        r = sch.evaluate(utcOf(31, 0), *utcZ);
        CHK(r.profile == Profile::NONE && r.profileWindow == -1);
        in.sched_profile = profCode(r.profile); in.sched_window = (int8_t) r.profileWindow;
        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_BASELINE);
        CHK(FEQ(st.effective_freq, 600.0f) && st.effective_mv == 11500);
        CHK(st.effective_profile == MM40T_PROFILE_BALANCED);
    }

    // 2. Saved Custom profile in a schedule + live edit while active + unsaved fallback
    {
        mm40t_sp_state_t st;
        mm40t_sp_init(&st, 600.0f, 11500);
        mm40t_sp_in_t in{};
        in.sched_loaded = true; in.clock_valid = true; in.sched_enabled = true;
        in.sched_profile = MM40T_SP_CODE_CUSTOM; in.sched_window = 0;
        in.baseline_freq = 600.0f; in.baseline_mv = 11500;
        in.custom.saved = false;

        // Unsaved custom falls back safely to baseline
        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_BASELINE && FEQ(st.effective_freq, 600.0f) && st.effective_mv == 11500);

        // Saved custom (550 MHz / 11200 mV) applies
        in.custom.saved = true; in.custom.freq_mhz = 550.0f; in.custom.volt_mv = 11200;
        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_SCHEDULED && st.effective_profile == MM40T_PROFILE_CUSTOM);
        CHK(FEQ(st.effective_freq, 550.0f) && st.effective_mv == 11200);

        // Editing saved custom while window is active immediately applies new values
        in.custom.freq_mhz = 575.0f; in.custom.volt_mv = 11300;
        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_SCHEDULED && FEQ(st.effective_freq, 575.0f) && st.effective_mv == 11300);

        // Defence-in-depth clamp on corrupt custom values
        in.custom.freq_mhz = 999.0f; in.custom.volt_mv = 15000;
        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_SCHEDULED && FEQ(st.effective_freq, MM40T_FREQ_MAX_MHZ) && st.effective_mv == MM40T_VOLT_MAX_MV);
    }

    // 3. Invalid clock & reboot during a window
    {
        mm40t_sp_state_t st;
        mm40t_sp_init(&st, 600.0f, 11500);
        mm40t_sp_in_t in{};
        in.sched_loaded = true; in.clock_valid = false; in.sched_enabled = true;
        in.sched_profile = MM40T_SP_CODE_POWER_SAVING; in.sched_window = 0;
        in.baseline_freq = 600.0f; in.baseline_mv = 11500;

        // Invalid clock -> stays on baseline
        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_BASELINE && FEQ(st.effective_freq, 600.0f) && st.effective_mv == 11500);

        // Clock syncs during window -> immediately switches to Power Saving
        in.clock_valid = true;
        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_SCHEDULED && FEQ(st.effective_freq, 500.0f) && st.effective_mv == 11000);
    }

    // 4. Manual change during a window -> override until window ends, changes, or schedule is edited
    {
        mm40t_sp_state_t st;
        mm40t_sp_init(&st, 600.0f, 11500);
        mm40t_sp_in_t in{};
        in.sched_loaded = true; in.clock_valid = true; in.sched_enabled = true;
        in.sched_profile = MM40T_SP_CODE_POWER_SAVING; in.sched_window = 0; in.sched_gen = 1;
        in.baseline_freq = 600.0f; in.baseline_mv = 11500;

        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_SCHEDULED && FEQ(st.effective_freq, 500.0f));

        // User manually selects Performance (675 / 11500) during the Power Saving window
        in.baseline_freq = 675.0f; in.baseline_mv = 11500;
        mm40t_sp_note_manual_change(&st);
        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_OVERRIDE && FEQ(st.effective_freq, 675.0f) && st.effective_mv == 11500);

        // Stays overridden on subsequent ticks in the same window
        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_OVERRIDE && FEQ(st.effective_freq, 675.0f));

        // Window ends -> override clears, stays on user's new baseline (Performance)
        in.sched_profile = MM40T_SP_CODE_NONE; in.sched_window = -1;
        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_BASELINE && !st.override_active && FEQ(st.effective_freq, 675.0f));

        // Next night window starts -> Power Saving applies again!
        in.sched_profile = MM40T_SP_CODE_POWER_SAVING; in.sched_window = 0;
        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_SCHEDULED && FEQ(st.effective_freq, 500.0f));

        // Override again, then user edits & saves the schedule (sched_gen bumps) -> override clears immediately
        mm40t_sp_note_manual_change(&st);
        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_OVERRIDE);
        in.sched_gen = 2;
        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_SCHEDULED && FEQ(st.effective_freq, 500.0f));
    }

    // 5. Overlap with standby -> standby wins; after standby ends, active profile applies
    {
        Schedule sch;
        sch.enabled = true;
        sch.count = 2;
        // Window 0: Power Saving 22:00-07:00
        sch.windows[0].enabled = true; sch.windows[0].days = 0x7f; sch.windows[0].start = 22 * 60; sch.windows[0].end = 7 * 60;
        sch.windows[0].profile = Profile::ECO; sch.windows[0].lcd = LcdMode::DIM; sch.windows[0].power = PowerMode::RUN;
        // Window 1: Standby 01:00-05:00
        sch.windows[1].enabled = true; sch.windows[1].days = 0x7f; sch.windows[1].start = 1 * 60; sch.windows[1].end = 5 * 60;
        sch.windows[1].profile = Profile::NONE; sch.windows[1].lcd = LcdMode::OFF; sch.windows[1].power = PowerMode::STANDBY;

        mm40t_sp_state_t st;
        mm40t_sp_init(&st, 600.0f, 11500);

        // At 02:00: both Power Saving and Standby active -> standby wins
        ScheduleResult r = sch.evaluate(utcOf(2, 0), *utcZ);
        CHK(r.power == PowerMode::STANDBY && r.profile == Profile::ECO);
        mm40t_sp_in_t in{};
        in.sched_loaded = true; in.clock_valid = true; in.sched_enabled = true;
        in.standby_active = (r.power == PowerMode::STANDBY);
        in.sched_profile = profCode(r.profile); in.sched_window = (int8_t) r.profileWindow;
        in.baseline_freq = 600.0f; in.baseline_mv = 11500;
        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_STANDBY);

        // At 05:00: standby ends, Power Saving window still active until 07:00 -> Power Saving applies
        r = sch.evaluate(utcOf(5, 0), *utcZ);
        CHK(r.power == PowerMode::RUN && r.profile == Profile::ECO);
        in.standby_active = false;
        in.sched_profile = profCode(r.profile); in.sched_window = (int8_t) r.profileWindow;
        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_SCHEDULED && FEQ(st.effective_freq, 500.0f) && st.effective_mv == 11000);

        // At 07:00: Power Saving ends -> Balanced baseline
        r = sch.evaluate(utcOf(7, 0), *utcZ);
        CHK(r.power == PowerMode::RUN && r.profile == Profile::NONE);
        in.sched_profile = profCode(r.profile); in.sched_window = (int8_t) r.profileWindow;
        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_BASELINE && FEQ(st.effective_freq, 600.0f) && st.effective_mv == 11500);
    }

    // 6. Overheat step-down during scheduled Performance window protects baseline NVS
    {
        mm40t_sp_state_t st;
        mm40t_sp_init(&st, 600.0f, 11500);
        mm40t_sp_in_t in{};
        in.sched_loaded = true; in.clock_valid = true; in.sched_enabled = true;
        in.sched_profile = MM40T_SP_CODE_PERFORMANCE; in.sched_window = 0;
        in.baseline_freq = 600.0f; in.baseline_mv = 11500;

        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_SCHEDULED && FEQ(st.effective_freq, 675.0f));

        // Thermal trip steps down to 650 MHz -> returns true (don't touch baseline NVS) and holds 650 MHz
        CHK(mm40t_sp_note_thermal_stepdown(&st, 650.0f, 11500) == true);
        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_THERMAL_HOLD && FEQ(st.effective_freq, 650.0f));

        // Window ends -> clears thermal hold and returns to 600 MHz baseline
        in.sched_profile = MM40T_SP_CODE_NONE; in.sched_window = -1;
        mm40t_sp_step(&st, &in);
        CHK(st.mode == MM40T_SP_BASELINE && !st.thermal_hold && FEQ(st.effective_freq, 600.0f));

        // Thermal trip while on baseline returns false (normal baseline step-down)
        CHK(mm40t_sp_note_thermal_stepdown(&st, 575.0f, 11500) == false);
    }

    // 7. Overlapping profile windows: lowest-power profile wins (Power Saving < Balanced < Custom < Performance)
    {
        Schedule sch;
        sch.enabled = true;
        sch.count = 2;
        sch.windows[0].enabled = true; sch.windows[0].days = 0x7f; sch.windows[0].start = 8 * 60; sch.windows[0].end = 20 * 60;
        sch.windows[0].profile = Profile::TURBO; sch.windows[0].lcd = LcdMode::NORMAL; sch.windows[0].power = PowerMode::RUN;
        sch.windows[1].enabled = true; sch.windows[1].days = 0x7f; sch.windows[1].start = 12 * 60; sch.windows[1].end = 15 * 60;
        sch.windows[1].profile = Profile::ECO; sch.windows[1].lcd = LcdMode::NORMAL; sch.windows[1].power = PowerMode::RUN;

        ScheduleResult r = sch.evaluate(utcOf(13, 0), *utcZ);
        CHK(r.profile == Profile::ECO && r.profileWindow == 1);
        CHK(r.nextProfileChangeLocal == utcOf(15, 0));
    }

    printf("mm40t_sched_profile: %d checks, 0 failed\n", checks);
    return 0;
}
