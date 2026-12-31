/* Costean OS - Persistent operational event timeline ring buffer (1.0.0-40t.6).
 * Pure C, header-only (no ESP-IDF dependencies), so host unit tests run the exact same logic.
 * Stored in PSRAM NOINIT on ESP32-P4: zero flash wear, survives soft reboots, never pushed out by asic_result noise. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define COSTEAN_EVENT_MAGIC     0xC057EA06U
#define COSTEAN_EVENT_CAPACITY  128
#define COSTEAN_EVENT_CODE_LEN  24
#define COSTEAN_EVENT_MSG_LEN   96
#define COSTEAN_EVENT_MIN_EPOCH 1700000000LL

typedef enum {
    COSTEAN_EV_INFO  = 0,
    COSTEAN_EV_WARN  = 1,
    COSTEAN_EV_ERROR = 2,
} costean_ev_sev_t;

typedef enum {
    COSTEAN_EV_CAT_SYSTEM   = 0,
    COSTEAN_EV_CAT_POOL     = 1,
    COSTEAN_EV_CAT_FAILOVER = 2,
    COSTEAN_EV_CAT_SCHEDULE = 3,
    COSTEAN_EV_CAT_SAFETY   = 4,
} costean_ev_cat_t;

typedef struct {
    uint32_t seq;
    uint32_t boot_id;
    int64_t  uptime_ms;
    int64_t  epoch_s;           /* 0 if recorded before SNTP synced; back-filled for current boot once synced */
    uint8_t  severity;          /* costean_ev_sev_t */
    uint8_t  category;          /* costean_ev_cat_t */
    uint16_t reserved;
    char     code[COSTEAN_EVENT_CODE_LEN];
    char     message[COSTEAN_EVENT_MSG_LEN];
} costean_event_t;

typedef struct {
    uint32_t magic;
    uint32_t checksum;
    uint32_t boot_id;
    uint32_t next_seq;
    uint32_t count;             /* 0..COSTEAN_EVENT_CAPACITY */
    uint32_t head;              /* next write index 0..COSTEAN_EVENT_CAPACITY-1 */
    int64_t  boot_epoch_s;      /* UTC epoch when current boot started (0 until clock valid) */
    costean_event_t items[COSTEAN_EVENT_CAPACITY];
} costean_event_store_t;

static inline uint32_t costean_event_store_checksum(const costean_event_store_t *st)
{
    uint32_t c = st->magic;
    c ^= st->boot_id * 2654435761U;
    c ^= st->next_seq * 2246822519U;
    c ^= st->count * 3266489917U;
    c ^= st->head * 668265263U;
    c ^= (uint32_t)(st->boot_epoch_s & 0xFFFFFFFFULL);
    c ^= (uint32_t)((uint64_t)st->boot_epoch_s >> 32);
    return c;
}

static inline bool costean_event_store_valid(const costean_event_store_t *st)
{
    return st->magic == COSTEAN_EVENT_MAGIC
        && st->checksum == costean_event_store_checksum(st)
        && st->count <= COSTEAN_EVENT_CAPACITY
        && st->head < COSTEAN_EVENT_CAPACITY;
}

/* Initialize on boot. Preserves existing events across warm reboots; resets cleanly on cold boot / corruption.
 * Returns true if carried over from a previous boot, false on cold init. */
static inline bool costean_event_store_init(costean_event_store_t *st)
{
    if (costean_event_store_valid(st)) {
        st->boot_id++;
        st->boot_epoch_s = 0;
        st->checksum = costean_event_store_checksum(st);
        return true;
    }
    memset(st, 0, sizeof(*st));
    st->magic = COSTEAN_EVENT_MAGIC;
    st->boot_id = 1;
    st->next_seq = 1;
    st->checksum = costean_event_store_checksum(st);
    return false;
}

/* Update current boot's wall-clock anchor once SNTP is valid, and back-fill any current-boot events
 * that were recorded before the clock synced. Never modifies events from previous boots! */
