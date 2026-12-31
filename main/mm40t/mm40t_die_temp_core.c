// Costean OS - Magic Miner 40T BM1370 per-chip die temperature core (pure C, host-testable).
#include "mm40t_die_temp_core.h"

#include <math.h>
#include <string.h>

static uint8_t clamp_conversions(uint8_t n)
{
    if (n < 2) return 2;
    if (n > MM40T_DIE_MAX_CONVERSIONS) return MM40T_DIE_MAX_CONVERSIONS;
    return n;
}

size_t mm40t_die_seq_len_variant(uint8_t conversions, mm40t_die_variant_t variant)
{
    uint8_t n = clamp_conversions(conversions);
    if (variant == MM40T_DIE_VAR_STOCK) n = MM40T_DIE_STOCK_CONVERSIONS;
    if (variant == MM40T_DIE_VAR_STOCK_D) n = MM40T_DIE_STOCK_D_CONVERSIONS;
    /* 3 A-setup + n*3 A-conv + 4 B-setup + n*3 B-conv + 1 restore */
    size_t len = (size_t)(3u + (size_t)n * 3u + 4u + (size_t)n * 3u + 1u);
    /* REARM and B_KEEP_B add one write before each of the n phase-B conversions. */
    if (variant == MM40T_DIE_VAR_REARM || variant == MM40T_DIE_VAR_B_KEEP_B) len += n;
    /* B_NOB9 drops the B9 write of each phase-B conversion. */
    if (variant == MM40T_DIE_VAR_B_NOB9) len -= n;
    return len;
}

size_t mm40t_die_seq_len(uint8_t conversions)
{
    return mm40t_die_seq_len_variant(conversions, MM40T_DIE_VAR_LEGACY);
}

