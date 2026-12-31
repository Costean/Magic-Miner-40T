// Costean OS - Magic Miner 40T per-chip BM1370 frequency tuning runtime manager.
#include "mm40t_chips.h"
#include "mm40t_chips_core.h"

#include "bm1370.h"
#include "costean/boot_guard_logic.h"
#include "global_state.h"
#include "mm40t_power.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "mm40t_chips";

#define NVS_NS_MM40T          "mm40t"
#define NVS_KEY_CHIP_OFFS     "chip_offs"
#define NVS_KEY_CHIP_FB       "chip_fb"

#define BOOT_STABLE_SECS      15u    /* wait 15 s of active hashing before reapplying saved offsets */
#define RAMP_STEP_DELAY_MS    100u   /* 100 ms per 6.25 MHz single-chip ramp step */

static SemaphoreHandle_t        s_lock;
static bool                     s_inited;
static uint8_t                  s_chip_count = MM40T_CHIPS_MAX;
static int8_t                   s_offsets[MM40T_CHIPS_MAX];
static float                    s_hw_freq[MM40T_CHIPS_MAX]; /* last frequency written to each chip */
static float                    s_global_mhz = 500.0f;
static uint32_t                 s_apply_mask = 0;           /* chips pending a single-chip PLL ramp */
static bool                     s_reapply_pending = false;  /* reapply all non-zero offsets once stable */
static uint32_t                 s_hash_stable_secs = 0;
static uint32_t                 s_offsets_applied_at_s = 0; /* uptime_s when non-zero offsets were applied */
static bool                     s_offsets_active = false;
static mm40t_chips_stats_t     *s_stats = NULL;             /* PSRAM-backed rolling 1m/10m stats */
static mm40t_suggest_t          s_suggest;
static mm40t_chips_fallback_t   s_fb;
static volatile uint32_t        s_nonce_pending[MM40T_CHIPS_MAX];

static uint32_t now_s(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000000LL);
}

static bool hardware_ready(const GlobalState *gs)
{
    return gs && gs->ASIC_initalized && gs->POWER_MANAGEMENT_MODULE.frequency_value > 100.0f;
}