static inline void costean_event_store_sync_clock(costean_event_store_t *st, int64_t now_utc_s, int64_t uptime_ms)
{
    if (now_utc_s < COSTEAN_EVENT_MIN_EPOCH || uptime_ms < 0) return;
    int64_t boot_s = now_utc_s - (uptime_ms / 1000LL);
    if (boot_s < COSTEAN_EVENT_MIN_EPOCH) return;

    bool changed = (st->boot_epoch_s == 0);
    st->boot_epoch_s = boot_s;

    for (uint32_t i = 0; i < st->count; i++) {
        costean_event_t *ev = &st->items[i];
        if (ev->boot_id == st->boot_id && ev->epoch_s == 0) {
            ev->epoch_s = boot_s + (ev->uptime_ms / 1000LL);
            changed = true;
        }
    }
    if (changed) {
        st->checksum = costean_event_store_checksum(st);
    }
}

static inline void costean_event_store_push(costean_event_store_t *st,
                                            costean_ev_sev_t sev,
                                            costean_ev_cat_t cat,
                                            const char *code,
                                            const char *message,
                                            int64_t uptime_ms,
                                            int64_t now_utc_s)
{
    if (now_utc_s >= COSTEAN_EVENT_MIN_EPOCH && uptime_ms >= 0) {
        costean_event_store_sync_clock(st, now_utc_s, uptime_ms);
    }

    costean_event_t *ev = &st->items[st->head];
    memset(ev, 0, sizeof(*ev));
    ev->seq = st->next_seq++;
    ev->boot_id = st->boot_id;
    ev->uptime_ms = uptime_ms >= 0 ? uptime_ms : 0;
    if (now_utc_s >= COSTEAN_EVENT_MIN_EPOCH) {
        ev->epoch_s = now_utc_s;
    } else if (st->boot_epoch_s >= COSTEAN_EVENT_MIN_EPOCH) {
        ev->epoch_s = st->boot_epoch_s + (ev->uptime_ms / 1000LL);
    } else {
        ev->epoch_s = 0;
    }
    ev->severity = (uint8_t)sev;
    ev->category = (uint8_t)cat;
    if (code) {
        size_t n = strnlen(code, COSTEAN_EVENT_CODE_LEN - 1);
        memcpy(ev->code, code, n);
        ev->code[n] = '\0';
    }
    if (message) {
        size_t n = strnlen(message, COSTEAN_EVENT_MSG_LEN - 1);
        memcpy(ev->message, message, n);
        ev->message[n] = '\0';
    }

    st->head = (st->head + 1U) % COSTEAN_EVENT_CAPACITY;
    if (st->count < COSTEAN_EVENT_CAPACITY) {
        st->count++;
    }
    st->checksum = costean_event_store_checksum(st);
}

/* Copy stored events in chronological order (oldest -> newest) into out[0..max_out-1]. Returns count copied. */
static inline uint32_t costean_event_store_snapshot(const costean_event_store_t *st,
                                                    costean_event_t *out,
                                                    uint32_t max_out)
{
    if (!out || max_out == 0 || st->count == 0) return 0;
    uint32_t n = st->count < max_out ? st->count : max_out;
    uint32_t start = (st->count == COSTEAN_EVENT_CAPACITY)
                   ? st->head
                   : 0;
    /* If max_out < st->count, take the newest n events */
    uint32_t skip = st->count - n;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t idx = (start + skip + i) % COSTEAN_EVENT_CAPACITY;
        out[i] = st->items[idx];
    }
    return n;
}

static inline const char *costean_ev_sev_str(uint8_t s)
{
    switch (s) {
    case COSTEAN_EV_WARN:  return "warn";
    case COSTEAN_EV_ERROR: return "error";
    default:               return "info";
    }
}

static inline const char *costean_ev_cat_str(uint8_t c)
{
    switch (c) {
    case COSTEAN_EV_CAT_POOL:     return "pool";
    case COSTEAN_EV_CAT_FAILOVER: return "failover";
    case COSTEAN_EV_CAT_SCHEDULE: return "schedule";
    case COSTEAN_EV_CAT_SAFETY:   return "safety";
    default:                      return "system";
    }
}
