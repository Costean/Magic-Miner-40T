// Costean OS - Magic Miner 40T BM1370 per-chip die temperature core (pure C, host-testable).
//
// Method: BM1370 on-chip ADC die temperature sequence (registers 0xB8..0xBB setup/trigger,
// 0xBD data out, restoring 0xB9 = 0x00004480 after each chip), documented by GPTechinno/bm13xx-rs
// (GPL-3.0-or-later, bm1370 crate). Written from scratch for Costean OS.
//
// DISPLAY-ONLY & EXPERIMENTAL in 40t.7: readings must NEVER drive thermal shutdown, fan control,
// or frequency throttling until validated against live hardware measurements.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MM40T_DIE_MAX_CHIPS            30
#define MM40T_DIE_MAX_CONVERSIONS      21
#define MM40T_DIE_DEFAULT_CONVERSIONS  21
#define MM40T_DIE_DEFAULT_GAP_MS       500u

/* BM1370 ADC registers */
#define MM40T_DIE_REG_ADC_CTRL0        0xB8u
#define MM40T_DIE_REG_ADC_CTRL1        0xB9u
#define MM40T_DIE_REG_ADC_CTRL2        0xBAu
#define MM40T_DIE_REG_ADC_CTRL3        0xBBu
#define MM40T_DIE_REG_ADC_DATAOUT      0xBDu

/* BM1370 ADC register payloads */
#define MM40T_DIE_ADC_CTRL0_A_SETUP    0x238C000Du
#define MM40T_DIE_ADC_CTRL0_A_START    0x23AC000Du
#define MM40T_DIE_ADC_CTRL0_B_SETUP    0x238CE00Du
#define MM40T_DIE_ADC_CTRL0_B_START    0x23ACE00Du
#define MM40T_DIE_ADC_CTRL1_B_SETUP    0x3F0141AFu
#define MM40T_DIE_ADC_CTRL1_CONVERT    0x3F4141AFu
#define MM40T_DIE_ADC_CTRL1_RESTORE    0x00004480u
#define MM40T_DIE_ADC_CTRL2_VAL        0x00040010u
#define MM40T_DIE_ADC_CTRL3_VAL        0x03340E80u

/* 0xBD result bitfields */
#define MM40T_DIE_DATA_READY_BIT       0x80000000u
#define MM40T_DIE_DV_MASK              0x7FFFu

/* Conversion constants (BM1370 ADC die temp) */
#define MM40T_DIE_CELSIUS_PER_CODE     0.0309f
#define MM40T_DIE_CELSIUS_AT_CODE_0    (-769.25f)
#define MM40T_DIE_MIN_PLAUSIBLE_C      (-40.0f)
#define MM40T_DIE_MAX_PLAUSIBLE_C      150.0f

/* Delays (ms) */
#define MM40T_DIE_SETUP_DELAY_MS       20u
#define MM40T_DIE_CONV_DELAY_MS        60u

typedef enum {
    MM40T_DIE_STEP_WRITE = 0,
    MM40T_DIE_STEP_READ  = 1,
} mm40t_die_step_kind_t;

typedef struct {
    mm40t_die_step_kind_t kind;
    uint8_t  reg_addr;
    uint32_t value;       /* for WRITE */
    uint16_t delay_ms;    /* wait after this step */
    uint8_t  series;      /* 0 = A (DV0), 1 = B (DV1), for READ */
    uint8_t  sample_idx;  /* 0..conversions-1, for READ */
    uint8_t  checkpoint;  /* 40t.8: mm40t_die_ckpt_t, read back 0xB8..0xBC after this step (diagnostic capture) */
} mm40t_die_step_t;

/* 40t.8 diagnostic phase-B variants (capture only; background polling always uses LEGACY = 40t.7 sequence). */
typedef enum {
    MM40T_DIE_VAR_LEGACY = 0,    /* exact 40t.7 / bm13xx-rs sequence, per-chip writes */
    MM40T_DIE_VAR_BROADCAST,     /* same sequence, every write sent as a broadcast (as the stock S21 bmminer does) */
    MM40T_DIE_VAR_LONG_SETTLE,   /* phase-B set-up settle 250 ms (was 20), phase-B conversions 150 ms apart (was 60) */
    MM40T_DIE_VAR_REARM,         /* phase B: clear the start bit (0x238CE00D) before every start write (0x23ACE00D) */
    MM40T_DIE_VAR_STOCK,         /* stock S21 bmminer timing: 2 conversions per phase, 100 ms apart, no sample discarded */
    MM40T_DIE_VAR_B_KEEP_A,      /* 40t.9: phase-B samples write B9 = 0x3F0141AF (phase-B setup value, convert bit clear) */
    MM40T_DIE_VAR_B_KEEP_B,      /* 40t.9: phase-B samples rewrite B8 = 0x238CE00D before B8 = 0x23ACE00D, B9 = 0x3F4141AF */
    MM40T_DIE_VAR_B_NOB9,        /* 40t.9: phase-B samples write only B8 = 0x23ACE00D, then read 0xBD (no B9 write) */
    MM40T_DIE_VAR_STOCK_D,       /* 40t.9: stock timing, 3 conversions per phase, first discarded */
    MM40T_DIE_VAR_COUNT
} mm40t_die_variant_t;

