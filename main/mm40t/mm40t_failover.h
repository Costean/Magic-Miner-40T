// Costean OS - Magic Miner 40T failover auto-reboot (40t.4). Pure decision logic (no ESP-IDF), header-only, so host
// tests run the exact state machine the power task runs once a second.
//
// When the miner stays continuously on the fallback pool for >= reboot_min minutes (default 30, 0 = Off):
//   1. Start a lightweight, non-blocking TCP reachability probe to the primary pool host:port (3 s timeout).
//   2. If the primary pool is reachable: request the proven 40T safe shutdown (mm40t_request_shutdown: clock down,
//      voltage ramp, PSU off, off confirmed, cooling -> SAFE), then perform a clean restart (costean_before_restart +
//      NVS flush + boot_guard_restart_requested + esp_restart).
//   3. If the primary pool is NOT reachable: do NOT reboot (avoid boot loops while primary is genuinely down). Back
//      off for MM40T_FO_REPROBE_S (5 min) and re-probe until the primary pool returns.
// Safety guards:
//   - Never acts during scheduled standby, manual shutdown, FAULT / failed shutdown, or Pool Split.
//   - Never acts when the user explicitly selected the fallback pool (use_fallback_stratum).
//   - Never acts within the first MM40T_FO_MIN_UPTIME_S (5 min) of uptime.
//   - Resets immediately if the miner returns to the primary pool or any guard triggers.
//   - Cancels a pending restart if a manual shutdown, FAULT, or standby window occurs while cooling.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define MM40T_FO_DEFAULT_MIN       30
#define MM40T_FO_MIN_MIN           5
#define MM40T_FO_MAX_MIN           1440
#define MM40T_FO_REPROBE_S         300    /* 5 min backoff when primary pool is unreachable */
#define MM40T_FO_MIN_UPTIME_S      300    /* never trigger within the first 5 min of uptime */
#define MM40T_FO_PROBE_TIMEOUT_MS  3000   /* lightweight TCP probe timeout */

typedef enum {
    MM40T_FO_IDLE = 0,           /* disabled, on primary, or guarded */
    MM40T_FO_TRACKING,           /* continuously on fallback, counting toward reboot_min */
    MM40T_FO_PROBING,            /* async TCP reachability probe in flight */
    MM40T_FO_WAIT_RETRY,         /* primary unreachable; waiting MM40T_FO_REPROBE_S before next probe */
    MM40T_FO_SHUTTING_DOWN,      /* safe shutdown requested; waiting for SAFE to clean-restart */
} mm40t_fo_state_t;

typedef enum {
    MM40T_FO_ACT_NONE = 0,
    MM40T_FO_ACT_PROBE,          /* start async TCP probe to primary host:port */
    MM40T_FO_ACT_SHUTDOWN,       /* call mm40t_request_shutdown() */
    MM40T_FO_ACT_RESTART,        /* SAFE reached: flush & clean esp_restart() */
} mm40t_fo_act_t;

typedef struct {
    mm40t_fo_state_t state;
    int64_t fallback_since_s;
    uint32_t on_fallback_s;
    int64_t last_probe_s;
    int64_t next_probe_at_s;
    uint32_t probe_failed_count;
    bool last_probe_ok;
} mm40t_fo_t;

typedef struct {
    uint16_t reboot_min;         /* 0 = Off, else MM40T_FO_MIN_MIN..MM40T_FO_MAX_MIN */
    bool on_fallback;            /* SYSTEM_MODULE.is_using_fallback */
    bool user_chose_fallback;    /* SYSTEM_MODULE.use_fallback_stratum */
    bool pool_split;             /* pool_split_is_enabled() || pool_split_is_active() */
    bool primary_configured;     /* primary pool has non-empty host and port > 0 */
    bool fault;                  /* safety FAULT or shutdown FAILED */
    bool standby_active;         /* scheduled standby active or boot-held */
    bool manual_shutdown;        /* user clicked Shut down (MM40T_SB_MANUAL_OFF) */
    bool other_shutdown;         /* another shutdown already running (not ours) */
    bool sd_safe;                /* s_sd_phase == MM40T_SD_SAFE */
    bool mining_connected;       /* !pools_unavailable && !mining_paused && net_is_connected */
    int64_t now_s;               /* monotonic uptime in seconds */
    bool probe_done;             /* async probe finished for current generation */
    bool probe_ok;               /* async probe succeeded (TCP connect OK) */
} mm40t_fo_in_t;

static inline bool mm40t_fo_valid_min(int m)
{
    return m == 0 || (m >= MM40T_FO_MIN_MIN && m <= MM40T_FO_MAX_MIN);
}

static inline void mm40t_fo_init(mm40t_fo_t *s)
{
    memset(s, 0, sizeof *s);
}

static inline void mm40t_fo_reset(mm40t_fo_t *s)
{
    s->state = MM40T_FO_IDLE;
    s->fallback_since_s = 0;
    s->on_fallback_s = 0;
    s->next_probe_at_s = 0;
    s->probe_failed_count = 0;
    s->last_probe_ok = false;
}

