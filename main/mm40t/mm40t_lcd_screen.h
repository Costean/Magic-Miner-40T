// Costean OS - Magic Miner 40T front LCD: decides the screen mode (0 normal, 1 dim, 2 backlight off) from the
// night schedule, the screen timeout and the always-lit override screens. Pure (no ESP-IDF), header-only, so the
// host tests run the exact code the LCD task uses once a second.
//
// 40t.2 screen timeout: the 40T has no user button and no touch, so there is no "inactivity" to measure and no way
// to wake the glass by hand on the miner. The timeout therefore counts from a fixed set of wake moments:
//   - the LCD coming up at boot,
//   - a schedule change (a window starts or ends, or the schedule is switched on/off: the screen then follows the
//     schedule again for the timeout period),
//   - the end of an always-lit screen (FAULT / COOLING cleared, BLOCK FOUND dismissed or test over, shutdown screen gone),
//   - a screen setting saved from the web UI (timeout, schedule or time zone, rotation, colours),
//   - "Wake screen now" from the web UI.
// After <timeout> minutes without a wake moment the backlight goes off. "Off" (never) = timeout <= 0.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    MM40T_SCR_FAULT = 0,      /* FAULT or COOLING page (overheat / safety trip) */
    MM40T_SCR_SHUTDOWN,       /* SHUTTING DOWN / SAFE TO UNPLUG */
    MM40T_SCR_BLOCK,          /* BLOCK FOUND (real block pinned until dismissed, or TEST) */
    MM40T_SCR_TIMEOUT,        /* screen timeout expired */
    MM40T_SCR_SCHEDULE,       /* a schedule window dims or switches off the screen */
    MM40T_SCR_NORMAL,
} mm40t_scr_reason_t;

typedef struct {
    bool started;
    int64_t wake_us;          /* last wake moment */
    uint8_t last_sched;       /* schedule mode at the last evaluation */
    bool last_override;       /* an always-lit screen was up at the last evaluation */
    uint32_t seen_wake;       /* last wake request counter seen */
    uint8_t mode;             /* result of the last evaluation */
    mm40t_scr_reason_t reason;
} mm40t_scr_t;

static inline const char *mm40t_scr_reason_key(mm40t_scr_reason_t r)
{
    switch (r) {
    case MM40T_SCR_FAULT: return "fault";
    case MM40T_SCR_SHUTDOWN: return "shutdown";
    case MM40T_SCR_BLOCK: return "block";
    case MM40T_SCR_TIMEOUT: return "timeout";
    case MM40T_SCR_SCHEDULE: return "schedule";
    default: return "normal";
    }
}

/* Minutes; <= 0 means never. Anything above 24 h is treated as 24 h. */
static inline int64_t mm40t_scr_timeout_us(int32_t minutes)
{
    if (minutes <= 0) return 0;
    if (minutes > 1440) minutes = 1440;
    return (int64_t) minutes * 60 * 1000000;
}

/* Seconds until the timeout turns the screen off, or -1 when the timeout is off (never). */
static inline int32_t mm40t_scr_timeout_left_s(const mm40t_scr_t *s, int32_t timeout_min, int64_t now_us)
{
    int64_t t = mm40t_scr_timeout_us(timeout_min);
    if (!t || !s->started) return -1;
    int64_t left = s->wake_us + t - now_us;
    return left <= 0 ? 0 : (int32_t) ((left + 999999) / 1000000);
}

/* Evaluate once per LCD refresh.
 * sched_mode: Costean schedule screen mode (0 normal, 1 dim, 2 off), 0 when schedules are off.
 * timeout_min: displayTimeout in minutes, <= 0 = never.
 * fault / shutdown / block: the always-lit screens as actually on the glass.
 * wake_req: counter bumped by the web UI (wake now, screen settings saved); a change wakes the screen. */
static inline uint8_t mm40t_scr_eval(mm40t_scr_t *s, uint8_t sched_mode, int32_t timeout_min, bool fault, bool shutdown,
                                     bool block, uint32_t wake_req, int64_t now_us)
{
    if (sched_mode > 2) sched_mode = 2;
    const bool override = fault || shutdown || block;
    if (!s->started) {
        s->started = true;
        s->wake_us = now_us;
        s->last_sched = sched_mode;
        s->seen_wake = wake_req;
    }
    if (sched_mode != s->last_sched) { s->last_sched = sched_mode; s->wake_us = now_us; }
    if (s->last_override && !override) s->wake_us = now_us;          /* an always-lit screen just ended */
    s->last_override = override;
    if (wake_req != s->seen_wake) { s->seen_wake = wake_req; s->wake_us = now_us; }
    if (now_us < s->wake_us) s->wake_us = now_us;

    if (override) {
        s->mode = 0;
        s->reason = fault ? MM40T_SCR_FAULT : shutdown ? MM40T_SCR_SHUTDOWN : MM40T_SCR_BLOCK;
        return 0;
    }
    const int64_t t = mm40t_scr_timeout_us(timeout_min);
    const bool timed_out = t && now_us - s->wake_us >= t;
    /* darkest wins: an expired timeout (off) beats a scheduled dim */
    if (timed_out && sched_mode < 2) { s->mode = 2; s->reason = MM40T_SCR_TIMEOUT; return 2; }
    s->mode = sched_mode;
    s->reason = sched_mode ? MM40T_SCR_SCHEDULE : MM40T_SCR_NORMAL;
    return sched_mode;
}
