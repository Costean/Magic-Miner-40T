// Costean OS - Magic Miner 40T per-chip BM1370 frequency tuning core (pure C11, host-testable).
#include "mm40t_chips_core.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static uint16_t crc16_ccitt(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

float mm40t_chip_snap_mhz(float mhz)
{
    if (!isfinite(mhz)) return MM40T_CHIP_ABS_MIN_MHZ;
    return roundf(mhz / MM40T_CHIP_STEP_MHZ) * MM40T_CHIP_STEP_MHZ;
}

void mm40t_chip_freq_bounds(float global_mhz, float *out_min_mhz, float *out_max_mhz)
{
    float g = mm40t_chip_snap_mhz(global_mhz);
    float lo = g + (float)MM40T_CHIP_MIN_OFFSET_STEPS * MM40T_CHIP_STEP_MHZ;
    if (lo < MM40T_CHIP_ABS_MIN_MHZ) lo = MM40T_CHIP_ABS_MIN_MHZ;

    /* Clamp each chip to [global - 150 MHz, global + 25 MHz];
     * no chip goes above 525 MHz unless the global setting is higher. */
    float hi = g + (float)MM40T_CHIP_MAX_OFFSET_STEPS * MM40T_CHIP_STEP_MHZ;
    float cap = (g > MM40T_CHIP_SOFT_CAP_MHZ) ? g : MM40T_CHIP_SOFT_CAP_MHZ;
    if (hi > cap) hi = cap;
    if (hi < lo) hi = lo;

    if (out_min_mhz) *out_min_mhz = lo;
    if (out_max_mhz) *out_max_mhz = hi;
}

float mm40t_chip_clamp_freq(float target_mhz, float global_mhz)
{
    float lo = 0.0f, hi = 0.0f;
    mm40t_chip_freq_bounds(global_mhz, &lo, &hi);
    float snapped = mm40t_chip_snap_mhz(target_mhz);
    if (snapped < lo) snapped = lo;
    if (snapped > hi) snapped = hi;
    return snapped;
}

float mm40t_chip_step_freq(float current_mhz, int dir, float global_mhz)
{
    int sdir = (dir > 0) ? 1 : ((dir < 0) ? -1 : 0);
    float target = mm40t_chip_snap_mhz(current_mhz) + (float)sdir * MM40T_CHIP_STEP_MHZ;
    return mm40t_chip_clamp_freq(target, global_mhz);
}

int8_t mm40t_chip_freq_to_offset_steps(float target_mhz, float global_mhz)
{
    float g = mm40t_chip_snap_mhz(global_mhz);
    float clamped = mm40t_chip_clamp_freq(target_mhz, g);
    int steps = (int)lroundf((clamped - g) / MM40T_CHIP_STEP_MHZ);
    if (steps < MM40T_CHIP_MIN_OFFSET_STEPS) steps = MM40T_CHIP_MIN_OFFSET_STEPS;
    if (steps > MM40T_CHIP_MAX_OFFSET_STEPS) steps = MM40T_CHIP_MAX_OFFSET_STEPS;
    return (int8_t)steps;
}

float mm40t_chip_offset_steps_to_freq(int8_t offset_steps, float global_mhz)
{
    float g = mm40t_chip_snap_mhz(global_mhz);
    float raw = g + (float)offset_steps * MM40T_CHIP_STEP_MHZ;
    return mm40t_chip_clamp_freq(raw, g);
}

bool mm40t_chips_any_nonzero(const int8_t *offset_steps, uint8_t count)
{
    if (!offset_steps) return false;
    if (count > MM40T_CHIPS_MAX) count = MM40T_CHIPS_MAX;
    for (uint8_t i = 0; i < count; i++) {
        if (offset_steps[i] != 0) return true;
    }
    return false;
}

/* --- Rolling stats --- */

void mm40t_chips_stats_init(mm40t_chips_stats_t *st, uint8_t chip_count)
{
    if (!st) return;
    memset(st, 0, sizeof(*st));
    if (chip_count == 0 || chip_count > MM40T_CHIPS_MAX) chip_count = MM40T_CHIPS_MAX;
    st->chip_count = chip_count;
}

