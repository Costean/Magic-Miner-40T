// Costean OS - Magic Miner 40T front LCD: BLOCK FOUND event record and its "is the screen due now?" logic.
// Pure (no ESP-IDF), header-only, so the host tests run the exact code the LCD task uses once a second.
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* 40t.14: a real block has no time limit any more; it stays pinned until the web UI "block found" banner is dismissed
 * (or the miner reboots). Only a TEST screen uses a countdown (the seconds given to the test trigger, 5..120 s). */

/* Written by the mining task (real block) or the HTTP handler (test). seq: odd = being written, even and changed = new event. */
typedef struct {
    uint32_t seq;
    bool test;
    int secs;                          /* TEST: seconds on screen; real block: unused (pinned) */
    double diff, net_diff;
    int64_t epoch_s;
} mm40t_blk_evt_t;

typedef struct {
    uint32_t seen_seq, count;        /* count = real blocks (tests are not counted) */
    int64_t until_us;                /* 0 = not showing; TEST: end time; real block: start time (only a marker, never expires) */
    bool test_on;
    double diff, net_diff;
    int64_t epoch_s;
} mm40t_blk_state_t;

/* Producer side (one writer at a time; cosmetic data, so a plain sequence counter is enough). */
static inline void mm40t_blk_post(volatile mm40t_blk_evt_t *e, bool test, int secs, double diff, double net, int64_t epoch_s)
{
    uint32_t q = e->seq;
    e->seq = q | 1;
    e->test = test; e->secs = secs; e->diff = diff; e->net_diff = net; e->epoch_s = epoch_s;
    e->seq = (q | 1) + 1;
}

/* Called by the LCD task each refresh (once a second). Picks up a new event (*is_new = true) and returns true while the
 * screen is due:
 *  - real block (!test): pinned, stays due indefinitely (hours or days) while show_new_block is true, and ends on the
 *    first poll after the web UI banner is dismissed (show_new_block false) or after a reboot. Its secs is ignored.
 *  - TEST (test): due for its secs seconds, counted from pickup; ignores the banner.
 * A dismissed real block never comes back on its own, even if show_new_block turns true again without a new event. */
static inline bool mm40t_blk_poll(mm40t_blk_state_t *s, const volatile mm40t_blk_evt_t *e, int64_t now_us, bool show_new_block, bool *is_new)
{
    if (is_new) *is_new = false;
    uint32_t sq = e->seq;
    if ((sq & 1) == 0 && sq != s->seen_seq) {
        bool test = e->test;
        int secs = e->secs;
        double d = e->diff, n = e->net_diff;
        int64_t ep = e->epoch_s;
        if (e->seq == sq) {                                   /* consistent copy, else retry next second */
            s->seen_seq = sq;
            s->test_on = test;
            if (!test) s->count++;
            s->until_us = test ? now_us + (int64_t) secs * 1000000 : (now_us > 0 ? now_us : 1);   /* never 0 = showing */
            s->diff = d; s->net_diff = n; s->epoch_s = ep;
            if (is_new) *is_new = true;
        }
    }
    bool due = s->test_on ? s->until_us > now_us : (s->until_us != 0 && show_new_block);
    if (!due) s->until_us = 0;
    return due;
}
