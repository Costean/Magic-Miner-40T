/* Costean OS - Forgiving Stratum reconnect policy and multi-packet V1 recovery probe (1.0.0-40t.6).
 * Pure C, header-only (no ESP-IDF dependencies), so host unit tests run the exact same logic. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Retry budgets:
 * - Initial (never connected on this task): 5 attempts with 2, 4, 6, 8, 10 s backoff (~30 s wait + connect timeouts).
 * - Previously healthy session (received work / setup accepted): 8 attempts with 2, 3, 5, 5, 8, 10, 12, 15 s backoff
 *   (~60 s wait + connect timeouts) so a pool handoff (for example at the end of a hashrate rental) or brief pool restart rides through
 *   without triggering fallback or NO POOL, while a genuine outage still fails over in ~1-1.5 minutes. */
#define STRATUM_RETRY_MAX_INITIAL      5
#define STRATUM_RETRY_MAX_ESTABLISHED  8

#define STRATUM_V1_PROBE_DEADLINE_MS   6000
#define STRATUM_V1_PROBE_SLICE_MS      1500
#define STRATUM_V1_PROBE_LINE_MAX      2048

typedef struct {
    int attempts;
    bool was_healthy;
} stratum_retry_state_t;

static inline void stratum_retry_init(stratum_retry_state_t *s)
{
    s->attempts = 0;
    s->was_healthy = false;
}

static inline void stratum_retry_mark_healthy(stratum_retry_state_t *s)
{
    s->attempts = 0;
    s->was_healthy = true;
}

static inline int stratum_retry_max_attempts(const stratum_retry_state_t *s)
{
    return s->was_healthy ? STRATUM_RETRY_MAX_ESTABLISHED : STRATUM_RETRY_MAX_INITIAL;
}

static inline void stratum_retry_record_failure(stratum_retry_state_t *s)
{
    s->attempts++;
}

static inline bool stratum_retry_exhausted(const stratum_retry_state_t *s)
{
    return s->attempts >= stratum_retry_max_attempts(s);
}

/* Backoff delay in ms for the failure that was just recorded (attempts >= 1). */
static inline uint32_t stratum_retry_backoff_ms(const stratum_retry_state_t *s)
{
    static const uint32_t k_initial[]     = { 2000, 4000, 6000, 8000, 10000 };
    static const uint32_t k_established[] = { 2000, 3000, 5000, 5000, 8000, 10000, 12000, 15000 };
    int idx = s->attempts > 0 ? s->attempts - 1 : 0;
    if (s->was_healthy) {
        int n = (int)(sizeof(k_established) / sizeof(k_established[0]));
        if (idx >= n) idx = n - 1;
        return k_established[idx];
    } else {
        int n = (int)(sizeof(k_initial) / sizeof(k_initial[0]));
        if (idx >= n) idx = n - 1;
        return k_initial[idx];
    }
}

/* ---------------- Multi-packet V1 recovery probe line accumulator ---------------- */

typedef enum {
    STRATUM_PROBE_CONTINUE = 0,
    STRATUM_PROBE_OK,
    STRATUM_PROBE_AUTH_FAIL,
} stratum_probe_res_t;

typedef struct {
    int auth_id;
    char line[STRATUM_V1_PROBE_LINE_MAX];
    size_t len;
    bool discarding;    /* true while draining an oversized line (> STRATUM_V1_PROBE_LINE_MAX - 1) */
    bool auth_ok;
    bool saw_notify;
} stratum_v1_probe_t;

static inline void stratum_v1_probe_init(stratum_v1_probe_t *p, int auth_id)
{
    memset(p, 0, sizeof(*p));
    p->auth_id = auth_id;
}

static inline const char *stratum_probe_skip_ws(const char *s)
{
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    return s;
}

/* Parse a simple integer field after "id": in a JSON-RPC line. Returns true if found. */
static inline bool stratum_probe_parse_id(const char *line, int *out_id)
{
    const char *p = line;
    while ((p = strstr(p, "\"id\"")) != NULL) {
        p += 4;
        p = stratum_probe_skip_ws(p);
        if (*p != ':') continue;
        p = stratum_probe_skip_ws(p + 1);
        if (*p >= '0' && *p <= '9') {
            int v = 0;
            while (*p >= '0' && *p <= '9') {
                if (v < 1000000) v = v * 10 + (*p - '0');
                p++;
            }
            *out_id = v;
            return true;
        }
        return false;
    }
    return false;
}