/* 40t.8 register readback checkpoints */
typedef enum {
    MM40T_DIE_CKPT_NONE = 0,
    MM40T_DIE_CKPT_AFTER_A_SETUP,
    MM40T_DIE_CKPT_AFTER_A,
    MM40T_DIE_CKPT_AFTER_B_SETUP,
    MM40T_DIE_CKPT_AFTER_B,
    MM40T_DIE_CKPT_AFTER_RESTORE,
    MM40T_DIE_CKPT_AFTER_B_FIRST,   /* 40t.9: after the first phase-B 0xBD read */
    MM40T_DIE_CKPT_COUNT
} mm40t_die_ckpt_t;

#define MM40T_DIE_REG_ADC_CTRL4        0xBCu
#define MM40T_DIE_LONG_B_SETUP_DELAY_MS 250u
#define MM40T_DIE_LONG_B_CONV_DELAY_MS  150u
#define MM40T_DIE_REARM_DELAY_MS       5u
#define MM40T_DIE_STOCK_CONVERSIONS    2u
#define MM40T_DIE_STOCK_CONV_DELAY_MS  100u
#define MM40T_DIE_STOCK_D_CONVERSIONS  3u
/* 0xB9 convert bit: 0x3F4141AF = 0x3F0141AF | 0x00400000 (bit 22) */
#define MM40T_DIE_ADC_CTRL1_CONVERT_BIT 0x00400000u
/* 40t.9: variants run by "all": legacy + b_keep_a, b_keep_b, b_nob9, stock_d (NOT broadcast, long_settle, rearm, stock). */
#define MM40T_DIE_ALL_MASK  ((1u << MM40T_DIE_VAR_LEGACY) | (1u << MM40T_DIE_VAR_B_KEEP_A) | (1u << MM40T_DIE_VAR_B_KEEP_B) | (1u << MM40T_DIE_VAR_B_NOB9) | (1u << MM40T_DIE_VAR_STOCK_D))

typedef enum {
    MM40T_DIE_ST_UNREAD = 0,
    MM40T_DIE_ST_OK,
    MM40T_DIE_ST_NOT_READY,
    MM40T_DIE_ST_TIMEOUT,
    MM40T_DIE_ST_OUT_OF_RANGE,
    MM40T_DIE_ST_DISABLED,
} mm40t_die_status_t;

typedef struct {
    bool               valid;
    mm40t_die_status_t status;
    uint32_t           raw_a;       /* representative last 0xBD sample from series A */
    uint32_t           raw_b;       /* representative last 0xBD sample from series B */
    uint16_t           dv0_mean;    /* averaged DV0 (bits 14:0) over samples[1..n-1] */
    uint16_t           dv1_mean;    /* averaged DV1 (bits 30:16) over samples[1..n-1] */
    int32_t            code;        /* dv0_mean + 16384 - ((dv0_mean + dv1_mean) >> 1) */
    float              temp_c;      /* decoded Celsius when valid, else 0.0f */
    uint8_t            ready_a;     /* count of used series-A samples with bit 31 set */
    uint8_t            ready_b;     /* count of used series-B samples with bit 31 set */
    uint8_t            used_count;  /* samples averaged per series (conversions - 1) */
} mm40t_die_decode_t;

typedef struct {
    uint8_t            chip_idx;
    uint8_t            chip_addr;
    bool               valid;
    mm40t_die_status_t status;
    uint32_t           raw_a;
    uint32_t           raw_b;
    uint16_t           dv0_mean;
    uint16_t           dv1_mean;
    int32_t            code;
    float              temp_c;
    uint8_t            ready_a;
    uint8_t            ready_b;
    uint8_t            used_count;
    uint64_t           updated_ms;
    uint32_t           read_count;
    uint32_t           fail_count;
} mm40t_die_chip_t;

