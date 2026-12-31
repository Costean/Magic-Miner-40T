// Costean OS - Magic Miner 40T per-chip BM1370 frequency tuning core (pure C11, host-testable).
// Our own implementation for ESP32-P4 / 30x BM1370 on one shared voltage rail.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MM40T_CHIPS_MAX                 30u
#define MM40T_CHIP_STEP_MHZ             6.25f
#define MM40T_CHIP_MIN_OFFSET_STEPS     (-24)   /* -150.00 MHz */
#define MM40T_CHIP_MAX_OFFSET_STEPS     (4)     /*  +25.00 MHz */
#define MM40T_CHIP_ABS_MIN_MHZ          200.0f
#define MM40T_CHIP_SOFT_CAP_MHZ         525.0f

/* Rolling stats windows */
#define MM40T_CHIPS_WIN_1M_SECS         60u
#define MM40T_CHIPS_WIN_10M_MINS        10u

/* Suggest / trial state machine constants (user-triggered only, never automatic) */
#define MM40T_SUGGEST_MIN_ERR_PCT       2.0f
#define MM40T_SUGGEST_TRIAL_S           60u
#define MM40T_SUGGEST_MAX_CHIPS         10u
#define MM40T_SUGGEST_MAX_DURATION_S    900u    /* 15 minutes */
#define MM40T_SUGGEST_MIN_ABS_DROP_PCT  0.5f    /* keep if error drops >= 0.5 pp */
#define MM40T_SUGGEST_MIN_REL_DROP      0.15f   /* OR >= 15% relative (and >= 0.25 pp) */
#define MM40T_SUGGEST_MIN_REL_ABS_PCT   0.25f

/* Safety fallback constants */
#define MM40T_CHIPS_FB_MAX_ABNORMAL     2u      /* > 2 abnormal restarts => disable offsets on boot */
#define MM40T_CHIPS_FB_STABLE_S         300u    /* 5 minutes of stable hashing disarms the guard */

/* NVS blob layout: 2-byte magic + 1-byte version + 1-byte count + 2-byte CRC16 + 30 int8 offset_steps = 36 bytes */
#define MM40T_CHIPS_NVS_BLOB_LEN        (6u + MM40T_CHIPS_MAX)
#define MM40T_CHIPS_FB_BLOB_LEN         8u

/* --- Frequency clamp & step helpers --- */

float   mm40t_chip_snap_mhz(float mhz);
void    mm40t_chip_freq_bounds(float global_mhz, float *out_min_mhz, float *out_max_mhz);
float   mm40t_chip_clamp_freq(float target_mhz, float global_mhz);
float   mm40t_chip_step_freq(float current_mhz, int dir, float global_mhz);
int8_t  mm40t_chip_freq_to_offset_steps(float target_mhz, float global_mhz);
float   mm40t_chip_offset_steps_to_freq(int8_t offset_steps, float global_mhz);
bool    mm40t_chips_any_nonzero(const int8_t *offset_steps, uint8_t count);

/* --- Rolling 1-minute & 10-minute per-chip stats --- */

typedef struct {
    float    total_1s[MM40T_CHIPS_WIN_1M_SECS];
    float    err_1s[MM40T_CHIPS_WIN_1M_SECS];
    uint8_t  idx_1s;
    uint8_t  filled_1s;

    float    total_1m[MM40T_CHIPS_WIN_10M_MINS];
    float    err_1m[MM40T_CHIPS_WIN_10M_MINS];
    uint8_t  idx_1m;
    uint8_t  filled_1m;

    float    cur_min_total;
    float    cur_min_err;
    uint8_t  cur_min_secs;

    float    last_total_ghs;
    float    last_err_ghs;
    uint32_t nonces;
} mm40t_chip_stat_t;

typedef struct {
    mm40t_chip_stat_t chips[MM40T_CHIPS_MAX];
    uint8_t           chip_count;
    uint32_t          total_samples;
} mm40t_chips_stats_t;

typedef struct {
    float    err_1m_pct;
    float    err_10m_pct;
    float    hashrate_ghs;
    float    hash_share_pct;
    uint32_t nonces;
    float    nonce_share_pct;
} mm40t_chip_snapshot_t;

void mm40t_chips_stats_init(mm40t_chips_stats_t *st, uint8_t chip_count);
void mm40t_chips_stats_reset(mm40t_chips_stats_t *st);
void mm40t_chips_stats_sample(mm40t_chips_stats_t *st, const float *total_ghs, const float *err_ghs, uint8_t count);
void mm40t_chips_stats_add_nonce(mm40t_chips_stats_t *st, uint8_t chip);
void mm40t_chips_stats_snapshot(const mm40t_chips_stats_t *st, uint8_t chip, mm40t_chip_snapshot_t *out);
float mm40t_chips_stats_chain_err_1m(const mm40t_chips_stats_t *st);
float mm40t_chips_stats_chain_err_10m(const mm40t_chips_stats_t *st);