void mm40t_chips_stats_reset(mm40t_chips_stats_t *st)
{
    if (!st) return;
    uint8_t cnt = st->chip_count;
    memset(st, 0, sizeof(*st));
    st->chip_count = (cnt > 0 && cnt <= MM40T_CHIPS_MAX) ? cnt : MM40T_CHIPS_MAX;
}

void mm40t_chips_stats_sample(mm40t_chips_stats_t *st, const float *total_ghs, const float *err_ghs, uint8_t count)
{
    if (!st || !total_ghs || !err_ghs) return;
    uint8_t n = st->chip_count;
    if (count < n) n = count;

    for (uint8_t i = 0; i < n; i++) {
        mm40t_chip_stat_t *c = &st->chips[i];
        float tot = (isfinite(total_ghs[i]) && total_ghs[i] > 0.0f) ? total_ghs[i] : 0.0f;
        float err = (isfinite(err_ghs[i]) && err_ghs[i] > 0.0f) ? err_ghs[i] : 0.0f;
        if (err > tot && tot > 0.0f) err = tot;

        c->last_total_ghs = tot;
        c->last_err_ghs   = err;

        c->total_1s[c->idx_1s] = tot;
        c->err_1s[c->idx_1s]   = err;
        c->idx_1s = (uint8_t)((c->idx_1s + 1u) % MM40T_CHIPS_WIN_1M_SECS);
        if (c->filled_1s < MM40T_CHIPS_WIN_1M_SECS) c->filled_1s++;

        c->cur_min_total += tot;
        c->cur_min_err   += err;
        c->cur_min_secs++;
        if (c->cur_min_secs >= MM40T_CHIPS_WIN_1M_SECS) {
            c->total_1m[c->idx_1m] = c->cur_min_total;
            c->err_1m[c->idx_1m]   = c->cur_min_err;
            c->idx_1m = (uint8_t)((c->idx_1m + 1u) % MM40T_CHIPS_WIN_10M_MINS);
            if (c->filled_1m < MM40T_CHIPS_WIN_10M_MINS) c->filled_1m++;
            c->cur_min_total = 0.0f;
            c->cur_min_err   = 0.0f;
            c->cur_min_secs  = 0u;
        }
    }
    st->total_samples++;
}

void mm40t_chips_stats_add_nonce(mm40t_chips_stats_t *st, uint8_t chip)
{
    if (!st || chip >= st->chip_count) return;
    st->chips[chip].nonces++;
}

static float clamp_pct(float err_sum, float tot_sum)
{
    if (tot_sum <= 1e-6f) return 0.0f;
    float pct = (err_sum / tot_sum) * 100.0f;
    if (pct < 0.0f) pct = 0.0f;
    if (pct > 100.0f) pct = 100.0f;
    return pct;
}

static void sum_chip_1m(const mm40t_chip_stat_t *c, float *out_tot, float *out_err)
{
    float t = 0.0f, e = 0.0f;
    for (uint8_t i = 0; i < c->filled_1s; i++) {
        t += c->total_1s[i];
        e += c->err_1s[i];
    }
    *out_tot = t;
    *out_err = e;
}

static void sum_chip_10m(const mm40t_chip_stat_t *c, float *out_tot, float *out_err)
{
    float t = c->cur_min_total;
    float e = c->cur_min_err;
    for (uint8_t i = 0; i < c->filled_1m; i++) {
        t += c->total_1m[i];
        e += c->err_1m[i];
    }
    *out_tot = t;
    *out_err = e;
}