static inline mm40t_fo_act_t mm40t_fo_step(mm40t_fo_t *s, const mm40t_fo_in_t *in)
{
    if (in->fault || in->manual_shutdown) {
        mm40t_fo_reset(s);
        return MM40T_FO_ACT_NONE;
    }

    if (s->state == MM40T_FO_SHUTTING_DOWN) {
        if (in->standby_active) {
            mm40t_fo_reset(s);
            return MM40T_FO_ACT_NONE;
        }
        return in->sd_safe ? MM40T_FO_ACT_RESTART : MM40T_FO_ACT_NONE;
    }

    bool eligible = in->reboot_min >= MM40T_FO_MIN_MIN
                 && in->reboot_min <= MM40T_FO_MAX_MIN
                 && in->on_fallback
                 && !in->user_chose_fallback
                 && !in->pool_split
                 && in->primary_configured
                 && !in->standby_active
                 && !in->other_shutdown
                 && in->mining_connected;

    if (!eligible) {
        mm40t_fo_reset(s);
        return MM40T_FO_ACT_NONE;
    }

    if (s->state == MM40T_FO_IDLE) {
        s->state = MM40T_FO_TRACKING;
        s->fallback_since_s = in->now_s;
        s->on_fallback_s = 0;
        s->next_probe_at_s = 0;
        s->probe_failed_count = 0;
        s->last_probe_ok = false;
    }

    s->on_fallback_s = in->now_s >= s->fallback_since_s
                     ? (uint32_t) (in->now_s - s->fallback_since_s) : 0;
    uint32_t threshold_s = (uint32_t) in->reboot_min * 60U;

    switch (s->state) {
    case MM40T_FO_TRACKING: {
        int64_t due = s->fallback_since_s + (int64_t) threshold_s;
        if (due < MM40T_FO_MIN_UPTIME_S) due = MM40T_FO_MIN_UPTIME_S;
        if (s->on_fallback_s >= threshold_s && in->now_s >= MM40T_FO_MIN_UPTIME_S) {
            s->state = MM40T_FO_PROBING;
            s->last_probe_s = in->now_s;
            s->next_probe_at_s = 0;
            return MM40T_FO_ACT_PROBE;
        }
        s->next_probe_at_s = due;
        return MM40T_FO_ACT_NONE;
    }
    case MM40T_FO_PROBING:
        if (!in->probe_done) return MM40T_FO_ACT_NONE;
        if (in->probe_ok) {
            s->state = MM40T_FO_SHUTTING_DOWN;
            s->last_probe_ok = true;
            s->next_probe_at_s = 0;
            return MM40T_FO_ACT_SHUTDOWN;
        }
        s->state = MM40T_FO_WAIT_RETRY;
        s->last_probe_ok = false;
        s->probe_failed_count++;
        s->next_probe_at_s = in->now_s + MM40T_FO_REPROBE_S;
        return MM40T_FO_ACT_NONE;

    case MM40T_FO_WAIT_RETRY:
        if (in->now_s >= s->next_probe_at_s && s->on_fallback_s >= threshold_s && in->now_s >= MM40T_FO_MIN_UPTIME_S) {
            s->state = MM40T_FO_PROBING;
            s->last_probe_s = in->now_s;
            s->next_probe_at_s = 0;
            return MM40T_FO_ACT_PROBE;
        }
        return MM40T_FO_ACT_NONE;

    default:
        return MM40T_FO_ACT_NONE;
    }
}

static inline uint32_t mm40t_fo_next_probe_s(const mm40t_fo_t *s, int64_t now_s)
{
    if (s->state != MM40T_FO_TRACKING && s->state != MM40T_FO_WAIT_RETRY) return 0;
    if (s->next_probe_at_s <= now_s) return 0;
    return (uint32_t) (s->next_probe_at_s - now_s);
}

static inline const char *mm40t_fo_state_key(mm40t_fo_state_t st)
{
    switch (st) {
    case MM40T_FO_TRACKING:      return "tracking";
    case MM40T_FO_PROBING:       return "probing";
    case MM40T_FO_WAIT_RETRY:    return "waiting_retry";
    case MM40T_FO_SHUTTING_DOWN: return "shutting_down";
    default:                     return "idle";
    }
}

/* Strip any scheme:// prefix, /path suffix, or :port suffix from a pool URL into a bare hostname/IP. */
static inline void mm40t_fo_strip_host(const char *url, char *out, size_t n)
{
    if (!out || n == 0) return;
    out[0] = 0;
    if (!url) return;
    while (*url == ' ' || *url == '\t') url++;
    const char *p = strstr(url, "://");
    if (p) url = p + 3;
    size_t i = 0;
    while (url[i] && url[i] != '/' && url[i] != ':' && url[i] != ' ' && url[i] != '\t' && i + 1 < n) {
        out[i] = url[i];
        i++;
    }
    out[i] = 0;
}
