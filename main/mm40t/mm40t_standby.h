// Costean OS - Magic Miner 40T scheduled standby (40t.3). Pure decision logic (no ESP-IDF), header-only, so the host
// tests run the exact code the power task runs once a second.
//
// A schedule window with power "standby" switches the hashboard off for the window and back on at its end:
//   - window start: the power task calls mm40t_request_shutdown(), the same safe shutdown as the dashboard Shut down
//     button (clock down, voltage ramp, PSU output off, off confirmed, cooling, SAFE with the fans at 25 %).
//   - window end:   the same start-up as the dashboard "Start mining" button: a normal restart of the miner.
// Rules:
//   a. A reboot or power cut inside a standby window boots held: the NVS marker (mm40t_stby) says "the last decision
//      was standby", so boot never powers the hashboard (the PSU driver already switched its output off at init) and
//      waits for network time. In the window: the same shutdown entry confirms the rail off and shows standby.
//      Out of the window: the board starts exactly like a normal boot.
//   b. A shutdown by hand (dashboard / API) is never undone by the schedule: MANUAL_OFF until the next restart.
//   c. "Start mining" inside a standby window sets a one-shot NVS flag (mm40t_sbov) and restarts. The boot that reads it
//      mines and the window is overridden until it ends; the flag is erased at that boot, so a later reboot or power
//      cut inside the same window falls back to rule a.
//   d. A FAULT (or a failed shutdown) always wins: the schedule never starts, restarts or shuts down from a fault.
//   e. NO POOL / paused: the standby shutdown works the same from those OFF states, and the restart at the window end
//      brings back the normal boot, which holds the board again if there still is no pool.
//   f. No valid clock: nothing is decided from the schedule. A boot held by rule a stays held (PSU off, fans 25 %)
//      until the clock is valid, at most MM40T_SB_HOLD_MAX_MS; after that it mines normally (the schedule takes over
//      again once the clock is set). A boot without the marker mines normally.
//   g. Overlapping windows: standby wins (scheduler.cpp).
//   h. Schedules off: no window acts; switching them off during standby ends it (restart, mining).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define MM40T_SB_HOLD_MAX_MS (30LL * 60 * 1000)   /* rule f: longest boot hold without network time */

typedef enum {
    MM40T_SB_RUN = 0,       /* mining (or whatever the power task does on its own); the schedule may start standby */
    MM40T_SB_HOLD,          /* boot inside a standby window (marker): hashboard never powered, waiting for the clock */
    MM40T_SB_STANDBY,       /* scheduled standby: the safe shutdown was requested by the schedule */
    MM40T_SB_OVERRIDE,      /* Start mining inside a standby window: mining until that window ends */
    MM40T_SB_MANUAL_OFF,    /* shut down by hand: the schedule never starts it again (until a restart) */
} mm40t_sb_mode_t;

typedef enum {
    MM40T_SB_ACT_NONE = 0,
    MM40T_SB_ACT_SHUTDOWN,  /* call mm40t_request_shutdown() (the dashboard Shut down entry) */
    MM40T_SB_ACT_RESTART,   /* window over: restart the miner like "Start mining" (marker already cleared) */
    MM40T_SB_ACT_RELEASE,   /* boot hold over: start the hashboard like a normal boot */
} mm40t_sb_act_t;

/* shutdown phases as in mm40t_core.h (kept numeric here so the header stays standalone) */
enum { MM40T_SB_SD_NONE = 0, MM40T_SB_SD_SAFE = 5, MM40T_SB_SD_FAILED = 6 };

typedef struct {
    mm40t_sb_mode_t mode;
    bool marker;            /* wanted NVS marker: true = a reboot now must boot held (rule a) */
    bool override_pending;  /* rule c flag read at this boot, not yet matched against the schedule */
    bool hold_timed_out;    /* rule f: the hold ended without network time */
    int64_t hold_since_ms;
} mm40t_sb_t;

typedef struct {
    bool sched_known;       /* schedule loaded and the clock valid */
    bool want_standby;      /* schedules on and a standby window active now */
    bool fault;             /* safety FAULT latched or the shutdown failed */
    int sd_phase;           /* mm40t_sd_phase_t */
    int64_t now_ms;         /* uptime */
    bool adopt_shutdown;    /* 40t.6: true if failover auto-reboot started the in-progress shutdown */
} mm40t_sb_in_t;

/* At boot, from the NVS marker and the one-shot manual-start flag (both read before the hashboard is touched). */
static inline void mm40t_sb_boot(mm40t_sb_t *s, bool marker, bool manual_start, int64_t now_ms)
{
    memset(s, 0, sizeof *s);
    s->marker = marker;
    s->hold_since_ms = now_ms;
    if (manual_start) { s->mode = MM40T_SB_RUN; s->override_pending = true; }
    else s->mode = marker ? MM40T_SB_HOLD : MM40T_SB_RUN;
}