void mm40t_chips_stats_snapshot(const mm40t_chips_stats_t *st, uint8_t chip, mm40t_chip_snapshot_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!st || chip >= st->chip_count) return;

    const mm40t_chip_stat_t *c = &st->chips[chip];
    float t1 = 0.0f, e1 = 0.0f, t10 = 0.0f, e10 = 0.0f;
    sum_chip_1m(c, &t1, &e1);
    sum_chip_10m(c, &t10, &e10);

    float chain_ghs = 0.0f;
    uint64_t chain_nonces = 0;
    for (uint8_t i = 0; i < st->chip_count; i++) {
        chain_ghs += st->chips[i].last_total_ghs;
        chain_nonces += st->chips[i].nonces;
    }

    out->err_1m_pct      = clamp_pct(e1, t1);
    out->err_10m_pct     = clamp_pct(e10, t10);
    out->hashrate_ghs    = c->last_total_ghs;
    out->hash_share_pct  = (chain_ghs > 1e-6f) ? (c->last_total_ghs / chain_ghs * 100.0f) : 0.0f;
    out->nonces          = c->nonces;
    out->nonce_share_pct = (chain_nonces > 0) ? ((float)c->nonces / (float)chain_nonces * 100.0f) : 0.0f;
}

float mm40t_chips_stats_chain_err_1m(const mm40t_chips_stats_t *st)
{
    if (!st) return 0.0f;
    float t = 0.0f, e = 0.0f;
    for (uint8_t i = 0; i < st->chip_count; i++) {
        float ti = 0.0f, ei = 0.0f;
        sum_chip_1m(&st->chips[i], &ti, &ei);
        t += ti;
        e += ei;
    }
    return clamp_pct(e, t);
}

float mm40t_chips_stats_chain_err_10m(const mm40t_chips_stats_t *st)
{
    if (!st) return 0.0f;
    float t = 0.0f, e = 0.0f;
    for (uint8_t i = 0; i < st->chip_count; i++) {
        float ti = 0.0f, ei = 0.0f;
        sum_chip_10m(&st->chips[i], &ti, &ei);
        t += ti;
        e += ei;
    }
    return clamp_pct(e, t);
}

/* --- Suggest / Trial state machine --- */

void mm40t_suggest_init(mm40t_suggest_t *sg, uint8_t chip_count)
{
    if (!sg) return;
    memset(sg, 0, sizeof(*sg));
    sg->state       = MM40T_SUGGEST_IDLE;
    sg->chip_count  = (chip_count > 0 && chip_count <= MM40T_CHIPS_MAX) ? chip_count : MM40T_CHIPS_MAX;
    sg->active_chip = -1;
    sg->last_chip   = -1;
}

bool mm40t_suggest_improved(float baseline_err_pct, float trial_err_pct)
{
    if (!isfinite(baseline_err_pct) || !isfinite(trial_err_pct)) return false;
    float delta = baseline_err_pct - trial_err_pct;
    if (delta >= MM40T_SUGGEST_MIN_ABS_DROP_PCT) return true;
    if (baseline_err_pct > 1e-3f && delta >= MM40T_SUGGEST_MIN_REL_ABS_PCT &&
        (delta / baseline_err_pct) >= MM40T_SUGGEST_MIN_REL_DROP) {
        return true;
    }
    return false;
}

const char *mm40t_suggest_state_str(mm40t_suggest_state_t st)
{
    switch (st) {
        case MM40T_SUGGEST_TRIAL:   return "trial";
        case MM40T_SUGGEST_DONE:    return "done";
        case MM40T_SUGGEST_STOPPED: return "stopped";
        default:                    return "idle";
    }
}

static int pick_next_candidate(const mm40t_suggest_t *sg, float global_mhz,
                               const int8_t *offset_steps, const mm40t_chips_stats_t *stats)
{
    float lo = 0.0f, hi = 0.0f;
    mm40t_chip_freq_bounds(global_mhz, &lo, &hi);
    int best_chip = -1;
    float best_err = MM40T_SUGGEST_MIN_ERR_PCT;

    for (uint8_t i = 0; i < sg->chip_count; i++) {
        if (sg->tried_mask & (1u << i)) continue;
        float cur_mhz = mm40t_chip_offset_steps_to_freq(offset_steps[i], global_mhz);
        if (cur_mhz <= lo + 0.01f) continue; /* already at floor */

        mm40t_chip_snapshot_t snap;
        mm40t_chips_stats_snapshot(stats, i, &snap);
        if (snap.err_10m_pct >= best_err) {
            if (best_chip < 0 || snap.err_10m_pct > best_err) {
                best_err = snap.err_10m_pct;
                best_chip = (int)i;
            }
        }
    }
    return best_chip;
}