/* --- User-triggered Suggest / Trial state machine --- */

typedef enum {
    MM40T_SUGGEST_IDLE = 0,
    MM40T_SUGGEST_TRIAL,
    MM40T_SUGGEST_DONE,
    MM40T_SUGGEST_STOPPED,
} mm40t_suggest_state_t;

typedef enum {
    MM40T_SUGGEST_ACT_NONE = 0,
    MM40T_SUGGEST_ACT_APPLY_CHIP,   /* Apply act_chip -> act_offset_steps (and save if act_save) */
    MM40T_SUGGEST_ACT_SAVE_ONLY,    /* Trial kept: persist current offsets */
} mm40t_suggest_act_kind_t;

typedef struct {
    mm40t_suggest_act_kind_t kind;
    uint8_t                  chip;
    int8_t                   offset_steps;
    bool                     save_nvs;
} mm40t_suggest_action_t;

typedef struct {
    mm40t_suggest_state_t state;
    uint8_t               chip_count;
    uint32_t              tried_mask;
    uint32_t              started_at_s;
    uint32_t              trial_end_s;
    int8_t                active_chip;        /* -1 when none */
    int8_t                prev_offset_steps;
    int8_t                trial_offset_steps;
    float                 baseline_err_pct;
    uint8_t               chips_tried;
    uint8_t               chips_kept;
    uint8_t               chips_reverted;
    int8_t                last_chip;          /* -1 when none */
    float                 last_before_pct;
    float                 last_after_pct;
    char                  last_result[16];    /* "", "kept", "reverted", "stopped" */
    char                  done_reason[32];    /* "", "no_candidates", "chip_cap", "time_cap", "stopped" */
} mm40t_suggest_t;

void mm40t_suggest_init(mm40t_suggest_t *sg, uint8_t chip_count);
bool mm40t_suggest_improved(float baseline_err_pct, float trial_err_pct);
const char *mm40t_suggest_state_str(mm40t_suggest_state_t st);

/* Start a user-triggered suggest run. Picks the first candidate immediately. */
bool mm40t_suggest_start(mm40t_suggest_t *sg, uint32_t now_s, float global_mhz,
                         int8_t *offset_steps, const mm40t_chips_stats_t *stats,
                         mm40t_suggest_action_t *out_act);

/* Tick once per second while state == MM40T_SUGGEST_TRIAL.
 * May emit up to 2 actions on a trial transition (e.g., revert current chip AND start next chip). */
uint8_t mm40t_suggest_tick(mm40t_suggest_t *sg, uint32_t now_s, float global_mhz,
                           int8_t *offset_steps, const mm40t_chips_stats_t *stats,
                           mm40t_suggest_action_t out_acts[2]);

/* Stop an active suggest run; reverts the currently-trialing chip if in TRIAL. */
bool mm40t_suggest_stop(mm40t_suggest_t *sg, int8_t *offset_steps, mm40t_suggest_action_t *out_act);

/* --- NVS encoding / decoding --- */

size_t mm40t_chips_encode_nvs(const int8_t *offset_steps, uint8_t count, uint8_t *buf, size_t buf_len);
bool   mm40t_chips_decode_nvs(const uint8_t *buf, size_t buf_len, int8_t *out_offset_steps, uint8_t max_count, uint8_t *out_count);

/* --- Safety fallback state machine --- */

typedef struct {
    uint8_t abnormal_boots;
    uint8_t armed;
    uint8_t fallback_disabled;
    uint8_t last_reset_reason;
} mm40t_chips_fallback_t;

void   mm40t_chips_fb_init(mm40t_chips_fallback_t *fb);
void   mm40t_chips_fb_on_boot(mm40t_chips_fallback_t *fb, bool abnormal_reset, uint8_t reset_reason);
void   mm40t_chips_fb_on_apply(mm40t_chips_fallback_t *fb, bool any_nonzero_offsets);
void   mm40t_chips_fb_on_stable(mm40t_chips_fallback_t *fb);
void   mm40t_chips_fb_clear(mm40t_chips_fallback_t *fb);
size_t mm40t_chips_fb_encode(const mm40t_chips_fallback_t *fb, uint8_t *buf, size_t buf_len);
bool   mm40t_chips_fb_decode(const uint8_t *buf, size_t buf_len, mm40t_chips_fallback_t *fb);

#ifdef __cplusplus
}
#endif