bool mm40t_die_seq_step_variant(size_t step, uint8_t conversions, mm40t_die_variant_t variant, mm40t_die_step_t *out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    uint8_t n = clamp_conversions(conversions);
    const bool stock = (variant == MM40T_DIE_VAR_STOCK) || (variant == MM40T_DIE_VAR_STOCK_D);
    if (variant == MM40T_DIE_VAR_STOCK) n = MM40T_DIE_STOCK_CONVERSIONS;
    if (variant == MM40T_DIE_VAR_STOCK_D) n = MM40T_DIE_STOCK_D_CONVERSIONS;
    const bool rearm = (variant == MM40T_DIE_VAR_REARM);
    const bool keep_b = (variant == MM40T_DIE_VAR_B_KEEP_B);
    const bool keep_a = (variant == MM40T_DIE_VAR_B_KEEP_A);
    const bool nob9 = (variant == MM40T_DIE_VAR_B_NOB9);
    const bool longer = (variant == MM40T_DIE_VAR_LONG_SETTLE);
    const size_t b_stride = (rearm || keep_b) ? 4u : (nob9 ? 2u : 3u);

    static const uint8_t  a_reg[3] = { MM40T_DIE_REG_ADC_CTRL0, MM40T_DIE_REG_ADC_CTRL2, MM40T_DIE_REG_ADC_CTRL3 };
    static const uint32_t a_val[3] = { MM40T_DIE_ADC_CTRL0_A_SETUP, MM40T_DIE_ADC_CTRL2_VAL, MM40T_DIE_ADC_CTRL3_VAL };

    static const uint8_t  b_reg[4] = { MM40T_DIE_REG_ADC_CTRL0, MM40T_DIE_REG_ADC_CTRL1,
                                       MM40T_DIE_REG_ADC_CTRL2, MM40T_DIE_REG_ADC_CTRL3 };
    static const uint32_t b_val[4] = { MM40T_DIE_ADC_CTRL0_B_SETUP, MM40T_DIE_ADC_CTRL1_B_SETUP,
                                       MM40T_DIE_ADC_CTRL2_VAL, MM40T_DIE_ADC_CTRL3_VAL };

    const size_t a_setup_end = 3u;
    const size_t a_conv_end  = a_setup_end + (size_t)n * 3u;
    const size_t b_setup_end = a_conv_end + 4u;
    const size_t b_conv_end  = b_setup_end + (size_t)n * b_stride;

    if (step < a_setup_end) {
        out->kind     = MM40T_DIE_STEP_WRITE;
        out->reg_addr = a_reg[step];
        out->value    = a_val[step];
        out->delay_ms = (step + 1u == a_setup_end) ? MM40T_DIE_SETUP_DELAY_MS : 0u;
        if (step + 1u == a_setup_end) out->checkpoint = MM40T_DIE_CKPT_AFTER_A_SETUP;
        return true;
    }
    if (step < a_conv_end) {
        size_t rel = step - a_setup_end;
        size_t idx = rel / 3u;
        size_t sub = rel % 3u;
        if (sub == 0u) {
            out->kind     = MM40T_DIE_STEP_WRITE;
            out->reg_addr = MM40T_DIE_REG_ADC_CTRL0;
            out->value    = MM40T_DIE_ADC_CTRL0_A_START;
            out->delay_ms = 0u;
        } else if (sub == 1u) {
            out->kind     = MM40T_DIE_STEP_WRITE;
            out->reg_addr = MM40T_DIE_REG_ADC_CTRL1;
            out->value    = MM40T_DIE_ADC_CTRL1_CONVERT;
            out->delay_ms = stock ? MM40T_DIE_STOCK_CONV_DELAY_MS : MM40T_DIE_CONV_DELAY_MS;
        } else {
            out->kind       = MM40T_DIE_STEP_READ;
            out->reg_addr   = MM40T_DIE_REG_ADC_DATAOUT;
            out->delay_ms   = 0u;
            out->series     = 0u;
            out->sample_idx = (uint8_t)idx;
            if (step + 1u == a_conv_end) out->checkpoint = MM40T_DIE_CKPT_AFTER_A;
        }
        return true;
    }
    if (step < b_setup_end) {
        size_t rel = step - a_conv_end;
        out->kind     = MM40T_DIE_STEP_WRITE;
        out->reg_addr = b_reg[rel];
        out->value    = b_val[rel];
        out->delay_ms = (rel + 1u == 4u) ? (longer ? MM40T_DIE_LONG_B_SETUP_DELAY_MS : MM40T_DIE_SETUP_DELAY_MS) : 0u;
        if (rel + 1u == 4u) out->checkpoint = MM40T_DIE_CKPT_AFTER_B_SETUP;
        return true;
    }
    if (step < b_conv_end) {
        size_t rel = step - b_setup_end;
        size_t idx = rel / b_stride;
        size_t sub = rel % b_stride;
        if ((rearm || keep_b) && sub == 0u) {
            /* rearm: drive the start bit (bit 21) low before raising it again.
             * b_keep_b: rewrite the phase-B B8 setup value (E000 bits) before each start write. */
            out->kind     = MM40T_DIE_STEP_WRITE;
            out->reg_addr = MM40T_DIE_REG_ADC_CTRL0;
            out->value    = MM40T_DIE_ADC_CTRL0_B_SETUP;
            out->delay_ms = MM40T_DIE_REARM_DELAY_MS;
            return true;
        }
        if (rearm || keep_b) sub -= 1u;
        if (nob9) {
            /* b_nob9: B8 start, wait, read; no B9 write in phase B. */
            if (sub == 0u) {
                out->kind     = MM40T_DIE_STEP_WRITE;
                out->reg_addr = MM40T_DIE_REG_ADC_CTRL0;
                out->value    = MM40T_DIE_ADC_CTRL0_B_START;
                out->delay_ms = MM40T_DIE_CONV_DELAY_MS;
                return true;
            }
            sub = 2u;
        }
        if (sub == 0u) {
            out->kind     = MM40T_DIE_STEP_WRITE;
            out->reg_addr = MM40T_DIE_REG_ADC_CTRL0;
            out->value    = MM40T_DIE_ADC_CTRL0_B_START;
            out->delay_ms = 0u;
        } else if (sub == 1u) {
            out->kind     = MM40T_DIE_STEP_WRITE;
            out->reg_addr = MM40T_DIE_REG_ADC_CTRL1;
            /* b_keep_a: keep the phase-B B9 value (convert bit clear) instead of 0x3F4141AF. */
            out->value    = keep_a ? MM40T_DIE_ADC_CTRL1_B_SETUP : MM40T_DIE_ADC_CTRL1_CONVERT;
            out->delay_ms = longer ? MM40T_DIE_LONG_B_CONV_DELAY_MS
                          : stock  ? MM40T_DIE_STOCK_CONV_DELAY_MS : MM40T_DIE_CONV_DELAY_MS;
        } else {
            out->kind       = MM40T_DIE_STEP_READ;
            out->reg_addr   = MM40T_DIE_REG_ADC_DATAOUT;
            out->delay_ms   = 0u;
            out->series     = 1u;
            out->sample_idx = (uint8_t)idx;
            if (idx == 0u) out->checkpoint = MM40T_DIE_CKPT_AFTER_B_FIRST;
            if (step + 1u == b_conv_end) out->checkpoint = MM40T_DIE_CKPT_AFTER_B;
        }
        return true;
    }
    if (step == b_conv_end) {
        out->kind     = MM40T_DIE_STEP_WRITE;
        out->reg_addr = MM40T_DIE_REG_ADC_CTRL1;
        out->value    = MM40T_DIE_ADC_CTRL1_RESTORE;
        out->delay_ms = 0u;
        out->checkpoint = MM40T_DIE_CKPT_AFTER_RESTORE;
        return true;
    }
    return false;
}