static bool begin_next_trial(mm40t_suggest_t *sg, uint32_t now_s, float global_mhz,
                             int8_t *offset_steps, const mm40t_chips_stats_t *stats,
                             mm40t_suggest_action_t *out_act)
{
    memset(out_act, 0, sizeof(*out_act));
    if (sg->chips_tried >= MM40T_SUGGEST_MAX_CHIPS) {
        sg->state = MM40T_SUGGEST_DONE;
        sg->active_chip = -1;
        snprintf(sg->done_reason, sizeof(sg->done_reason), "chip_cap");
        return false;
    }
    if (now_s >= sg->started_at_s && (now_s - sg->started_at_s) >= MM40T_SUGGEST_MAX_DURATION_S) {
        sg->state = MM40T_SUGGEST_DONE;
        sg->active_chip = -1;
        snprintf(sg->done_reason, sizeof(sg->done_reason), "time_cap");
        return false;
    }

    int cand = pick_next_candidate(sg, global_mhz, offset_steps, stats);
    if (cand < 0) {
        sg->state = MM40T_SUGGEST_DONE;
        sg->active_chip = -1;
        snprintf(sg->done_reason, sizeof(sg->done_reason), "no_candidates");
        return false;
    }

    uint8_t c = (uint8_t)cand;
    mm40t_chip_snapshot_t snap;
    mm40t_chips_stats_snapshot(stats, c, &snap);

    float cur_mhz = mm40t_chip_offset_steps_to_freq(offset_steps[c], global_mhz);
    float next_mhz = mm40t_chip_step_freq(cur_mhz, -1, global_mhz);
    int8_t next_off = mm40t_chip_freq_to_offset_steps(next_mhz, global_mhz);

    sg->state              = MM40T_SUGGEST_TRIAL;
    sg->active_chip        = (int8_t)c;
    sg->prev_offset_steps  = offset_steps[c];
    sg->trial_offset_steps = next_off;
    /* Compare apples-to-apples 1-minute error before vs after the 60s trial (fallback to 10m if 1m has <15s). */
    sg->baseline_err_pct   = (stats->chips[c].filled_1s >= 15u) ? snap.err_1m_pct : snap.err_10m_pct;
    sg->trial_end_s        = now_s + MM40T_SUGGEST_TRIAL_S;

    offset_steps[c] = next_off;
    out_act->kind         = MM40T_SUGGEST_ACT_APPLY_CHIP;
    out_act->chip         = c;
    out_act->offset_steps = next_off;
    out_act->save_nvs     = false; /* only save if kept */
    return true;
}

bool mm40t_suggest_start(mm40t_suggest_t *sg, uint32_t now_s, float global_mhz,
                         int8_t *offset_steps, const mm40t_chips_stats_t *stats,
                         mm40t_suggest_action_t *out_act)
{
    if (!sg || !offset_steps || !stats || !out_act) return false;
    if (sg->state == MM40T_SUGGEST_TRIAL) return false;

    uint8_t cnt = sg->chip_count;
    mm40t_suggest_init(sg, cnt);
    sg->started_at_s = now_s;
    return begin_next_trial(sg, now_s, global_mhz, offset_steps, stats, out_act);
}

