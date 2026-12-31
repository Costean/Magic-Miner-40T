// Costean OS - Magic Miner 40T scheduled performance profiles + saved Custom profile (40t.5).
// Pure C logic, no ESP-IDF: unit tested on the host (test/costean/test_mm40t_sched_profile.cpp).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "mm40t_core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Saved Custom profile, stored separately from the active baseline frequency/voltage in NVS.
 * Switching to Power Saving, Balanced, or Performance keeps these values intact so schedules
 * (and re-selecting Custom on Power & Tuning) can use them. */
typedef struct {
    bool saved;
    float freq_mhz;
    uint16_t volt_mv;
} mm40t_custom_profile_t;

/* Profile codes carried in costean_power_sched_t.profile (0 = none, 1..4 = MM40T_PROFILE_* + 1). */
#define MM40T_SP_CODE_NONE         0u
#define MM40T_SP_CODE_POWER_SAVING 1u
#define MM40T_SP_CODE_BALANCED     2u
#define MM40T_SP_CODE_PERFORMANCE  3u
#define MM40T_SP_CODE_CUSTOM       4u

typedef enum {
    MM40T_SP_BASELINE = 0,     /* running the user's saved baseline profile/settings */
    MM40T_SP_SCHEDULED = 1,    /* a schedule window's profile is actively applied */
    MM40T_SP_OVERRIDE = 2,     /* user manually changed tuning during this window: holds until window ends/changes */
    MM40T_SP_STANDBY = 3,      /* standby is active and wins over any profile window (hashboard off) */
    MM40T_SP_THERMAL_HOLD = 4, /* overheat -25 MHz step-down during this scheduled window: holds until window ends */
} mm40t_sp_mode_t;

typedef struct {
    bool sched_loaded;
    bool clock_valid;
    bool sched_enabled;
    bool standby_active;       /* standby mode, boot-hold, or active standby window -> standby wins */
    uint8_t sched_profile;     /* 0 = none, 1..4 = MM40T_SP_CODE_* */
    int8_t sched_window;       /* index of active profile window, -1 if none */
    uint32_t sched_gen;        /* bumped whenever schedule config is saved -> clears manual override */
    float baseline_freq;       /* user's saved NVS frequency */
    uint16_t baseline_mv;      /* user's saved NVS voltage */
    mm40t_custom_profile_t custom;
} mm40t_sp_in_t;

typedef struct {
    mm40t_sp_mode_t mode;
    bool override_active;
    bool thermal_hold;
    int8_t override_window;
    uint8_t override_profile;
    uint32_t last_sched_gen;
    mm40t_profile_t effective_profile;
    float effective_freq;
    uint16_t effective_mv;
    int8_t active_window;      /* -1 when no scheduled profile window is active */
    uint8_t scheduled_profile; /* 0 when none, else 1..4 */
} mm40t_sp_state_t;

static inline const char *mm40t_sp_mode_key(mm40t_sp_mode_t m)
{
    switch (m) {
    case MM40T_SP_SCHEDULED: return "scheduled";
    case MM40T_SP_OVERRIDE: return "override";
    case MM40T_SP_STANDBY: return "standby";
    case MM40T_SP_THERMAL_HOLD: return "thermal_hold";
    default: return "baseline";
    }
}

static inline const char *mm40t_sp_code_key(uint8_t code)
{
    switch (code) {
    case MM40T_SP_CODE_POWER_SAVING: return "power_saving";
    case MM40T_SP_CODE_BALANCED: return "balanced";
    case MM40T_SP_CODE_PERFORMANCE: return "performance";
    case MM40T_SP_CODE_CUSTOM: return "custom";
    default: return "none";
    }
}

static inline void mm40t_sp_init(mm40t_sp_state_t *s, float baseline_freq, uint16_t baseline_mv)
{
    s->mode = MM40T_SP_BASELINE;
    s->override_active = false;
    s->thermal_hold = false;
    s->override_window = -1;
    s->override_profile = MM40T_SP_CODE_NONE;
    s->last_sched_gen = 0;
    s->effective_freq = mm40t_clamp_freq(baseline_freq);
    s->effective_mv = mm40t_clamp_volt_mv(baseline_mv);
    s->effective_profile = mm40t_profile_match(s->effective_freq, s->effective_mv);
    s->active_window = -1;
    s->scheduled_profile = MM40T_SP_CODE_NONE;
}

/* Resolve a profile code (1..4) into clamped freq/mv. Returns false if code is NONE/invalid or Custom is not saved. */
static inline bool mm40t_sp_resolve_profile(uint8_t code, const mm40t_custom_profile_t *custom,
                                            float *freq_out, uint16_t *mv_out)
{
    if (code >= MM40T_SP_CODE_POWER_SAVING && code <= MM40T_SP_CODE_PERFORMANCE) {
        const mm40t_profile_info_t *pi = mm40t_profile_info((mm40t_profile_t)(code - 1));
        if (!pi) return false;
        *freq_out = mm40t_clamp_freq(pi->freq_mhz);
        *mv_out = mm40t_clamp_volt_mv(pi->volt_mv);
        return true;
    }
    if (code == MM40T_SP_CODE_CUSTOM) {
        if (!custom || !custom->saved) return false;
        *freq_out = mm40t_clamp_freq(custom->freq_mhz);
        *mv_out = mm40t_clamp_volt_mv(custom->volt_mv);
        return true;
    }
    return false;
}