static void save_offsets_nvs(const int8_t *offs, uint8_t count)
{
    uint8_t blob[MM40T_CHIPS_NVS_BLOB_LEN];
    size_t len = mm40t_chips_encode_nvs(offs, count, blob, sizeof(blob));
    if (len == 0) return;
    nvs_handle_t h;
    if (nvs_open(NVS_NS_MM40T, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, NVS_KEY_CHIP_OFFS, blob, len);
    nvs_commit(h);
    nvs_close(h);
}

static void load_offsets_nvs(int8_t *offs, uint8_t count)
{
    memset(offs, 0, count);
    nvs_handle_t h;
    if (nvs_open(NVS_NS_MM40T, NVS_READONLY, &h) != ESP_OK) return;
    uint8_t blob[MM40T_CHIPS_NVS_BLOB_LEN];
    size_t len = sizeof(blob);
    esp_err_t err = nvs_get_blob(h, NVS_KEY_CHIP_OFFS, blob, &len);
    nvs_close(h);
    if (err == ESP_OK) {
        uint8_t decoded_cnt = 0;
        if (!mm40t_chips_decode_nvs(blob, len, offs, count, &decoded_cnt)) {
            ESP_LOGW(TAG, "Saved per-chip offsets failed validation; using stock (0)");
            memset(offs, 0, count);
        }
    }
}

static void save_fb_nvs(const mm40t_chips_fallback_t *fb)
{
    uint8_t blob[MM40T_CHIPS_FB_BLOB_LEN];
    size_t len = mm40t_chips_fb_encode(fb, blob, sizeof(blob));
    if (len == 0) return;
    nvs_handle_t h;
    if (nvs_open(NVS_NS_MM40T, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, NVS_KEY_CHIP_FB, blob, len);
    nvs_commit(h);
    nvs_close(h);
}

static void load_fb_nvs(mm40t_chips_fallback_t *fb)
{
    mm40t_chips_fb_init(fb);
    nvs_handle_t h;
    if (nvs_open(NVS_NS_MM40T, NVS_READONLY, &h) != ESP_OK) return;
    uint8_t blob[MM40T_CHIPS_FB_BLOB_LEN];
    size_t len = sizeof(blob);
    esp_err_t err = nvs_get_blob(h, NVS_KEY_CHIP_FB, blob, &len);
    nvs_close(h);
    if (err == ESP_OK) {
        if (!mm40t_chips_fb_decode(blob, len, fb)) {
            mm40t_chips_fb_init(fb);
        }
    }
}

/* Ramp a single chip smoothly in 6.25 MHz steps from cur_mhz to target_mhz. */
static float ramp_one_chip(uint8_t chip, float cur_mhz, float target_mhz)
{
    uint8_t interval = BM1370_get_address_interval();
    if (interval == 0) interval = 8;
    uint8_t chip_addr = (uint8_t)(chip * interval);

    float cur = mm40t_chip_snap_mhz(cur_mhz);
    float tgt = mm40t_chip_snap_mhz(target_mhz);
    if (fabsf(cur - tgt) < 0.01f) {
        return cur;
    }

    float actual = cur;
    int max_steps = 40;
    while (fabsf(cur - tgt) >= 0.01f && max_steps-- > 0) {
        if (tgt > cur) {
            cur += MM40T_CHIP_STEP_MHZ;
            if (cur > tgt) cur = tgt;
        } else {
            cur -= MM40T_CHIP_STEP_MHZ;
            if (cur < tgt) cur = tgt;
        }
        actual = BM1370_send_chip_hash_frequency(chip_addr, cur);
        if (fabsf(cur - tgt) >= 0.01f) {
            vTaskDelay(pdMS_TO_TICKS(RAMP_STEP_DELAY_MS));
        }
    }
    return actual;
}

static void chips_task(void *arg)
{
    GlobalState *gs = (GlobalState *)arg;
    float tot_buf[MM40T_CHIPS_MAX];
    float err_buf[MM40T_CHIPS_MAX];

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));

        bool ready = hardware_ready(gs);
        float cur_global = ready ? gs->POWER_MANAGEMENT_MODULE.frequency_value : s_global_mhz;
        uint32_t t_now = now_s();

        /* 1. Sample per-chip hashrate & HW error rate from HASHRATE_MONITOR_MODULE */
        bool sampled = false;
        if (ready && gs->HASHRATE_MONITOR_MODULE.is_initialized && gs->HASHRATE_MONITOR_MODULE.total_measurement &&
            gs->HASHRATE_MONITOR_MODULE.error_measurement) {
            int n = gs->DEVICE_CONFIG.family.asic_count;
            if (n > (int)MM40T_CHIPS_MAX) n = (int)MM40T_CHIPS_MAX;
            pthread_mutex_lock(&gs->HASHRATE_MONITOR_MODULE.lock);
            for (int i = 0; i < n; i++) {
                tot_buf[i] = gs->HASHRATE_MONITOR_MODULE.total_measurement[i].hashrate;
                err_buf[i] = gs->HASHRATE_MONITOR_MODULE.error_measurement[i].hashrate;
            }
            pthread_mutex_unlock(&gs->HASHRATE_MONITOR_MODULE.lock);
            sampled = true;
        }

        /* Drain pending nonce counts and update rolling stats + state machines under lock */
        uint32_t to_apply_mask = 0;
        float    to_apply_from[MM40T_CHIPS_MAX];
        float    to_apply_to[MM40T_CHIPS_MAX];
        bool     need_save_offsets = false;
        bool     need_save_fb = false;
        int8_t   offs_copy[MM40T_CHIPS_MAX];
        mm40t_chips_fallback_t fb_copy;

        xSemaphoreTake(s_lock, portMAX_DELAY);

        if (ready) {
            s_global_mhz = cur_global;
        }

        for (uint8_t i = 0; i < s_chip_count; i++) {
            uint32_t nc = s_nonce_pending[i];
            if (nc > 0) {
                s_nonce_pending[i] = 0;
                s_stats->chips[i].nonces += nc;
            }
        }

        if (sampled) {
            mm40t_chips_stats_sample(s_stats, tot_buf, err_buf, s_chip_count);
        }

        bool hashing_ok = ready && gs->SYSTEM_MODULE.current_hashrate > 1.0f;
        if (hashing_ok) {
            if (s_hash_stable_secs < 1000000u) s_hash_stable_secs++;
        } else {
            s_hash_stable_secs = 0;
        }

        /* 2. Boot / global-change reapply once hashing is stable for BOOT_STABLE_SECS */
        if (s_reapply_pending && hashing_ok && s_hash_stable_secs >= BOOT_STABLE_SECS) {
            s_reapply_pending = false;
            if (!s_fb.fallback_disabled && mm40t_chips_any_nonzero(s_offsets, s_chip_count)) {
                for (uint8_t i = 0; i < s_chip_count; i++) {
                    if (s_offsets[i] != 0) {
                        s_apply_mask |= (1u << i);
                    }
                }
                ESP_LOGI(TAG, "Hashing stable (%us): reapplying saved per-chip frequency offsets",
                         (unsigned)s_hash_stable_secs);
            }
        }

        /* 3. Tick user-triggered Suggest state machine (NEVER starts automatically) */
        if (ready && s_suggest.state == MM40T_SUGGEST_TRIAL) {
            mm40t_suggest_action_t acts[2];
            uint8_t n_acts = mm40t_suggest_tick(&s_suggest, t_now, s_global_mhz, s_offsets, s_stats, acts);
            for (uint8_t a = 0; a < n_acts; a++) {
                if (acts[a].kind == MM40T_SUGGEST_ACT_APPLY_CHIP) {
                    s_apply_mask |= (1u << acts[a].chip);
                }
                if (acts[a].save_nvs) {
                    need_save_offsets = true;
                }
            }
        }

        /* 4. Check 5-minute stability disarm for safety fallback */
        if (s_offsets_active && s_fb.armed && hashing_ok &&
            t_now >= s_offsets_applied_at_s && (t_now - s_offsets_applied_at_s) >= MM40T_CHIPS_FB_STABLE_S) {
            mm40t_chips_fb_on_stable(&s_fb);
            need_save_fb = true;
            ESP_LOGI(TAG, "Per-chip offsets stable for %us: safety fallback disarmed", (unsigned)MM40T_CHIPS_FB_STABLE_S);
        }

        /* 5. Extract any pending chip PLL writes to perform outside s_lock */
        if (ready && s_apply_mask != 0) {
            to_apply_mask = s_apply_mask;
            s_apply_mask = 0;
            for (uint8_t i = 0; i < s_chip_count; i++) {
                if (to_apply_mask & (1u << i)) {
                    to_apply_from[i] = (s_hw_freq[i] > 100.0f) ? s_hw_freq[i] : s_global_mhz;
                    to_apply_to[i]   = mm40t_chip_offset_steps_to_freq(s_offsets[i], s_global_mhz);
                }
            }
            bool any_nz = mm40t_chips_any_nonzero(s_offsets, s_chip_count);
            if (any_nz && !s_fb.armed) {
                mm40t_chips_fb_on_apply(&s_fb, true);
                s_offsets_applied_at_s = t_now;
                s_offsets_active = true;
                need_save_fb = true;
            } else if (!any_nz) {
                s_offsets_active = false;
                if (s_fb.armed) {
                    mm40t_chips_fb_on_apply(&s_fb, false);
                    need_save_fb = true;
                }
            }
        }

        if (need_save_offsets) memcpy(offs_copy, s_offsets, s_chip_count);
        if (need_save_fb)      fb_copy = s_fb;

        xSemaphoreGive(s_lock);

        /* Persist NVS outside mutex */
        if (need_save_fb)      save_fb_nvs(&fb_copy);
        if (need_save_offsets) save_offsets_nvs(offs_copy, s_chip_count);

        /* Perform single-chip PLL ramps outside mutex */
        if (to_apply_mask != 0) {
            for (uint8_t i = 0; i < s_chip_count; i++) {
                if (to_apply_mask & (1u << i)) {
                    if (!hardware_ready(gs)) break;
                    float actual = ramp_one_chip(i, to_apply_from[i], to_apply_to[i]);
                    xSemaphoreTake(s_lock, portMAX_DELAY);
                    s_hw_freq[i] = actual;
                    xSemaphoreGive(s_lock);
                }
            }
        }
    }
}