bool mm40t_die_seq_step(size_t step, uint8_t conversions, mm40t_die_step_t *out)
{
    return mm40t_die_seq_step_variant(step, conversions, MM40T_DIE_VAR_LEGACY, out);
}

uint8_t mm40t_die_variant_conversions(mm40t_die_variant_t variant, uint8_t default_conversions)
{
    if (variant == MM40T_DIE_VAR_STOCK) return MM40T_DIE_STOCK_CONVERSIONS;
    if (variant == MM40T_DIE_VAR_STOCK_D) return MM40T_DIE_STOCK_D_CONVERSIONS;
    return default_conversions;
}

bool mm40t_die_variant_broadcast(mm40t_die_variant_t variant)
{
    return variant == MM40T_DIE_VAR_BROADCAST;
}

const char *mm40t_die_variant_str(mm40t_die_variant_t variant)
{
    switch (variant) {
        case MM40T_DIE_VAR_LEGACY:      return "legacy";
        case MM40T_DIE_VAR_BROADCAST:   return "broadcast";
        case MM40T_DIE_VAR_LONG_SETTLE: return "long_settle";
        case MM40T_DIE_VAR_REARM:       return "rearm";
        case MM40T_DIE_VAR_STOCK:       return "stock";
        case MM40T_DIE_VAR_B_KEEP_A:    return "b_keep_a";
        case MM40T_DIE_VAR_B_KEEP_B:    return "b_keep_b";
        case MM40T_DIE_VAR_B_NOB9:      return "b_nob9";
        case MM40T_DIE_VAR_STOCK_D:     return "stock_d";
        default:                        return "unknown";
    }
}

bool mm40t_die_variant_parse(const char *name, mm40t_die_variant_t *out, bool *all)
{
    if (all) *all = false;
    if (!name || !name[0]) return false;
    if (strcmp(name, "all") == 0) {
        if (all) *all = true;
        if (out) *out = MM40T_DIE_VAR_LEGACY;
        return true;
    }
    for (int v = 0; v < MM40T_DIE_VAR_COUNT; v++) {
        if (strcmp(name, mm40t_die_variant_str((mm40t_die_variant_t)v)) == 0) {
            if (out) *out = (mm40t_die_variant_t)v;
            return true;
        }
    }
    return false;
}

const char *mm40t_die_ckpt_str(mm40t_die_ckpt_t ck)
{
    switch (ck) {
        case MM40T_DIE_CKPT_AFTER_A_SETUP:  return "afterASetup";
        case MM40T_DIE_CKPT_AFTER_A:        return "afterA";
        case MM40T_DIE_CKPT_AFTER_B_SETUP:  return "afterBSetup";
        case MM40T_DIE_CKPT_AFTER_B:        return "afterB";
        case MM40T_DIE_CKPT_AFTER_RESTORE:  return "afterRestore";
        case MM40T_DIE_CKPT_AFTER_B_FIRST:  return "afterBFirst";
        default:                            return "before";
    }
}

