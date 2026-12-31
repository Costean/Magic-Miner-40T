#pragma once
/* Costean OS 1.2 runtime for the Bitaxe Gamma 601/602: tuning profiles, safety governor, optional
 * auto-tune, weekly schedules (profile + screen) and the 48 h history kept in flash.
 * ESP-IDF glue around the host-tested logic in tuning / scheduler / rollup / board602. */
#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct GlobalState GlobalState;

typedef struct {
    char profile[12];     /* the profile name in capitals, at most 9 characters ("MANUAL", "ECO", "NIGHT") */
    bool throttled;
    bool scheduled;       /* a schedule window chose the profile */
    int tune_steps;
    char tuner_line[20];  /* "" when auto-tune is off, else "LOCK 575/1100" or "TUNE 550/1150" */
    int lim_chip, lim_vr, lim_power;
    uint8_t screen_mode;  /* 0 normal, 1 dim, 2 off */
} costean_screen_info_t;

void costean_init(GlobalState *gs);      /* after Wi-Fi and the ASIC are up */
void costean_before_restart(void);       /* flush the history to flash (waits up to 1.5 s) */

/* Operating point for the power task. false = no override (Manual: the saved frequency/voltage). */
bool costean_operating_point(float *mhz, uint16_t *mv);

uint8_t costean_screen_mode(void);
/* 40t.2: name of the schedule window that set the current screen mode ("" when none), and the saved time zone id. */
void costean_screen_window_name(char *out, size_t n);
void costean_timezone(char *out, size_t n);
int costean_tz_offset_min(int64_t utc);

/* 40t.3: the standby part of the schedule, refreshed by the Costean task every loop (5 s, at once after a save).
 * Read by the 40T power task without blocking. loaded = false until the saved config was read and evaluated once. */
typedef struct {
    bool loaded;
    bool clock_valid;           /* network time is set */
    bool enabled;               /* "Schedules on" */
    bool standby;               /* enabled, clock valid and a standby window is active now */
    int8_t window;              /* index of that window, -1 none */
    char window_name[20];
    int64_t next_change_local;  /* local epoch seconds of the next standby start/end (0 = none in 8 days) */
    int64_t local_now;          /* local epoch seconds when evaluated (0 = clock not set) */
    /* 40t.5: scheduled mining profile (0 = none, 1 = power_saving, 2 = balanced, 3 = performance, 4 = custom) */
    uint8_t profile;
    int8_t profile_window;      /* index of the window that chose the profile, -1 none */
    char profile_window_name[20];
    int64_t next_profile_change_local; /* local epoch seconds when profile next flips (0 = none in 8 days) */
    uint32_t schedule_gen;      /* incremented every time the schedule is patched; clears manual override */
} costean_power_sched_t;
void costean_power_schedule(costean_power_sched_t *out);
void costean_screen_info(costean_screen_info_t *out);

/* HTTP: GET /api/costean -> {status, config}; GET /api/costean/history; PATCH /api/costean */
cJSON *costean_status_json(void);
cJSON *costean_config_json(void);
cJSON *costean_history_json(void);
/* Validates and applies a config change. NULL on success, else a short error. */
const char *costean_patch_config(const cJSON *body);

#ifdef __cplusplus
}
#endif