uint8_t mm40t_suggest_tick(mm40t_suggest_t *sg, uint32_t now_s, float global_mhz,
                           int8_t *offset_steps, const mm40t_chips_stats_t *stats,
                           mm40t_suggest_action_t out_acts[2])
{
    if (!sg || !offset_steps || !stats || !out_acts) return 0;
    if (sg->state != MM40T_SUGGEST_TRIAL || sg->active_chip < 0) return 0;
    if (now_s < sg->trial_end_s) return 0;

    uint8_t n_acts = 0;
    uint8_t c = (uint8_t)sg->active_chip;
    mm40t_chip_snapshot_t snap;
    mm40t_chips_stats_snapshot(stats, c, &snap);
    float trial_err = snap.err_1m_pct;

    sg->tried_mask |= (1u << c);
    sg->chips_tried++;
    sg->last_chip       = (int8_t)c;
    sg->last_before_pct = sg->baseline_err_pct;
    sg->last_after_pct  = trial_err;

    if (mm40t_suggest_improved(sg->baseline_err_pct, trial_err)) {
        sg->chips_kept++;
        snprintf(sg->last_result, sizeof(sg->last_result), "kept");
        out_acts[n_acts].kind         = MM40T_SUGGEST_ACT_SAVE_ONLY;
        out_acts[n_acts].chip         = c;
        out_acts[n_acts].offset_steps = offset_steps[c];
        out_acts[n_acts].save_nvs     = true;
        n_acts++;
    } else {
        sg->chips_reverted++;
        snprintf(sg->last_result, sizeof(sg->last_result), "reverted");
        offset_steps[c] = sg->prev_offset_steps;
        out_acts[n_acts].kind         = MM40T_SUGGEST_ACT_APPLY_CHIP;
        out_acts[n_acts].chip         = c;
        out_acts[n_acts].offset_steps = sg->prev_offset_steps;
        out_acts[n_acts].save_nvs     = false;
        n_acts++;
    }

    sg->active_chip = -1;
    mm40t_suggest_action_t next_act;
    if (begin_next_trial(sg, now_s, global_mhz, offset_steps, stats, &next_act)) {
        out_acts[n_acts++] = next_act;
    }
    return n_acts;
}

bool mm40t_suggest_stop(mm40t_suggest_t *sg, int8_t *offset_steps, mm40t_suggest_action_t *out_act)
{
    if (!sg || !offset_steps || !out_act) return false;
    memset(out_act, 0, sizeof(*out_act));
    if (sg->state != MM40T_SUGGEST_TRIAL) return false;

    bool reverted = false;
    if (sg->active_chip >= 0 && sg->active_chip < (int8_t)sg->chip_count) {
        uint8_t c = (uint8_t)sg->active_chip;
        offset_steps[c] = sg->prev_offset_steps;
        out_act->kind         = MM40T_SUGGEST_ACT_APPLY_CHIP;
        out_act->chip         = c;
        out_act->offset_steps = sg->prev_offset_steps;
        out_act->save_nvs     = false;
        sg->last_chip         = (int8_t)c;
        snprintf(sg->last_result, sizeof(sg->last_result), "stopped");
        reverted = true;
    }
    sg->active_chip = -1;
    sg->state       = MM40T_SUGGEST_STOPPED;
    snprintf(sg->done_reason, sizeof(sg->done_reason), "stopped");
    return reverted;
}

/* --- NVS encoding / decoding --- */

size_t mm40t_chips_encode_nvs(const int8_t *offset_steps, uint8_t count, uint8_t *buf, size_t buf_len)
{
    if (!offset_steps || !buf || count == 0 || count > MM40T_CHIPS_MAX) return 0;
    size_t needed = 6u + count;
    if (buf_len < needed) return 0;

    buf[0] = 'C';
    buf[1] = 'T';
    buf[2] = 1u; /* version */
    buf[3] = count;
    for (uint8_t i = 0; i < count; i++) {
        int8_t v = offset_steps[i];
        if (v < MM40T_CHIP_MIN_OFFSET_STEPS) v = MM40T_CHIP_MIN_OFFSET_STEPS;
        if (v > MM40T_CHIP_MAX_OFFSET_STEPS) v = MM40T_CHIP_MAX_OFFSET_STEPS;
        buf[6u + i] = (uint8_t)v;
    }
    /* CRC covers header[0..3] + payload[6..6+count) */
    uint8_t crc_in[4u + MM40T_CHIPS_MAX];
    memcpy(crc_in, buf, 4u);
    memcpy(crc_in + 4u, buf + 6u, count);
    uint16_t crc = crc16_ccitt(crc_in, 4u + count);
    buf[4] = (uint8_t)((crc >> 8) & 0xFFu);
    buf[5] = (uint8_t)(crc & 0xFFu);
    return needed;
}