typedef struct {
    bool               enabled;         /* display polling toggle (default true) */
    bool               safety_use;      /* hard-disabled (always false in 40t.7) */
    uint8_t            chip_count;
    uint8_t            addr_interval;
    uint8_t            conversions;
    uint32_t           inter_chip_gap_ms;
    uint8_t            next_chip;
    uint64_t           next_poll_ms;
    uint32_t           cycle_count;
    uint64_t           last_cycle_ms;
    mm40t_die_chip_t   chips[MM40T_DIE_MAX_CHIPS];
} mm40t_die_sched_t;

typedef struct {
    uint8_t  total_chips;
    uint8_t  valid_count;
    int8_t   hottest_chip;   /* -1 if none valid */
    int8_t   coolest_chip;   /* -1 if none valid */
    float    hottest_c;
    float    coolest_c;
    float    avg_c;
} mm40t_die_summary_t;

/* Total step count for a full single-chip read with the given conversions count. */
size_t mm40t_die_seq_len(uint8_t conversions);

/* Generate step 'step' (0..mm40t_die_seq_len-1). Returns false when sequence is finished or invalid. */
bool mm40t_die_seq_step(size_t step, uint8_t conversions, mm40t_die_step_t *out);

/* 40t.8: same, for a diagnostic variant. LEGACY gives exactly the 40t.7 sequence. */
size_t mm40t_die_seq_len_variant(uint8_t conversions, mm40t_die_variant_t variant);
bool mm40t_die_seq_step_variant(size_t step, uint8_t conversions, mm40t_die_variant_t variant, mm40t_die_step_t *out);
/* True if this variant sends its writes as broadcasts. */
bool mm40t_die_variant_broadcast(mm40t_die_variant_t variant);
const char *mm40t_die_variant_str(mm40t_die_variant_t variant);
/* Parse "legacy", "broadcast", "long_settle", "rearm", "stock", "b_keep_a", "b_keep_b", "b_nob9", "stock_d", "all". Returns false if unknown. *all set for "all". */
/* Conversions a variant uses: STOCK always 2, others the scheduler default (21). */
uint8_t mm40t_die_variant_conversions(mm40t_die_variant_t variant, uint8_t default_conversions);
bool mm40t_die_variant_parse(const char *name, mm40t_die_variant_t *out, bool *all);
const char *mm40t_die_ckpt_str(mm40t_die_ckpt_t ck);
/* True if the variant averages every sample (stock only); others discard sample 0 of each phase. */
bool mm40t_die_variant_discard_first(mm40t_die_variant_t variant);

/* Decode two series of 0xBD raw readings (each of length 'count', >= 2).
 * If any read timed out, pass timed_out = true to record MM40T_DIE_ST_TIMEOUT while preserving raw words. */
void mm40t_die_decode(const uint32_t *raw_a, const uint32_t *raw_b, uint8_t count,
                      bool timed_out, mm40t_die_decode_t *out);
/* 40t.8: same decode; discard_first=false averages every sample (stock variant, which keeps both conversions). */
void mm40t_die_decode_ex(const uint32_t *raw_a, const uint32_t *raw_b, uint8_t count,
                         bool timed_out, bool discard_first, mm40t_die_decode_t *out);

const char *mm40t_die_status_str(mm40t_die_status_t st);

/* Scheduler state machine (round-robin, non-disruptive) */
void mm40t_die_sched_init(mm40t_die_sched_t *s, uint8_t chip_count, uint8_t addr_interval,
                          uint8_t conversions, uint32_t inter_chip_gap_ms);

/* Toggle display polling. safety_use remains hard-disabled regardless. */
void mm40t_die_sched_set_enabled(mm40t_die_sched_t *s, bool enabled);

/* Returns true and writes chip index + chip address when it is time to poll the next chip. */
bool mm40t_die_sched_next(mm40t_die_sched_t *s, uint64_t now_ms, uint8_t *out_chip, uint8_t *out_addr);

/* Record the completed read for chip_idx and schedule the next chip after inter_chip_gap_ms. */
void mm40t_die_sched_record(mm40t_die_sched_t *s, uint8_t chip_idx,
                            const mm40t_die_decode_t *dec, uint64_t now_ms);

/* Compute hottest / coolest / average across currently valid chips. */
void mm40t_die_sched_summary(const mm40t_die_sched_t *s, mm40t_die_summary_t *out);

#ifdef __cplusplus
}
#endif