void mm40t_die_decode(const uint32_t *raw_a, const uint32_t *raw_b, uint8_t count,
                      bool timed_out, mm40t_die_decode_t *out)
{
    mm40t_die_decode_ex(raw_a, raw_b, count, timed_out, true, out);
}

void mm40t_die_decode_ex(const uint32_t *raw_a, const uint32_t *raw_b, uint8_t count,
                         bool timed_out, bool discard_first, mm40t_die_decode_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!raw_a || !raw_b || count < 2u || count > MM40T_DIE_MAX_CONVERSIONS) {
        out->status = MM40T_DIE_ST_TIMEOUT;
        return;
    }

    const uint8_t used = discard_first ? (uint8_t)(count - 1u) : count;
    out->used_count = used;
    out->raw_a = raw_a[count - 1u];
    out->raw_b = raw_b[count - 1u];

    uint32_t sum_a = 0u;
    uint32_t sum_b = 0u;
    uint8_t  ready_a = 0u;
    uint8_t  ready_b = 0u;
    bool     bus_glitch = false;

    /* Discard sample[0] of each series; average samples[1..count-1]. Stock variant keeps every sample. */
    for (uint8_t i = discard_first ? 1u : 0u; i < count; i++) {
        uint32_t va = raw_a[i];
        uint32_t vb = raw_b[i];
        if (va & MM40T_DIE_DATA_READY_BIT) ready_a++;
        if (vb & MM40T_DIE_DATA_READY_BIT) ready_b++;
        if (va == 0x00000000u || va == 0xFFFFFFFFu || vb == 0x00000000u || vb == 0xFFFFFFFFu) {
            bus_glitch = true;
        }
        sum_a += (va & MM40T_DIE_DV_MASK);
        sum_b += ((vb >> 16) & MM40T_DIE_DV_MASK);
    }

    uint32_t a = sum_a / used;
    uint32_t b = sum_b / used;
    int32_t  code = (int32_t)a + 16384 - (int32_t)((a + b) >> 1);
    float    celsius = (float)code * MM40T_DIE_CELSIUS_PER_CODE + MM40T_DIE_CELSIUS_AT_CODE_0;

    out->dv0_mean = (uint16_t)a;
    out->dv1_mean = (uint16_t)b;
    out->code     = code;
    out->ready_a  = ready_a;
    out->ready_b  = ready_b;

    if (timed_out) {
        out->valid  = false;
        out->status = MM40T_DIE_ST_TIMEOUT;
        out->temp_c = 0.0f;
        return;
    }
    if (ready_a != used || ready_b != used || bus_glitch) {
        out->valid  = false;
        out->status = MM40T_DIE_ST_NOT_READY;
        out->temp_c = 0.0f;
        return;
    }
    if (!isfinite(celsius) || celsius < MM40T_DIE_MIN_PLAUSIBLE_C || celsius > MM40T_DIE_MAX_PLAUSIBLE_C) {
        out->valid  = false;
        out->status = MM40T_DIE_ST_OUT_OF_RANGE;
        out->temp_c = 0.0f;
        return;
    }

    out->valid  = true;
    out->status = MM40T_DIE_ST_OK;
    out->temp_c = celsius;
}

const char *mm40t_die_status_str(mm40t_die_status_t st)
{
    switch (st) {
        case MM40T_DIE_ST_UNREAD:       return "unread";
        case MM40T_DIE_ST_OK:           return "ok";
        case MM40T_DIE_ST_NOT_READY:    return "not_ready";
        case MM40T_DIE_ST_TIMEOUT:      return "timeout";
        case MM40T_DIE_ST_OUT_OF_RANGE: return "out_of_range";
        case MM40T_DIE_ST_DISABLED:     return "disabled";
        default:                        return "unknown";
    }
}