/* true when the boot must keep the hashboard off (rule a). */
static inline bool mm40t_sb_holds_board(const mm40t_sb_t *s) { return s->mode == MM40T_SB_HOLD; }

/* Rule b: a shutdown by hand (also one asked for during scheduled standby) belongs to the user from now on. */
static inline void mm40t_sb_manual_shutdown(mm40t_sb_t *s)
{
    s->mode = MM40T_SB_MANUAL_OFF;
    s->marker = false;
    s->override_pending = false;
}

/* Once a second. Returns what the power task must do now; s->marker says what NVS must hold afterwards. */
static inline mm40t_sb_act_t mm40t_sb_step(mm40t_sb_t *s, const mm40t_sb_in_t *in)
{
    switch (s->mode) {
    case MM40T_SB_HOLD:
        if (in->fault) return MM40T_SB_ACT_NONE;                       /* d: stays off, nothing starts */
        if (!in->sched_known) {                                        /* f: wait for the clock, bounded */
            if (in->now_ms - s->hold_since_ms < MM40T_SB_HOLD_MAX_MS) return MM40T_SB_ACT_NONE;
            s->mode = MM40T_SB_RUN; s->marker = false; s->hold_timed_out = true;
            return MM40T_SB_ACT_RELEASE;
        }
        if (in->want_standby) { s->mode = MM40T_SB_STANDBY; s->marker = true; return MM40T_SB_ACT_SHUTDOWN; }
        s->mode = MM40T_SB_RUN; s->marker = false;                     /* the window ended while it was off */
        return MM40T_SB_ACT_RELEASE;
    case MM40T_SB_RUN:
        if (!in->sched_known) return MM40T_SB_ACT_NONE;                /* f */
        if (s->override_pending) {                                     /* c: first look at the schedule after Start */
            s->override_pending = false;
            if (in->want_standby) { s->mode = MM40T_SB_OVERRIDE; s->marker = true; return MM40T_SB_ACT_NONE; }
        }
        if (s->marker && !in->want_standby) s->marker = false;
        if (!in->want_standby || in->fault) return MM40T_SB_ACT_NONE;   /* d */
        if (in->sd_phase != MM40T_SB_SD_NONE) {
            /* 40t.6: adopt an in-progress failover auto-reboot shutdown so standby owns it and restarts at window end */
            if (in->adopt_shutdown && in->sd_phase != MM40T_SB_SD_FAILED) {
                s->mode = MM40T_SB_STANDBY; s->marker = true;
                return MM40T_SB_ACT_NONE;
            }
            return MM40T_SB_ACT_NONE; /* another shutdown that is not ours is under way */
        }
        s->mode = MM40T_SB_STANDBY; s->marker = true;
        return MM40T_SB_ACT_SHUTDOWN;
    case MM40T_SB_OVERRIDE:
        if (in->sched_known && !in->want_standby) { s->mode = MM40T_SB_RUN; s->marker = false; }
        return MM40T_SB_ACT_NONE;
    case MM40T_SB_STANDBY:
        if (!in->sched_known || in->want_standby) return MM40T_SB_ACT_NONE;
        if (in->fault || in->sd_phase == MM40T_SB_SD_FAILED) return MM40T_SB_ACT_NONE;   /* d: never restart from a fault */
        if (in->sd_phase != MM40T_SB_SD_SAFE) return MM40T_SB_ACT_NONE;  /* still ramping / cooling: finish first */
        s->mode = MM40T_SB_RUN; s->marker = false;
        return MM40T_SB_ACT_RESTART;
    case MM40T_SB_MANUAL_OFF:
    default:
        return MM40T_SB_ACT_NONE;
    }
}

static inline const char *mm40t_sb_mode_key(mm40t_sb_mode_t m)
{
    switch (m) {
    case MM40T_SB_HOLD: return "hold";
    case MM40T_SB_STANDBY: return "standby";
    case MM40T_SB_OVERRIDE: return "override";
    case MM40T_SB_MANUAL_OFF: return "manual_off";
    default: return "run";
    }
}

/* "HH:MM" of a local epoch time (seconds); "" for 0. */
static inline void mm40t_sb_hhmm(int64_t local_s, char *out, int n)
{
    if (!out || n < 6) return;
    out[0] = 0;
    if (local_s <= 0) return;
    int m = (int) ((local_s % 86400) / 60);
    out[0] = (char) ('0' + m / 600); out[1] = (char) ('0' + (m / 60) % 10); out[2] = ':';
    out[3] = (char) ('0' + (m % 60) / 10); out[4] = (char) ('0' + m % 10); out[5] = 0;
}