void mm40t_chips_start(GlobalState *gs)
{
    if (s_inited) return;
    s_lock = xSemaphoreCreateMutex();
    s_stats = (mm40t_chips_stats_t *)heap_caps_calloc(1, sizeof(mm40t_chips_stats_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_stats) s_stats = (mm40t_chips_stats_t *)calloc(1, sizeof(mm40t_chips_stats_t));

    if (gs && gs->DEVICE_CONFIG.family.asic_count > 0 && gs->DEVICE_CONFIG.family.asic_count <= MM40T_CHIPS_MAX) {
        s_chip_count = (uint8_t)gs->DEVICE_CONFIG.family.asic_count;
    } else {
        s_chip_count = MM40T_CHIPS_MAX;
    }

    mm40t_chips_stats_init(s_stats, s_chip_count);
    mm40t_suggest_init(&s_suggest, s_chip_count);
    load_offsets_nvs(s_offsets, s_chip_count);
    load_fb_nvs(&s_fb);

    int rr = (int)esp_reset_reason();
    bool abnormal = bg_reason_unexpected(rr, BG_PHASE_RUNNING);
    uint8_t prev_abn = s_fb.abnormal_boots;
    uint8_t prev_fb  = s_fb.fallback_disabled;
    uint8_t prev_arm = s_fb.armed;
    mm40t_chips_fb_on_boot(&s_fb, abnormal, (uint8_t)rr);
    if (s_fb.abnormal_boots != prev_abn || s_fb.fallback_disabled != prev_fb || s_fb.armed != prev_arm) {
        save_fb_nvs(&s_fb);
    }

    if (s_fb.fallback_disabled) {
        ESP_LOGW(TAG, "Per-chip frequency offsets DISABLED by safety fallback (%u abnormal restarts within 5 min)",
                 (unsigned)s_fb.abnormal_boots);
    } else if (mm40t_chips_any_nonzero(s_offsets, s_chip_count)) {
        s_reapply_pending = true;
        ESP_LOGI(TAG, "Loaded saved per-chip frequency offsets; will reapply after %us of stable hashing",
                 (unsigned)BOOT_STABLE_SECS);
    } else {
        ESP_LOGI(TAG, "Per-chip frequency manager ready (stock offsets, 0 writes)");
    }

    s_inited = true;
    if (xTaskCreate(chips_task, "mm40t_chips", 4096, (void *)gs, 3, NULL) != pdPASS) {
        ESP_LOGE(TAG, "Failed to create mm40t_chips task");
    }
}

void mm40t_chips_on_nonce(uint8_t asic_nr)
{
    if (!s_inited || asic_nr >= MM40T_CHIPS_MAX) return;
    s_nonce_pending[asic_nr]++;
}

void mm40t_chips_on_global_freq_changed(float global_mhz)
{
    if (!s_inited) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_global_mhz = global_mhz;
    for (uint8_t i = 0; i < s_chip_count; i++) {
        s_hw_freq[i] = global_mhz;
    }
    s_apply_mask = 0;
    s_hash_stable_secs = 0;
    if (!s_fb.fallback_disabled && mm40t_chips_any_nonzero(s_offsets, s_chip_count)) {
        s_reapply_pending = true;
    }
    xSemaphoreGive(s_lock);
}

void mm40t_chips_on_hashboard_off(void)
{
    if (!s_inited) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_apply_mask = 0;
    s_hash_stable_secs = 0;
    s_offsets_active = false;
    if (s_suggest.state == MM40T_SUGGEST_TRIAL) {
        mm40t_suggest_action_t dummy;
        mm40t_suggest_stop(&s_suggest, s_offsets, &dummy);
    }
    xSemaphoreGive(s_lock);
}

static double r2(float v)
{
    return floor((double)v * 100.0 + 0.5) / 100.0;
}

cJSON *mm40t_chips_status_json(GlobalState *gs)
{
    cJSON *root = cJSON_CreateObject();
    if (!s_inited || !s_stats) {
        cJSON_AddBoolToObject(root, "ready", false);
        return root;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);

    float global_mhz = (gs && gs->POWER_MANAGEMENT_MODULE.frequency_value > 100.0f)
                       ? gs->POWER_MANAGEMENT_MODULE.frequency_value
                       : s_global_mhz;
    float min_mhz = 0.0f, max_mhz = 0.0f;
    mm40t_chip_freq_bounds(global_mhz, &min_mhz, &max_mhz);

    cJSON_AddBoolToObject(root, "ready", hardware_ready(gs));
    cJSON_AddNumberToObject(root, "chipCount", s_chip_count);
    cJSON_AddNumberToObject(root, "globalFreqMhz", r2(global_mhz));
    cJSON_AddNumberToObject(root, "stepMhz", MM40T_CHIP_STEP_MHZ);
    cJSON_AddNumberToObject(root, "minFreqMhz", r2(min_mhz));
    cJSON_AddNumberToObject(root, "maxFreqMhz", r2(max_mhz));
    cJSON_AddNumberToObject(root, "sharedVoltageMv", gs ? gs->POWER_MANAGEMENT_MODULE.core_voltage : 0);
    cJSON_AddBoolToObject(root, "sharedVoltage", true);
    cJSON_AddBoolToObject(root, "hasOffsets", mm40t_chips_any_nonzero(s_offsets, s_chip_count));
    cJSON_AddNumberToObject(root, "chainErr1mPct", r2(mm40t_chips_stats_chain_err_1m(s_stats)));
    cJSON_AddNumberToObject(root, "chainErr10mPct", r2(mm40t_chips_stats_chain_err_10m(s_stats)));
    cJSON_AddNumberToObject(root, "sampleSeconds", s_stats->total_samples);

    /* Safety fallback status */
    cJSON *fb = cJSON_AddObjectToObject(root, "fallback");
    cJSON_AddBoolToObject(fb, "disabled", s_fb.fallback_disabled != 0);
    cJSON_AddBoolToObject(fb, "armed", s_fb.armed != 0);
    cJSON_AddNumberToObject(fb, "abnormalBoots", s_fb.abnormal_boots);
    cJSON_AddNumberToObject(fb, "threshold", MM40T_CHIPS_FB_MAX_ABNORMAL + 1u);
    cJSON_AddStringToObject(fb, "lastResetReason", bg_reason_text((int)s_fb.last_reset_reason));

    /* Suggest state machine status */
    uint32_t t_now = now_s();
    cJSON *sg = cJSON_AddObjectToObject(root, "suggest");
    cJSON_AddStringToObject(sg, "state", mm40t_suggest_state_str(s_suggest.state));
    cJSON_AddNumberToObject(sg, "activeChip", s_suggest.active_chip);
    uint32_t rem = (s_suggest.state == MM40T_SUGGEST_TRIAL && s_suggest.trial_end_s > t_now)
                   ? (s_suggest.trial_end_s - t_now) : 0u;
    cJSON_AddNumberToObject(sg, "trialRemainingS", rem);
    cJSON_AddNumberToObject(sg, "trialDurationS", MM40T_SUGGEST_TRIAL_S);
    cJSON_AddNumberToObject(sg, "chipsTried", s_suggest.chips_tried);
    cJSON_AddNumberToObject(sg, "chipsKept", s_suggest.chips_kept);
    cJSON_AddNumberToObject(sg, "chipsReverted", s_suggest.chips_reverted);
    cJSON_AddNumberToObject(sg, "maxChips", MM40T_SUGGEST_MAX_CHIPS);
    cJSON_AddNumberToObject(sg, "maxDurationS", MM40T_SUGGEST_MAX_DURATION_S);
    uint32_t elapsed = (s_suggest.state == MM40T_SUGGEST_TRIAL && t_now >= s_suggest.started_at_s)
                       ? (t_now - s_suggest.started_at_s) : 0u;
    cJSON_AddNumberToObject(sg, "elapsedS", elapsed);
    cJSON_AddNumberToObject(sg, "lastChip", s_suggest.last_chip);
    cJSON_AddNumberToObject(sg, "lastBeforePct", r2(s_suggest.last_before_pct));
    cJSON_AddNumberToObject(sg, "lastAfterPct", r2(s_suggest.last_after_pct));
    cJSON_AddStringToObject(sg, "lastResult", s_suggest.last_result);
    cJSON_AddStringToObject(sg, "doneReason", s_suggest.done_reason);

    /* Per-chip array */
    cJSON *arr = cJSON_AddArrayToObject(root, "chips");
    for (uint8_t i = 0; i < s_chip_count; i++) {
        mm40t_chip_snapshot_t snap;
        mm40t_chips_stats_snapshot(s_stats, i, &snap);
        float target_mhz = s_fb.fallback_disabled
                           ? mm40t_chip_snap_mhz(global_mhz)
                           : mm40t_chip_offset_steps_to_freq(s_offsets[i], global_mhz);
        float actual_mhz = (s_hw_freq[i] > 100.0f) ? s_hw_freq[i] : target_mhz;
        float off_mhz    = (float)s_offsets[i] * MM40T_CHIP_STEP_MHZ;

        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "chip", i);
        cJSON_AddNumberToObject(o, "freqMhz", r2(actual_mhz));
        cJSON_AddNumberToObject(o, "targetMhz", r2(target_mhz));
        cJSON_AddNumberToObject(o, "offsetMhz", r2(off_mhz));
        cJSON_AddNumberToObject(o, "offsetSteps", s_offsets[i]);
        cJSON_AddNumberToObject(o, "err1mPct", r2(snap.err_1m_pct));
        cJSON_AddNumberToObject(o, "err10mPct", r2(snap.err_10m_pct));
        cJSON_AddNumberToObject(o, "hashrateGhs", r2(snap.hashrate_ghs));
        cJSON_AddNumberToObject(o, "hashSharePct", r2(snap.hash_share_pct));
        cJSON_AddNumberToObject(o, "nonces", snap.nonces);
        cJSON_AddNumberToObject(o, "nonceSharePct", r2(snap.nonce_share_pct));
        cJSON_AddBoolToObject(o, "weak", snap.err_1m_pct >= MM40T_SUGGEST_MIN_ERR_PCT || snap.err_10m_pct >= MM40T_SUGGEST_MIN_ERR_PCT);
        cJSON_AddBoolToObject(o, "pending", (s_apply_mask & (1u << i)) != 0);
        cJSON_AddItemToArray(arr, o);
    }

    xSemaphoreGive(s_lock);
    return root;
}