void mm40t_die_sched_init(mm40t_die_sched_t *s, uint8_t chip_count, uint8_t addr_interval,
                          uint8_t conversions, uint32_t inter_chip_gap_ms)
{
    if (!s) return;
    memset(s, 0, sizeof(*s));
    if (chip_count > MM40T_DIE_MAX_CHIPS) chip_count = MM40T_DIE_MAX_CHIPS;
    s->enabled           = true;
    s->safety_use        = false; /* hard-disabled in 40t.7 */
    s->chip_count        = chip_count;
    s->addr_interval     = addr_interval ? addr_interval : 8u;
    s->conversions       = clamp_conversions(conversions);
    s->inter_chip_gap_ms = inter_chip_gap_ms;
    for (uint8_t i = 0; i < chip_count; i++) {
        s->chips[i].chip_idx  = i;
        s->chips[i].chip_addr = (uint8_t)(i * s->addr_interval);
        s->chips[i].status    = MM40T_DIE_ST_UNREAD;
    }
}

void mm40t_die_sched_set_enabled(mm40t_die_sched_t *s, bool enabled)
{
    if (!s) return;
    s->enabled    = enabled;
    s->safety_use = false; /* hard-disabled in 40t.7 */
    if (!enabled) {
        for (uint8_t i = 0; i < s->chip_count; i++) {
            s->chips[i].valid  = false;
            s->chips[i].status = MM40T_DIE_ST_DISABLED;
        }
    } else {
        for (uint8_t i = 0; i < s->chip_count; i++) {
            if (s->chips[i].status == MM40T_DIE_ST_DISABLED) {
                s->chips[i].status = MM40T_DIE_ST_UNREAD;
            }
        }
        s->next_poll_ms = 0u;
    }
}

bool mm40t_die_sched_next(mm40t_die_sched_t *s, uint64_t now_ms, uint8_t *out_chip, uint8_t *out_addr)
{
    if (!s || !s->enabled || s->chip_count == 0u) return false;
    if (s->next_poll_ms != 0u && now_ms < s->next_poll_ms) return false;
    uint8_t idx = s->next_chip % s->chip_count;
    if (out_chip) *out_chip = idx;
    if (out_addr) *out_addr = s->chips[idx].chip_addr;
    return true;
}

void mm40t_die_sched_record(mm40t_die_sched_t *s, uint8_t chip_idx,
                            const mm40t_die_decode_t *dec, uint64_t now_ms)
{
    if (!s || !dec || chip_idx >= s->chip_count) return;
    mm40t_die_chip_t *c = &s->chips[chip_idx];
    c->valid      = dec->valid;
    c->status     = dec->status;
    c->raw_a      = dec->raw_a;
    c->raw_b      = dec->raw_b;
    c->dv0_mean   = dec->dv0_mean;
    c->dv1_mean   = dec->dv1_mean;
    c->code       = dec->code;
    c->temp_c     = dec->temp_c;
    c->ready_a    = dec->ready_a;
    c->ready_b    = dec->ready_b;
    c->used_count = dec->used_count;
    c->updated_ms = now_ms;
    c->read_count++;
    if (!dec->valid) c->fail_count++;

    uint8_t next = (uint8_t)((chip_idx + 1u) % s->chip_count);
    if (next == 0u) {
        s->cycle_count++;
        s->last_cycle_ms = now_ms;
    }
    s->next_chip    = next;
    s->next_poll_ms = now_ms + (uint64_t)s->inter_chip_gap_ms;
}

void mm40t_die_sched_summary(const mm40t_die_sched_t *s, mm40t_die_summary_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->hottest_chip = -1;
    out->coolest_chip = -1;
    if (!s) return;
    out->total_chips = s->chip_count;
    if (!s->enabled) return;

    double sum = 0.0;
    for (uint8_t i = 0; i < s->chip_count; i++) {
        const mm40t_die_chip_t *c = &s->chips[i];
        if (!c->valid || c->status != MM40T_DIE_ST_OK) continue;
        if (out->valid_count == 0u || c->temp_c > out->hottest_c) {
            out->hottest_c    = c->temp_c;
            out->hottest_chip = (int8_t)i;
        }
        if (out->valid_count == 0u || c->temp_c < out->coolest_c) {
            out->coolest_c    = c->temp_c;
            out->coolest_chip = (int8_t)i;
        }
        sum += (double)c->temp_c;
        out->valid_count++;
    }
    if (out->valid_count > 0u) {
        out->avg_c = (float)(sum / (double)out->valid_count);
    }
}

bool mm40t_die_variant_discard_first(mm40t_die_variant_t variant)
{
    return variant != MM40T_DIE_VAR_STOCK;
}