/* True if JSON-RPC line contains "result": false (ignoring whitespace). */
static inline bool stratum_probe_result_is_false(const char *line)
{
    const char *p = line;
    while ((p = strstr(p, "\"result\"")) != NULL) {
        p += 8;
        p = stratum_probe_skip_ws(p);
        if (*p != ':') continue;
        p = stratum_probe_skip_ws(p + 1);
        if (strncmp(p, "false", 5) == 0 && !(p[5] >= 'a' && p[5] <= 'z')) return true;
        return false;
    }
    return false;
}

/* True if JSON-RPC line contains a non-null "error" field (e.g. "error":[...] or "error":"..." or "error":{...}). */
static inline bool stratum_probe_has_non_null_error(const char *line)
{
    const char *p = line;
    while ((p = strstr(p, "\"error\"")) != NULL) {
        p += 7;
        p = stratum_probe_skip_ws(p);
        if (*p != ':') continue;
        p = stratum_probe_skip_ws(p + 1);
        if (strncmp(p, "null", 4) == 0) return false;
        return (*p == '[' || *p == '{' || *p == '"' || (*p >= '0' && *p <= '9') || *p == '-' || strncmp(p, "true", 4) == 0);
    }
    return false;
}

/* True if JSON-RPC line is a mining.notify call ("method": "mining.notify"), ignoring the
 * ["mining.notify", "<sub_id>"] tuple inside a mining.subscribe result. */
static inline bool stratum_probe_is_notify_method(const char *line)
{
    const char *p = line;
    while ((p = strstr(p, "\"method\"")) != NULL) {
        p += 8;
        p = stratum_probe_skip_ws(p);
        if (*p != ':') continue;
        p = stratum_probe_skip_ws(p + 1);
        if (strncmp(p, "\"mining.notify\"", 15) == 0) return true;
    }
    return false;
}

static inline stratum_probe_res_t stratum_v1_probe_check_line(stratum_v1_probe_t *p, const char *line)
{
    if (!line || !line[0]) return STRATUM_PROBE_CONTINUE;
    if (stratum_probe_is_notify_method(line)) {
        p->saw_notify = true;
        return STRATUM_PROBE_OK;
    }
    int id = -1;
    if (p->auth_id > 0 && stratum_probe_parse_id(line, &id) && id == p->auth_id) {
        if (stratum_probe_result_is_false(line) || stratum_probe_has_non_null_error(line)) {
            return STRATUM_PROBE_AUTH_FAIL;
        }
        p->auth_ok = true;
    }
    return STRATUM_PROBE_CONTINUE;
}

/* Feed raw bytes from esp_transport_read into the line accumulator. Handles split packets and multi-line chunks. */
static inline stratum_probe_res_t stratum_v1_probe_feed(stratum_v1_probe_t *p, const char *data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        char c = data[i];
        if (c == '\n') {
            if (p->discarding) {
                p->discarding = false;
                p->len = 0;
                p->line[0] = '\0';
                continue;
            }
            p->line[p->len] = '\0';
            stratum_probe_res_t r = stratum_v1_probe_check_line(p, p->line);
            p->len = 0;
            p->line[0] = '\0';
            if (r != STRATUM_PROBE_CONTINUE) return r;
        } else if (c == '\r') {
            continue;
        } else if (!p->discarding) {
            if (p->len + 1 < STRATUM_V1_PROBE_LINE_MAX) {
                p->line[p->len++] = c;
            } else {
                /* Oversized line (e.g. huge coinbase in mining.notify): check what we have so far before draining. */
                p->line[p->len] = '\0';
                stratum_probe_res_t r = stratum_v1_probe_check_line(p, p->line);
                p->len = 0;
                p->line[0] = '\0';
                p->discarding = true;
                if (r != STRATUM_PROBE_CONTINUE) return r;
            }
        }
    }
    return STRATUM_PROBE_CONTINUE;
}

/* Check any trailing partial line if the pool closed the socket without a trailing newline. */
static inline stratum_probe_res_t stratum_v1_probe_finish(stratum_v1_probe_t *p)
{
    if (p->saw_notify) return STRATUM_PROBE_OK;
    if (!p->discarding && p->len > 0) {
        p->line[p->len] = '\0';
        stratum_probe_res_t r = stratum_v1_probe_check_line(p, p->line);
        p->len = 0;
        return r;
    }
    return STRATUM_PROBE_CONTINUE;
}