const char *mm40t_chips_handle_post(GlobalState *gs, const cJSON *body)
{
    if (!s_inited || !s_stats) return "Per-chip tuning not initialized";
    if (!body || !cJSON_IsObject(body)) return "Expected JSON object";

    const cJSON *act_it = cJSON_GetObjectItem(body, "action");
    if (!act_it || !cJSON_IsString(act_it) || !act_it->valuestring[0]) {
        return "Missing action (set, step, reset, reset_all, suggest_run, suggest_stop)";
    }
    const char *action = act_it->valuestring;

    if (!hardware_ready(gs) && strcmp(action, "reset_all") != 0 && strcmp(action, "suggest_stop") != 0) {
        return "ASIC chain is not running";
    }

    bool need_save_offsets = false;
    bool need_save_fb = false;
    int8_t offs_copy[MM40T_CHIPS_MAX];
    mm40t_chips_fallback_t fb_copy;
    const char *err_msg = NULL;

    xSemaphoreTake(s_lock, portMAX_DELAY);

    float global_mhz = (gs && gs->POWER_MANAGEMENT_MODULE.frequency_value > 100.0f)
                       ? gs->POWER_MANAGEMENT_MODULE.frequency_value
                       : s_global_mhz;

    if (strcmp(action, "suggest_stop") == 0) {
        if (s_suggest.state == MM40T_SUGGEST_TRIAL) {
            mm40t_suggest_action_t act;
            if (mm40t_suggest_stop(&s_suggest, s_offsets, &act) && act.kind == MM40T_SUGGEST_ACT_APPLY_CHIP) {
                s_apply_mask |= (1u << act.chip);
            }
            ESP_LOGI(TAG, "Suggest run stopped by user");
        }
    } else if (strcmp(action, "suggest_run") == 0) {
        if (s_suggest.state == MM40T_SUGGEST_TRIAL) {
            err_msg = "Suggest is already running";
        } else {
            if (s_fb.fallback_disabled) {
                mm40t_chips_fb_clear(&s_fb);
                need_save_fb = true;
            }
            mm40t_suggest_action_t act;
            if (mm40t_suggest_start(&s_suggest, now_s(), global_mhz, s_offsets, s_stats, &act)) {
                if (act.kind == MM40T_SUGGEST_ACT_APPLY_CHIP) {
                    s_apply_mask |= (1u << act.chip);
                }
                ESP_LOGI(TAG, "Suggest run started on chip %u", (unsigned)act.chip);
            } else {
                ESP_LOGI(TAG, "Suggest run finished immediately (%s)", s_suggest.done_reason);
            }
        }
    } else if (strcmp(action, "reset_all") == 0) {
        if (s_suggest.state == MM40T_SUGGEST_TRIAL) {
            mm40t_suggest_action_t dummy;
            mm40t_suggest_stop(&s_suggest, s_offsets, &dummy);
        }
        for (uint8_t i = 0; i < s_chip_count; i++) {
            if (s_offsets[i] != 0 || (s_hw_freq[i] > 100.0f && fabsf(s_hw_freq[i] - global_mhz) > 0.1f)) {
                s_offsets[i] = 0;
                s_apply_mask |= (1u << i);
            }
        }
        mm40t_chips_fb_clear(&s_fb);
        s_reapply_pending = false;
        need_save_offsets = true;
        need_save_fb = true;
        ESP_LOGI(TAG, "Reset all per-chip offsets to stock (0 MHz)");
    } else {
        if (s_suggest.state == MM40T_SUGGEST_TRIAL) {
            err_msg = "Suggest trial is running; stop it before manual changes";
        } else {
            const cJSON *chip_it = cJSON_GetObjectItem(body, "chip");
            if (!chip_it || !cJSON_IsNumber(chip_it)) {
                err_msg = "Missing chip index (0..29)";
            } else {
                int chip = chip_it->valueint;
                if (chip < 0 || chip >= (int)s_chip_count) {
                    err_msg = "Chip index out of range (0..29)";
                } else if (strcmp(action, "set") == 0) {
                    const cJSON *mhz_it = cJSON_GetObjectItem(body, "mhz");
                    if (!mhz_it || !cJSON_IsNumber(mhz_it)) {
                        err_msg = "Missing mhz value";
                    } else {
                        int8_t next_off = mm40t_chip_freq_to_offset_steps((float)mhz_it->valuedouble, global_mhz);
                        s_offsets[chip] = next_off;
                        s_apply_mask |= (1u << chip);
                        if (s_fb.fallback_disabled) { mm40t_chips_fb_clear(&s_fb); need_save_fb = true; }
                        need_save_offsets = true;
                    }
                } else if (strcmp(action, "step") == 0) {
                    const cJSON *dir_it = cJSON_GetObjectItem(body, "dir");
                    if (!dir_it || !cJSON_IsNumber(dir_it) || (dir_it->valueint != -1 && dir_it->valueint != 1)) {
                        err_msg = "Missing dir (-1 or +1)";
                    } else {
                        float cur = mm40t_chip_offset_steps_to_freq(s_offsets[chip], global_mhz);
                        float nxt = mm40t_chip_step_freq(cur, dir_it->valueint, global_mhz);
                        s_offsets[chip] = mm40t_chip_freq_to_offset_steps(nxt, global_mhz);
                        s_apply_mask |= (1u << chip);
                        if (s_fb.fallback_disabled) { mm40t_chips_fb_clear(&s_fb); need_save_fb = true; }
                        need_save_offsets = true;
                    }
                } else if (strcmp(action, "reset") == 0) {
                    s_offsets[chip] = 0;
                    s_apply_mask |= (1u << chip);
                    if (s_fb.fallback_disabled) { mm40t_chips_fb_clear(&s_fb); need_save_fb = true; }
                    need_save_offsets = true;
                } else {
                    err_msg = "Unknown action (use set, step, reset, reset_all, suggest_run, suggest_stop)";
                }
            }
        }
    }

    if (need_save_offsets) memcpy(offs_copy, s_offsets, s_chip_count);
    if (need_save_fb)      fb_copy = s_fb;

    xSemaphoreGive(s_lock);

    if (need_save_fb)      save_fb_nvs(&fb_copy);
    if (need_save_offsets) save_offsets_nvs(offs_copy, s_chip_count);
    return err_msg;
}