/* Evaluate one step. Never modifies baseline NVS. Safe with invalid clock (stays on baseline). */
static inline void mm40t_sp_step(mm40t_sp_state_t *s, const mm40t_sp_in_t *in)
{
    float bf = mm40t_clamp_freq(in->baseline_freq);
    uint16_t bmv = mm40t_clamp_volt_mv(in->baseline_mv);
    mm40t_profile_t bp = mm40t_profile_match(bf, bmv);

    /* A newly saved schedule clears any manual override or thermal hold so the new schedule takes effect at once. */
    if (in->sched_gen != s->last_sched_gen) {
        s->override_active = false;
        s->thermal_hold = false;
        s->override_window = -1;
        s->override_profile = MM40T_SP_CODE_NONE;
        s->last_sched_gen = in->sched_gen;
    }

    bool want_sched = in->sched_loaded && in->clock_valid && in->sched_enabled
                   && in->sched_profile >= MM40T_SP_CODE_POWER_SAVING
                   && in->sched_profile <= MM40T_SP_CODE_CUSTOM;

    /* Clear override / thermal hold once the overridden window ends or transitions to another window/profile. */
    if (!want_sched || in->sched_window != s->override_window || in->sched_profile != s->override_profile) {
        s->override_active = false;
        s->thermal_hold = false;
        s->override_window = -1;
        s->override_profile = MM40T_SP_CODE_NONE;
    }

    s->scheduled_profile = want_sched ? in->sched_profile : MM40T_SP_CODE_NONE;
    s->active_window = want_sched ? in->sched_window : -1;

    /* Standby always wins over a profile window because the hashboard is off. */
    if (in->standby_active) {
        s->mode = MM40T_SP_STANDBY;
        s->effective_freq = bf;
        s->effective_mv = bmv;
        s->effective_profile = bp;
        return;
    }

    if (want_sched) {
        if (s->override_active) {
            s->mode = MM40T_SP_OVERRIDE;
            s->effective_freq = bf;
            s->effective_mv = bmv;
            s->effective_profile = bp;
            return;
        }
        if (s->thermal_hold) {
            s->mode = MM40T_SP_THERMAL_HOLD;
            return; /* keep the stepped-down freq/mv until the window ends */
        }
        float tf = bf;
        uint16_t tmv = bmv;
        if (mm40t_sp_resolve_profile(in->sched_profile, &in->custom, &tf, &tmv)) {
            s->mode = MM40T_SP_SCHEDULED;
            s->effective_profile = (mm40t_profile_t)(in->sched_profile - 1);
            s->effective_freq = tf;
            s->effective_mv = tmv;
            return;
        }
        /* Custom profile not saved: fall back safely to baseline. */
    }

    s->mode = MM40T_SP_BASELINE;
    s->effective_freq = bf;
    s->effective_mv = bmv;
    s->effective_profile = bp;
}

/* Called when the user saves a manual profile/frequency/voltage change on Power & Tuning.
 * If a scheduled profile window is currently active, hold the user's manual choice until that window ends. */
static inline void mm40t_sp_note_manual_change(mm40t_sp_state_t *s)
{
    if (s->scheduled_profile != MM40T_SP_CODE_NONE && s->active_window >= 0) {
        s->override_active = true;
        s->thermal_hold = false;
        s->override_window = s->active_window;
        s->override_profile = s->scheduled_profile;
    }
}

/* Called when an overheat trip steps frequency down by 25 MHz.
 * If a scheduled profile was running, hold the stepped-down frequency for the rest of this window and return true
 * so the caller does NOT overwrite the user's baseline NVS frequency. */
static inline bool mm40t_sp_note_thermal_stepdown(mm40t_sp_state_t *s, float stepped_freq, uint16_t mv)
{
    if ((s->mode == MM40T_SP_SCHEDULED || s->mode == MM40T_SP_THERMAL_HOLD)
        && s->scheduled_profile != MM40T_SP_CODE_NONE && s->active_window >= 0) {
        s->thermal_hold = true;
        s->override_window = s->active_window;
        s->override_profile = s->scheduled_profile;
        s->effective_freq = mm40t_clamp_freq(stepped_freq);
        s->effective_mv = mm40t_clamp_volt_mv(mv);
        s->effective_profile = mm40t_profile_match(s->effective_freq, s->effective_mv);
        s->mode = MM40T_SP_THERMAL_HOLD;
        return true;
    }
    return false;
}

#ifdef __cplusplus
}
#endif