bool mm40t_chips_decode_nvs(const uint8_t *buf, size_t buf_len, int8_t *out_offset_steps, uint8_t max_count, uint8_t *out_count)
{
    if (!buf || !out_offset_steps || buf_len < 7u) return false;
    if (buf[0] != 'C' || buf[1] != 'T' || buf[2] != 1u) return false;
    uint8_t count = buf[3];
    if (count == 0 || count > MM40T_CHIPS_MAX || count > max_count) return false;
    if (buf_len < (size_t)(6u + count)) return false;

    uint8_t crc_in[4u + MM40T_CHIPS_MAX];
    memcpy(crc_in, buf, 4u);
    memcpy(crc_in + 4u, buf + 6u, count);
    uint16_t expect = crc16_ccitt(crc_in, 4u + count);
    uint16_t got    = (uint16_t)(((uint16_t)buf[4] << 8) | buf[5]);
    if (got != expect) return false;

    for (uint8_t i = 0; i < count; i++) {
        int8_t v = (int8_t)buf[6u + i];
        if (v < MM40T_CHIP_MIN_OFFSET_STEPS || v > MM40T_CHIP_MAX_OFFSET_STEPS) return false;
        out_offset_steps[i] = v;
    }
    if (out_count) *out_count = count;
    return true;
}

/* --- Safety fallback state machine --- */

void mm40t_chips_fb_init(mm40t_chips_fallback_t *fb)
{
    if (!fb) return;
    memset(fb, 0, sizeof(*fb));
}

void mm40t_chips_fb_on_boot(mm40t_chips_fallback_t *fb, bool abnormal_reset, uint8_t reset_reason)
{
    if (!fb) return;
    fb->last_reset_reason = reset_reason;
    if (fb->armed) {
        if (abnormal_reset) {
            if (fb->abnormal_boots < 250u) fb->abnormal_boots++;
            if (fb->abnormal_boots > MM40T_CHIPS_FB_MAX_ABNORMAL) {
                fb->fallback_disabled = 1u;
                fb->armed = 0u;
            }
        } else {
            /* Clean power-on or planned software restart breaks the abnormal chain. */
            fb->abnormal_boots = 0u;
            fb->armed = 0u;
        }
    }
}

void mm40t_chips_fb_on_apply(mm40t_chips_fallback_t *fb, bool any_nonzero_offsets)
{
    if (!fb) return;
    fb->armed = any_nonzero_offsets ? 1u : 0u;
}

void mm40t_chips_fb_on_stable(mm40t_chips_fallback_t *fb)
{
    if (!fb) return;
    fb->armed = 0u;
    fb->abnormal_boots = 0u;
}

void mm40t_chips_fb_clear(mm40t_chips_fallback_t *fb)
{
    if (!fb) return;
    fb->armed = 0u;
    fb->abnormal_boots = 0u;
    fb->fallback_disabled = 0u;
}

size_t mm40t_chips_fb_encode(const mm40t_chips_fallback_t *fb, uint8_t *buf, size_t buf_len)
{
    if (!fb || !buf || buf_len < MM40T_CHIPS_FB_BLOB_LEN) return 0;
    buf[0] = 'F';
    buf[1] = 'B';
    buf[2] = fb->abnormal_boots;
    buf[3] = fb->armed;
    buf[4] = fb->fallback_disabled;
    buf[5] = fb->last_reset_reason;
    uint16_t crc = crc16_ccitt(buf, 6u);
    buf[6] = (uint8_t)((crc >> 8) & 0xFFu);
    buf[7] = (uint8_t)(crc & 0xFFu);
    return MM40T_CHIPS_FB_BLOB_LEN;
}

bool mm40t_chips_fb_decode(const uint8_t *buf, size_t buf_len, mm40t_chips_fallback_t *fb)
{
    if (!buf || !fb || buf_len < MM40T_CHIPS_FB_BLOB_LEN) return false;
    if (buf[0] != 'F' || buf[1] != 'B') return false;
    uint16_t expect = crc16_ccitt(buf, 6u);
    uint16_t got    = (uint16_t)(((uint16_t)buf[6] << 8) | buf[7]);
    if (got != expect) return false;
    fb->abnormal_boots    = buf[2];
    fb->armed             = buf[3] ? 1u : 0u;
    fb->fallback_disabled = buf[4] ? 1u : 0u;
    fb->last_reset_reason = buf[5];
    return true;
}
