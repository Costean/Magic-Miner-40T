// Costean OS - Magic Miner 40T BM1370 per-chip die temperature runtime poller & diagnostic capture.
// DISPLAY-ONLY & EXPERIMENTAL in 40t.7: never drives thermal shutdown, fan control, or throttling.
// 40t.8: diagnostic capture adds phase-B variants (legacy, broadcast, long_settle, rearm) and readback of the
// ADC control registers 0xB8..0xBC at each phase checkpoint. Still display/diagnostic only.
#include "mm40t_die_temp.h"
#include "mm40t_die_temp_core.h"
#include "mm40t_power.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bm1370.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "global_state.h"
#include "nvs.h"
#include "nvs_config.h"

static const char *TAG = "mm40t_dietemp";

#define NVS_NS_MM40T          "mm40t"
#define NVS_KEY_DIETEMP_EN    "dietemp_en2"  /* 40t.10: default OFF; fresh key disables legacy 40t.7-9 polling */
#define READ_TIMEOUT_MS       120u
#define CAPTURE_MAX_SAMPLES   3u
#define READBACK_TIMEOUT_MS   40u
#define RB_REGS               5u   /* 0xB8, 0xB9, 0xBA, 0xBB, 0xBC */
#define RB_POINTS             7u   /* before, afterASetup, afterA, afterBSetup, afterB, afterRestore, afterBFirst (40t.9) */

typedef struct {
    uint32_t val[RB_REGS];
    uint8_t  ok[RB_REGS];     /* 1 = reply received, 0 = timeout / not attempted */
    uint8_t  attempted;
} readback_point_t;

typedef struct {
    uint32_t           raw_a[MM40T_DIE_MAX_CONVERSIONS];
    uint32_t           raw_b[MM40T_DIE_MAX_CONVERSIONS];
    mm40t_die_decode_t dec;
    readback_point_t   rb[RB_POINTS];
    uint8_t            conversions;   /* 40t.8: conversions per phase in this run (stock: 2) */
} capture_run_t;

typedef struct {
    uint8_t       run_count;
    capture_run_t runs[CAPTURE_MAX_SAMPLES];
} capture_variant_runs_t;

typedef struct {
    uint8_t       chip_idx;
    uint8_t       chip_addr;
    uint8_t       run_count;                          /* legacy runs (kept for 40t.7 readers) */
    capture_run_t runs[CAPTURE_MAX_SAMPLES];          /* legacy runs (kept for 40t.7 readers) */
    capture_variant_runs_t vr[MM40T_DIE_VAR_COUNT];   /* 40t.8 per-variant runs */
} capture_chip_t;

typedef struct {
    float    board_temp_c;
    float    board_temp2_c;
    float    vr_temp_c;
    float    freq_mhz;
    uint16_t volt_set_mv;
    uint16_t psu_readback_mv;
    float    power_w;
    float    fan_pct;
    uint16_t fan_rpm;
    uint16_t fan2_rpm;
    float    hashrate_ghs;
    uint64_t uptime_s;
} board_snap_t;

typedef enum {
    CAP_IDLE = 0,
    CAP_RUNNING,
    CAP_DONE,
} cap_state_t;

typedef struct {
    cap_state_t    state;
    char           label[32];
    char           fw_version[32];
    uint8_t        samples_per_chip;
    uint16_t       variant_mask;      /* bit v set => variant v is captured (40t.9: 9 variants) */
    bool           readback;
    bool           readback_supported;/* false once a chip never answered any control-register read */
    uint32_t       readback_timeouts;
    uint8_t        total_chips;
    uint8_t        completed_chips;
    uint64_t       started_ms;
    uint64_t       finished_ms;
    board_snap_t   snap_start;
    board_snap_t   snap_end;
    capture_chip_t chips[MM40T_DIE_MAX_CHIPS];
} capture_buf_t;

static SemaphoreHandle_t s_lock;
static SemaphoreHandle_t s_rx_sem;
static mm40t_die_sched_t s_sched;
static bool              s_inited;
static int               s_active_chip = -1;

/* Single-flight 0xBD reply mailbox between asic_result_task and our poller task */
static volatile int      s_wait_chip = -1;
static volatile int      s_wait_reg  = -1;
static volatile uint32_t s_rx_val    = 0;
static volatile bool     s_rx_ready  = false;

/* Optional PSRAM-backed capture buffer (allocated on first capture) */
static capture_buf_t    *s_cap       = NULL;
static volatile bool     s_cap_req   = false;

static uint64_t now_ms(void)
{
    return (uint64_t)(esp_timer_get_time() / 1000LL);
}

static bool load_enabled_nvs(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS_MM40T, NVS_READONLY, &h) != ESP_OK) return false; /* 40t.10: default OFF */
    uint8_t v = 0;
    esp_err_t err = nvs_get_u8(h, NVS_KEY_DIETEMP_EN, &v);
    nvs_close(h);
    return (err == ESP_OK) ? (v != 0) : false;
}

static void save_enabled_nvs(bool en)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS_MM40T, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, NVS_KEY_DIETEMP_EN, en ? 1u : 0u);
    nvs_commit(h);
    nvs_close(h);
}

static void take_board_snap(GlobalState *gs, board_snap_t *s)
{
    memset(s, 0, sizeof(*s));
    if (!gs) return;
    s->board_temp_c    = gs->POWER_MANAGEMENT_MODULE.chip_temp_avg;
    s->board_temp2_c   = gs->POWER_MANAGEMENT_MODULE.chip_temp2_avg;
    s->vr_temp_c       = gs->POWER_MANAGEMENT_MODULE.vr_temp;
    s->freq_mhz        = gs->POWER_MANAGEMENT_MODULE.frequency_value;
    s->volt_set_mv     = nvs_config_get_u16(NVS_CONFIG_ASIC_VOLTAGE);
    s->psu_readback_mv = (uint16_t)lroundf(gs->POWER_MANAGEMENT_MODULE.voltage);
    s->power_w         = gs->POWER_MANAGEMENT_MODULE.power;
    s->fan_pct         = gs->POWER_MANAGEMENT_MODULE.fan_perc;
    s->fan_rpm         = gs->POWER_MANAGEMENT_MODULE.fan_rpm;
    s->fan2_rpm        = gs->POWER_MANAGEMENT_MODULE.fan2_rpm;
    s->hashrate_ghs    = gs->SYSTEM_MODULE.current_hashrate;
    s->uptime_s        = (uint64_t)(esp_timer_get_time() / 1000000LL);
}

void mm40t_die_temp_on_rx(uint8_t asic_nr, uint8_t reg_addr, uint32_t value, uint64_t timestamp_us)
{
    (void)timestamp_us;
    if (!s_rx_sem) return;
    if ((int)asic_nr == s_wait_chip && (int)reg_addr == s_wait_reg) {
        s_rx_val   = value;
        s_rx_ready = true;
        xSemaphoreGive(s_rx_sem);
    }
}

/* Issue one register read to a chip and wait for its reply. Returns false on timeout. */
static bool read_chip_reg_wait(uint8_t chip_idx, uint8_t chip_addr, uint8_t reg, uint32_t timeout_ms, uint32_t *out)
{
    while (xSemaphoreTake(s_rx_sem, 0) == pdTRUE) {}
    s_rx_ready  = false;
    s_wait_reg  = (int)reg;
    s_wait_chip = (int)chip_idx;
    BM1370_read_chip_register(chip_addr, reg);

    bool ok = false;
    uint32_t val = 0;
    if (xSemaphoreTake(s_rx_sem, pdMS_TO_TICKS(timeout_ms)) == pdTRUE && s_rx_ready) {
        val = s_rx_val;
        ok = true;
    }
    s_wait_chip = -1;
    s_wait_reg  = -1;
    if (out) *out = val;
    return ok;
}

/* 40t.8: read back 0xB8..0xBC from one chip into a checkpoint slot. */
static void readback_ctrl_regs(uint8_t chip_idx, uint8_t chip_addr, readback_point_t *rb, bool *supported,
                               uint32_t *timeouts)
{
    static const uint8_t regs[RB_REGS] = { 0xB8, 0xB9, 0xBA, 0xBB, 0xBC };
    if (!rb) return;
    memset(rb, 0, sizeof(*rb));
    rb->attempted = 1;
    uint8_t got = 0;
    for (uint8_t i = 0; i < RB_REGS; i++) {
        uint32_t v = 0;
        if (read_chip_reg_wait(chip_idx, chip_addr, regs[i], READBACK_TIMEOUT_MS, &v)) {
            rb->val[i] = v;
            rb->ok[i]  = 1;
            got++;
        } else if (timeouts) {
            (*timeouts)++;
        }
    }
    (void)supported;
    (void)got; /* timeouts are recorded per register; the capture always carries on */
}

typedef struct {
    mm40t_die_variant_t variant;
    bool                readback;
    readback_point_t   *rb;          /* RB_POINTS entries or NULL */
    bool               *rb_supported;
    uint32_t           *rb_timeouts;
} poll_opts_t;

/* Execute one full 2-series ADC die temperature read for a single chip.
 * Always writes 0xB9 = 0x00004480 at the end even if a read timed out. */
static void poll_one_chip_ex(uint8_t chip_idx, uint8_t chip_addr, uint8_t conversions, const poll_opts_t *opts,
                             uint32_t out_raw_a[MM40T_DIE_MAX_CONVERSIONS],
                             uint32_t out_raw_b[MM40T_DIE_MAX_CONVERSIONS],
                             mm40t_die_decode_t *out_dec)
{
    memset(out_raw_a, 0, sizeof(uint32_t) * MM40T_DIE_MAX_CONVERSIONS);
    memset(out_raw_b, 0, sizeof(uint32_t) * MM40T_DIE_MAX_CONVERSIONS);

    mm40t_die_variant_t variant = opts ? opts->variant : MM40T_DIE_VAR_LEGACY;
    bool broadcast = mm40t_die_variant_broadcast(variant);
    bool do_rb = opts && opts->readback && opts->rb;
    if (opts && opts->rb) memset(opts->rb, 0, sizeof(readback_point_t) * RB_POINTS);

    bool any_timeout = false;
    mm40t_die_step_t st;

    if (do_rb) {
        readback_ctrl_regs(chip_idx, chip_addr, &opts->rb[0], opts->rb_supported, opts->rb_timeouts);
    }

    for (size_t i = 0; mm40t_die_seq_step_variant(i, conversions, variant, &st); i++) {
        if (st.kind == MM40T_DIE_STEP_WRITE) {
            if (broadcast) BM1370_write_broadcast_register(st.reg_addr, st.value);
            else           BM1370_write_chip_register(chip_addr, st.reg_addr, st.value);
            if (st.delay_ms > 0) {
                vTaskDelay(pdMS_TO_TICKS(st.delay_ms));
            }
        } else {
            uint32_t val = 0;
            if (!read_chip_reg_wait(chip_idx, chip_addr, st.reg_addr, READ_TIMEOUT_MS, &val)) {
                any_timeout = true;
            }
            if (st.sample_idx < MM40T_DIE_MAX_CONVERSIONS) {
                if (st.series == 0) out_raw_a[st.sample_idx] = val;
                else                out_raw_b[st.sample_idx] = val;
            }
        }
        if (do_rb && st.checkpoint != MM40T_DIE_CKPT_NONE && st.checkpoint < RB_POINTS) {
            readback_ctrl_regs(chip_idx, chip_addr, &opts->rb[st.checkpoint], opts->rb_supported, opts->rb_timeouts);
        }
    }

    conversions = mm40t_die_variant_conversions(variant, conversions);
    mm40t_die_decode_ex(out_raw_a, out_raw_b, conversions, any_timeout, mm40t_die_variant_discard_first(variant), out_dec);

    /* Broadcast variant touches every chip's ADC registers: make sure every chip gets the normal restore. */
    if (broadcast) {
        BM1370_write_broadcast_register(MM40T_DIE_REG_ADC_CTRL1, MM40T_DIE_ADC_CTRL1_RESTORE);
    }
}

static void poll_one_chip(uint8_t chip_idx, uint8_t chip_addr, uint8_t conversions,
                          uint32_t out_raw_a[MM40T_DIE_MAX_CONVERSIONS],
                          uint32_t out_raw_b[MM40T_DIE_MAX_CONVERSIONS],
                          mm40t_die_decode_t *out_dec)
{
    poll_one_chip_ex(chip_idx, chip_addr, conversions, NULL, out_raw_a, out_raw_b, out_dec);
}

static bool hardware_ready(GlobalState *gs)
{
    if (!gs || !gs->ASIC_initalized) return false;
    if (mm40t_shutdown_phase() != MM40T_SD_NONE) return false;
    const mm40t_safety_t *sf = mm40t_safety_state();
    if (sf && sf->state == MM40T_STATE_FAULT) return false;
    return true;
}

static void run_capture(GlobalState *gs)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!s_cap) {
        s_cap_req = false;
        xSemaphoreGive(s_lock);
        return;
    }
    uint8_t total_chips = s_sched.chip_count;
    uint8_t interval    = s_sched.addr_interval;
    uint8_t conv        = s_sched.conversions;
    uint8_t spc         = s_cap->samples_per_chip;
    uint16_t vmask       = s_cap->variant_mask;
    bool    readback    = s_cap->readback;
    s_cap->total_chips     = total_chips;
    s_cap->completed_chips = 0;
    s_cap->started_ms      = now_ms();
    s_cap->finished_ms     = 0;
    /* 40t.8: boardStart is snapshotted when the capture is requested (start_capture), so the first
     * response already carries real values. Only fill it here if that snapshot is missing. */
    if (s_cap->snap_start.uptime_s == 0) take_board_snap(gs, &s_cap->snap_start);
    xSemaphoreGive(s_lock);

    for (uint8_t c = 0; c < total_chips; c++) {
        if (!hardware_ready(gs)) break;
        uint8_t addr = (uint8_t)(c * interval);
        s_active_chip = (int)c;
        for (uint8_t v = 0; v < MM40T_DIE_VAR_COUNT; v++) {
            if (!(vmask & (1u << v))) continue;
            for (uint8_t r = 0; r < spc; r++) {
                uint32_t raw_a[MM40T_DIE_MAX_CONVERSIONS];
                uint32_t raw_b[MM40T_DIE_MAX_CONVERSIONS];
                mm40t_die_decode_t dec;
                readback_point_t rb[RB_POINTS];
                poll_opts_t opts = {
                    .variant = (mm40t_die_variant_t)v,
                    .readback = readback,
                    .rb = rb,
                    .rb_supported = NULL,
                    .rb_timeouts = NULL,
                };

                xSemaphoreTake(s_lock, portMAX_DELAY);
                bool rb_supported = s_cap ? s_cap->readback_supported : false;
                xSemaphoreGive(s_lock);
                opts.rb_supported = &rb_supported;
                uint32_t rb_to = 0;
                opts.rb_timeouts = &rb_to;

                poll_one_chip_ex(c, addr, conv, &opts, raw_a, raw_b, &dec);

                xSemaphoreTake(s_lock, portMAX_DELAY);
                if (s_cap) {
                    capture_chip_t *cc = &s_cap->chips[c];
                    cc->chip_idx  = c;
                    cc->chip_addr = addr;
                    capture_variant_runs_t *vr = &cc->vr[v];
                    vr->run_count = (uint8_t)(r + 1u);
                    memcpy(vr->runs[r].raw_a, raw_a, sizeof(raw_a));
                    memcpy(vr->runs[r].raw_b, raw_b, sizeof(raw_b));
                    vr->runs[r].dec = dec;
                    vr->runs[r].conversions = mm40t_die_variant_conversions((mm40t_die_variant_t)v, conv);
                    memcpy(vr->runs[r].rb, rb, sizeof(rb));
                    s_cap->readback_supported = rb_supported;
                    s_cap->readback_timeouts += rb_to;

                    /* Keep the 40t.7 "runs" array: legacy runs, or the first selected variant if legacy is not run. */
                    uint8_t first_v = 0;
                    while (first_v < MM40T_DIE_VAR_COUNT && !(vmask & (1u << first_v))) first_v++;
                    if (v == MM40T_DIE_VAR_LEGACY || (!(vmask & 1u) && v == first_v)) {
                        cc->run_count = (uint8_t)(r + 1u);
                        cc->runs[r] = vr->runs[r];
                    }
                }
                if (v == MM40T_DIE_VAR_LEGACY) {
                    mm40t_die_sched_record(&s_sched, c, &dec, now_ms());
                }
                xSemaphoreGive(s_lock);

                vTaskDelay(pdMS_TO_TICKS(100));
            }
        }
        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (s_cap) s_cap->completed_chips = (uint8_t)(c + 1u);
        xSemaphoreGive(s_lock);
    }

    if (vmask & (1u << MM40T_DIE_VAR_BROADCAST)) {
        BM1370_write_broadcast_register(MM40T_DIE_REG_ADC_CTRL1, MM40T_DIE_ADC_CTRL1_RESTORE);
    }
    s_active_chip = -1;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_cap) {
        take_board_snap(gs, &s_cap->snap_end);
        s_cap->finished_ms = now_ms();
        s_cap->state       = CAP_DONE;
    }
    s_cap_req = false;
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "Diagnostic capture finished (%u chips)", (unsigned)total_chips);
}

static void die_temp_task(void *pv)
{
    GlobalState *gs = (GlobalState *)pv;
    uint32_t raw_a[MM40T_DIE_MAX_CONVERSIONS];
    uint32_t raw_b[MM40T_DIE_MAX_CONVERSIONS];

    while (1) {
        if (!hardware_ready(gs)) {
            s_active_chip = -1;
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }

        /* Sync chip count and address interval once ASICs are initialized */
        uint8_t interval = BM1370_get_address_interval();
        uint16_t asic_cnt = gs->DEVICE_CONFIG.family.asic_count;
        if (asic_cnt == 0 || asic_cnt > MM40T_DIE_MAX_CHIPS) asic_cnt = MM40T_DIE_MAX_CHIPS;
        if (interval == 0) interval = (uint8_t)(256u / asic_cnt);

        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (s_sched.chip_count != (uint8_t)asic_cnt || s_sched.addr_interval != interval) {
            bool en = s_sched.enabled;
            mm40t_die_sched_init(&s_sched, (uint8_t)asic_cnt, interval,
                                 MM40T_DIE_DEFAULT_CONVERSIONS, MM40T_DIE_DEFAULT_GAP_MS);
            mm40t_die_sched_set_enabled(&s_sched, en);
        }
        xSemaphoreGive(s_lock);

        if (s_cap_req) {
            run_capture(gs);
            continue;
        }

        uint8_t chip = 0, addr = 0, conv = MM40T_DIE_DEFAULT_CONVERSIONS;
        bool due = false;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        due  = mm40t_die_sched_next(&s_sched, now_ms(), &chip, &addr);
        conv = s_sched.conversions;
        xSemaphoreGive(s_lock);

        if (!due) {
            s_active_chip = -1;
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }

        s_active_chip = (int)chip;
        mm40t_die_decode_t dec;
        poll_one_chip(chip, addr, conv, raw_a, raw_b, &dec);
        s_active_chip = -1;

        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (s_sched.enabled) {
            mm40t_die_sched_record(&s_sched, chip, &dec, now_ms());
        }
        xSemaphoreGive(s_lock);
    }
}

void mm40t_die_temp_start(GlobalState *gs)
{
    if (s_inited) return;
    s_lock   = xSemaphoreCreateMutex();
    s_rx_sem = xSemaphoreCreateBinary();
    mm40t_die_sched_init(&s_sched, MM40T_DIE_MAX_CHIPS, 8,
                         MM40T_DIE_DEFAULT_CONVERSIONS, MM40T_DIE_DEFAULT_GAP_MS);
    mm40t_die_sched_set_enabled(&s_sched, load_enabled_nvs());
    s_inited = true;

    if (xTaskCreate(die_temp_task, "mm40t_dietemp", 4096, (void *)gs, 3, NULL) != pdPASS) {
        ESP_LOGE(TAG, "Failed to create mm40t_dietemp task");
    } else {
        ESP_LOGI(TAG, "BM1370 per-chip die temperature poller started (experimental, display-only, enabled=%d)",
                 s_sched.enabled ? 1 : 0);
    }
}

bool mm40t_die_temp_is_enabled(void)
{
    if (!s_inited) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool en = s_sched.enabled;
    xSemaphoreGive(s_lock);
    return en;
}

void mm40t_die_temp_set_enabled(bool enabled)
{
    if (!s_inited) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    mm40t_die_sched_set_enabled(&s_sched, enabled);
    xSemaphoreGive(s_lock);
    save_enabled_nvs(enabled);
    ESP_LOGI(TAG, "BM1370 die-temp display polling %s (safety use hard-disabled)", enabled ? "enabled" : "disabled");
}

bool mm40t_die_temp_lcd_max(float *out_max_c, int *out_chip_num_1based)
{
    if (!s_inited) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool en = s_sched.enabled;
    mm40t_die_summary_t sum;
    mm40t_die_sched_summary(&s_sched, &sum);
    xSemaphoreGive(s_lock);
    if (!en || sum.valid_count == 0 || sum.hottest_chip < 0) return false;
    if (out_max_c) *out_max_c = sum.hottest_c;
    if (out_chip_num_1based) *out_chip_num_1based = (int)sum.hottest_chip + 1;
    return true;
}

static const char *cap_state_str(cap_state_t st)
{
    switch (st) {
        case CAP_RUNNING: return "running";
        case CAP_DONE:    return "done";
        default:          return "idle";
    }
}

cJSON *mm40t_die_temp_status_json(GlobalState *gs)
{
    (void)gs;
    cJSON *root = cJSON_CreateObject();
    if (!s_inited) {
        cJSON_AddBoolToObject(root, "enabled", false);
        cJSON_AddBoolToObject(root, "experimental", true);
        cJSON_AddBoolToObject(root, "displayOnly", true);
        cJSON_AddBoolToObject(root, "safetyUse", false);
        return root;
    }

    uint64_t tnow = now_ms();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    mm40t_die_sched_t snap = s_sched;
    mm40t_die_summary_t sum;
    mm40t_die_sched_summary(&snap, &sum);
    cap_state_t cstate = s_cap ? s_cap->state : CAP_IDLE;
    char clabel[32] = "";
    uint8_t cdone = 0, ctot = snap.chip_count;
    if (s_cap) {
        snprintf(clabel, sizeof(clabel), "%s", s_cap->label);
        cdone = s_cap->completed_chips;
        ctot  = s_cap->total_chips ? s_cap->total_chips : snap.chip_count;
    }
    xSemaphoreGive(s_lock);

    cJSON_AddBoolToObject(root, "enabled", snap.enabled);
    cJSON_AddBoolToObject(root, "experimental", true);
    cJSON_AddBoolToObject(root, "displayOnly", true);
    cJSON_AddBoolToObject(root, "safetyUse", false);
    cJSON_AddStringToObject(root, "method", "bm1370-adc-0xbd");
    cJSON_AddStringToObject(root, "formula", "code = dv0_mean + 16384 - ((dv0_mean + dv1_mean) >> 1); C = code * 0.0309 - 769.25");
    cJSON_AddNumberToObject(root, "conversions", snap.conversions);
    cJSON_AddNumberToObject(root, "totalChips", sum.total_chips);
    cJSON_AddNumberToObject(root, "validCount", sum.valid_count);
    cJSON_AddNumberToObject(root, "cycleCount", snap.cycle_count);
    cJSON_AddNumberToObject(root, "activeChip", s_active_chip);

    if (sum.valid_count > 0) {
        cJSON_AddNumberToObject(root, "hottestC", ((int)lroundf(sum.hottest_c * 10.0f)) / 10.0);
        cJSON_AddNumberToObject(root, "hottestChip", sum.hottest_chip);
        cJSON_AddNumberToObject(root, "coolestC", ((int)lroundf(sum.coolest_c * 10.0f)) / 10.0);
        cJSON_AddNumberToObject(root, "coolestChip", sum.coolest_chip);
        cJSON_AddNumberToObject(root, "avgC", ((int)lroundf(sum.avg_c * 10.0f)) / 10.0);
    } else {
        cJSON_AddNullToObject(root, "hottestC");
        cJSON_AddNullToObject(root, "hottestChip");
        cJSON_AddNullToObject(root, "coolestC");
        cJSON_AddNullToObject(root, "coolestChip");
        cJSON_AddNullToObject(root, "avgC");
    }

    cJSON *cap = cJSON_AddObjectToObject(root, "capture");
    cJSON_AddStringToObject(cap, "state", cap_state_str(cstate));
    cJSON_AddStringToObject(cap, "label", clabel);
    cJSON_AddNumberToObject(cap, "completedChips", cdone);
    cJSON_AddNumberToObject(cap, "totalChips", ctot);

    cJSON *arr = cJSON_AddArrayToObject(root, "chips");
    for (uint8_t i = 0; i < snap.chip_count; i++) {
        const mm40t_die_chip_t *c = &snap.chips[i];
        cJSON *o = cJSON_CreateObject();
        char hex_a[12], hex_b[12], hex_addr[8];
        snprintf(hex_a, sizeof(hex_a), "0x%08X", (unsigned)c->raw_a);
        snprintf(hex_b, sizeof(hex_b), "0x%08X", (unsigned)c->raw_b);
        snprintf(hex_addr, sizeof(hex_addr), "0x%02X", (unsigned)c->chip_addr);

        cJSON_AddNumberToObject(o, "chip", c->chip_idx);
        cJSON_AddNumberToObject(o, "address", c->chip_addr);
        cJSON_AddStringToObject(o, "addressHex", hex_addr);
        cJSON_AddStringToObject(o, "rawA", hex_a);
        cJSON_AddStringToObject(o, "rawB", hex_b);
        cJSON_AddNumberToObject(o, "dv0", c->dv0_mean);
        cJSON_AddNumberToObject(o, "dv1", c->dv1_mean);
        cJSON_AddNumberToObject(o, "code", c->code);
        if (c->valid && c->status == MM40T_DIE_ST_OK) {
            cJSON_AddNumberToObject(o, "tempC", ((int)lroundf(c->temp_c * 10.0f)) / 10.0);
        } else {
            cJSON_AddNullToObject(o, "tempC");
        }
        cJSON_AddStringToObject(o, "status", mm40t_die_status_str(c->status));
        cJSON_AddNumberToObject(o, "readyA", c->ready_a);
        cJSON_AddNumberToObject(o, "readyB", c->ready_b);
        cJSON_AddNumberToObject(o, "usedCount", c->used_count);
        if (c->updated_ms > 0 && tnow >= c->updated_ms) {
            cJSON_AddNumberToObject(o, "ageS", (double)(tnow - c->updated_ms) / 1000.0);
        } else {
            cJSON_AddNullToObject(o, "ageS");
        }
        cJSON_AddNumberToObject(o, "reads", c->read_count);
        cJSON_AddNumberToObject(o, "fails", c->fail_count);
        cJSON_AddItemToArray(arr, o);
    }

    return root;
}

const char *mm40t_die_temp_start_capture_ex(GlobalState *gs, const char *label, uint8_t samples_per_chip,
                                           const char *variant, bool readback)
{
    if (!s_inited) return "Die-temp poller not initialized";
    if (!hardware_ready(gs)) return "ASIC chain is not initialized or miner is not running";
    if (samples_per_chip < 1) samples_per_chip = 2;
    if (samples_per_chip > CAPTURE_MAX_SAMPLES) samples_per_chip = CAPTURE_MAX_SAMPLES;

    uint16_t vmask;
    if (!variant || !variant[0]) {
        vmask = (uint16_t)(1u << MM40T_DIE_VAR_LEGACY); /* 40t.7 behaviour */
    } else {
        mm40t_die_variant_t v = MM40T_DIE_VAR_LEGACY;
        bool all = false;
        if (!mm40t_die_variant_parse(variant, &v, &all)) {
            return "Unknown variant (use legacy, b_keep_a, b_keep_b, b_nob9, stock_d, all, long_settle, rearm, stock, or broadcast)";
        }
        /* 40t.9: "all" = legacy, b_keep_a, b_keep_b, b_nob9, stock_d. Broadcast only when explicitly requested. */
        vmask = all ? (uint16_t)MM40T_DIE_ALL_MASK : (uint16_t)(1u << v);
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_cap && s_cap->state == CAP_RUNNING) {
        xSemaphoreGive(s_lock);
        return "A capture is already running";
    }
    if (!s_cap) {
        s_cap = (capture_buf_t *)heap_caps_calloc(1, sizeof(capture_buf_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_cap) {
            s_cap = (capture_buf_t *)calloc(1, sizeof(capture_buf_t));
        }
        if (!s_cap) {
            xSemaphoreGive(s_lock);
            return "Out of memory allocating capture buffer";
        }
    } else {
        memset(s_cap, 0, sizeof(*s_cap));
    }

    s_cap->state            = CAP_RUNNING;
    s_cap->samples_per_chip = samples_per_chip;
    s_cap->variant_mask     = vmask;
    s_cap->readback         = readback;
    s_cap->total_chips      = s_sched.chip_count;
    /* 40t.8: snapshot the board now, so the POST response (and any GET while running) has real boardStart values. */
    take_board_snap(gs, &s_cap->snap_start);
    snprintf(s_cap->label, sizeof(s_cap->label), "%s", (label && label[0]) ? label : "test");
    const esp_app_desc_t *desc = esp_app_get_description();
    snprintf(s_cap->fw_version, sizeof(s_cap->fw_version), "%s", desc ? desc->version : "1.0.0-40t.11");
    s_cap_req = true;
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "Started diagnostic die-temp capture label='%s' samplesPerChip=%u variant='%s' readback=%d",
             s_cap->label, (unsigned)samples_per_chip, (variant && variant[0]) ? variant : "legacy", readback ? 1 : 0);
    return NULL;
}

const char *mm40t_die_temp_start_capture(GlobalState *gs, const char *label, uint8_t samples_per_chip)
{
    /* 40t.7-compatible request: legacy sequence, with the 40t.8 register readback added. */
    return mm40t_die_temp_start_capture_ex(gs, label, samples_per_chip, NULL, true);
}

static void add_snap_json(cJSON *parent, const char *name, const board_snap_t *s)
{
    cJSON *o = cJSON_AddObjectToObject(parent, name);
    cJSON_AddNumberToObject(o, "boardTempC", ((int)lroundf(s->board_temp_c * 10.0f)) / 10.0);
    cJSON_AddNumberToObject(o, "boardTemp2C", ((int)lroundf(s->board_temp2_c * 10.0f)) / 10.0);
    cJSON_AddNumberToObject(o, "vrTempC", ((int)lroundf(s->vr_temp_c * 10.0f)) / 10.0);
    cJSON_AddNumberToObject(o, "freqMhz", s->freq_mhz);
    cJSON_AddNumberToObject(o, "coreVoltageSetMv", s->volt_set_mv);
    cJSON_AddNumberToObject(o, "psuReadbackMv", s->psu_readback_mv);
    cJSON_AddNumberToObject(o, "powerW", ((int)lroundf(s->power_w * 10.0f)) / 10.0);
    cJSON_AddNumberToObject(o, "fanPct", ((int)lroundf(s->fan_pct * 10.0f)) / 10.0);
    cJSON_AddNumberToObject(o, "fanRpm", s->fan_rpm);
    cJSON_AddNumberToObject(o, "fan2Rpm", s->fan2_rpm);
    cJSON_AddNumberToObject(o, "hashrateGhs", ((int)lroundf(s->hashrate_ghs * 10.0f)) / 10.0);
    cJSON_AddNumberToObject(o, "uptimeS", (double)s->uptime_s);
}

static void add_readback_json(cJSON *ro, const capture_run_t *rn, bool enabled)
{
    static const char *names[RB_REGS] = { "b8", "b9", "ba", "bb", "bc" };
    if (!enabled) return;
    cJSON *rb = cJSON_AddObjectToObject(ro, "readback");
    for (uint8_t p = 0; p < RB_POINTS; p++) {
        const readback_point_t *pt = &rn->rb[p];
        cJSON *po = cJSON_AddObjectToObject(rb, p == 0 ? "before" : mm40t_die_ckpt_str((mm40t_die_ckpt_t)p));
        cJSON_AddBoolToObject(po, "attempted", pt->attempted != 0);
        char h[12];
        for (uint8_t i = 0; i < RB_REGS; i++) {
            if (pt->attempted && pt->ok[i]) {
                snprintf(h, sizeof(h), "%08X", (unsigned)pt->val[i]);
                cJSON_AddStringToObject(po, names[i], h);
            } else {
                cJSON_AddNullToObject(po, names[i]); /* timeout or not attempted */
            }
        }
    }
}

static void add_run_json(cJSON *runs, const capture_run_t *rn, bool readback)
{
    cJSON *ro = cJSON_CreateObject();
    cJSON_AddStringToObject(ro, "status", mm40t_die_status_str(rn->dec.status));
    cJSON_AddNumberToObject(ro, "dv0Mean", rn->dec.dv0_mean);
    cJSON_AddNumberToObject(ro, "dv1Mean", rn->dec.dv1_mean);
    cJSON_AddNumberToObject(ro, "code", rn->dec.code);
    if (rn->dec.valid) {
        cJSON_AddNumberToObject(ro, "tempC", ((int)lroundf(rn->dec.temp_c * 100.0f)) / 100.0);
    } else {
        cJSON_AddNullToObject(ro, "tempC");
    }
    cJSON_AddNumberToObject(ro, "readyA", rn->dec.ready_a);
    cJSON_AddNumberToObject(ro, "readyB", rn->dec.ready_b);
    cJSON_AddNumberToObject(ro, "usedCount", rn->dec.used_count);

    int n = rn->conversions ? rn->conversions : MM40T_DIE_DEFAULT_CONVERSIONS;
    if (n > MM40T_DIE_MAX_CONVERSIONS) n = MM40T_DIE_MAX_CONVERSIONS;
    cJSON *ra = cJSON_AddArrayToObject(ro, "rawA");
    cJSON *rb = cJSON_AddArrayToObject(ro, "rawB");
    char hbuf[12];
    for (int k = 0; k < n; k++) {
        snprintf(hbuf, sizeof(hbuf), "%08X", (unsigned)rn->raw_a[k]);
        cJSON_AddItemToArray(ra, cJSON_CreateString(hbuf));
        snprintf(hbuf, sizeof(hbuf), "%08X", (unsigned)rn->raw_b[k]);
        cJSON_AddItemToArray(rb, cJSON_CreateString(hbuf));
    }
    add_readback_json(ro, rn, readback);
    cJSON_AddItemToArray(runs, ro);
}

cJSON *mm40t_die_temp_capture_json(void)
{
    cJSON *root = cJSON_CreateObject();
    if (!s_inited) {
        cJSON_AddStringToObject(root, "state", "idle");
        return root;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!s_cap) {
        xSemaphoreGive(s_lock);
        cJSON_AddStringToObject(root, "state", "idle");
        return root;
    }

    cJSON_AddStringToObject(root, "state", cap_state_str(s_cap->state));
    cJSON_AddStringToObject(root, "label", s_cap->label);
    cJSON_AddStringToObject(root, "firmware", s_cap->fw_version);
    cJSON_AddStringToObject(root, "method", "bm1370-adc-0xbd");
    cJSON_AddStringToObject(root, "formula", "code = dv0_mean + 16384 - ((dv0_mean + dv1_mean) >> 1); C = code * 0.0309 - 769.25");
    cJSON_AddBoolToObject(root, "displayOnly", true);
    cJSON_AddBoolToObject(root, "safetyUse", false);
    cJSON_AddNumberToObject(root, "samplesPerChip", s_cap->samples_per_chip);
    cJSON_AddNumberToObject(root, "completedChips", s_cap->completed_chips);
    cJSON_AddNumberToObject(root, "totalChips", s_cap->total_chips);
    cJSON *vl = cJSON_AddArrayToObject(root, "variants");
    for (uint8_t v = 0; v < MM40T_DIE_VAR_COUNT; v++) {
        if (s_cap->variant_mask & (1u << v)) {
            cJSON_AddItemToArray(vl, cJSON_CreateString(mm40t_die_variant_str((mm40t_die_variant_t)v)));
        }
    }
    cJSON_AddBoolToObject(root, "readback", s_cap->readback);
    cJSON_AddNumberToObject(root, "readbackTimeouts", s_cap->readback_timeouts);
    add_snap_json(root, "boardStart", &s_cap->snap_start);
    if (s_cap->state == CAP_DONE) {
        add_snap_json(root, "boardEnd", &s_cap->snap_end);
        cJSON_AddNumberToObject(root, "durationS",
                                (double)(s_cap->finished_ms >= s_cap->started_ms ? (s_cap->finished_ms - s_cap->started_ms) : 0) / 1000.0);
    }

    cJSON *chips = cJSON_AddArrayToObject(root, "chips");
    for (uint8_t c = 0; c < s_cap->completed_chips && c < MM40T_DIE_MAX_CHIPS; c++) {
        const capture_chip_t *cc = &s_cap->chips[c];
        cJSON *co = cJSON_CreateObject();
        char hex_addr[8];
        snprintf(hex_addr, sizeof(hex_addr), "0x%02X", (unsigned)cc->chip_addr);
        cJSON_AddNumberToObject(co, "chip", cc->chip_idx);
        cJSON_AddNumberToObject(co, "address", cc->chip_addr);
        cJSON_AddStringToObject(co, "addressHex", hex_addr);

        /* 40t.7 layout: "runs" holds the legacy runs (or the first selected variant if legacy was not run). */
        cJSON *runs = cJSON_AddArrayToObject(co, "runs");
        for (uint8_t r = 0; r < cc->run_count && r < CAPTURE_MAX_SAMPLES; r++) {
            add_run_json(runs, &cc->runs[r], s_cap->readback && (s_cap->variant_mask & 1u));
        }

        cJSON *vars = cJSON_AddObjectToObject(co, "variants");
        for (uint8_t v = 0; v < MM40T_DIE_VAR_COUNT; v++) {
            if (!(s_cap->variant_mask & (1u << v))) continue;
            const capture_variant_runs_t *vr = &cc->vr[v];
            cJSON *vo = cJSON_AddObjectToObject(vars, mm40t_die_variant_str((mm40t_die_variant_t)v));
            cJSON_AddBoolToObject(vo, "broadcastWrites", mm40t_die_variant_broadcast((mm40t_die_variant_t)v));
            cJSON_AddNumberToObject(vo, "conversions", mm40t_die_variant_conversions((mm40t_die_variant_t)v, MM40T_DIE_DEFAULT_CONVERSIONS));
            cJSON_AddBoolToObject(vo, "discardFirstSample", mm40t_die_variant_discard_first((mm40t_die_variant_t)v));
            cJSON *vruns = cJSON_AddArrayToObject(vo, "runs");
            for (uint8_t r = 0; r < vr->run_count && r < CAPTURE_MAX_SAMPLES; r++) {
                add_run_json(vruns, &vr->runs[r], s_cap->readback);
            }
        }
        cJSON_AddItemToArray(chips, co);
    }
    xSemaphoreGive(s_lock);
    return root;
}

char *mm40t_die_temp_capture_text(void)
{
    size_t cap_sz = 16384;
    char *buf = (char *)heap_caps_malloc(cap_sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) buf = (char *)malloc(cap_sz);
    if (!buf) return NULL;
    size_t pos = 0;

#define APPEND(...) do {     int _n = snprintf(buf + pos, (pos < cap_sz ? cap_sz - pos : 0), __VA_ARGS__);     if (_n > 0) pos += ((size_t)_n < (cap_sz - pos)) ? (size_t)_n : (cap_sz - pos - 1); } while (0)

    if (!s_inited || !s_cap) {
        APPEND("No capture recorded yet.\n");
        return buf;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    const board_snap_t *st = &s_cap->snap_start;
    const board_snap_t *en = &s_cap->snap_end;
    APPEND("BM1370 DIE TEMPERATURE CAPTURE — MAGIC MINER 40T (%s)\n", s_cap->fw_version);
    APPEND("Label: %s | State: %s | Chips: %u/%u | Samples/chip: %u\n",
           s_cap->label, cap_state_str(s_cap->state),
           (unsigned)s_cap->completed_chips, (unsigned)s_cap->total_chips,
           (unsigned)s_cap->samples_per_chip);
    APPEND("Formula: code = dv0_mean + 16384 - ((dv0_mean + dv1_mean) >> 1); C = code * 0.0309 - 769.25\n");
    APPEND("Board Start: chipSensor=%.1f C, sensor2=%.1f C, vr=%.1f C, %.1f MHz, set=%u mV, readback=%u mV, %.1f W, fans=%.0f%% (%u/%u rpm), %.1f GH/s\n",
           (double)st->board_temp_c, (double)st->board_temp2_c, (double)st->vr_temp_c,
           (double)st->freq_mhz, (unsigned)st->volt_set_mv, (unsigned)st->psu_readback_mv,
           (double)st->power_w, (double)st->fan_pct, (unsigned)st->fan_rpm, (unsigned)st->fan2_rpm,
           (double)st->hashrate_ghs);
    if (s_cap->state == CAP_DONE) {
        APPEND("Board End:   chipSensor=%.1f C, sensor2=%.1f C, vr=%.1f C, %.1f MHz, set=%u mV, readback=%u mV, %.1f W, fans=%.0f%% (%u/%u rpm), %.1f GH/s\n",
               (double)en->board_temp_c, (double)en->board_temp2_c, (double)en->vr_temp_c,
               (double)en->freq_mhz, (unsigned)en->volt_set_mv, (unsigned)en->psu_readback_mv,
               (double)en->power_w, (double)en->fan_pct, (unsigned)en->fan_rpm, (unsigned)en->fan2_rpm,
               (double)en->hashrate_ghs);
    }
    APPEND("\nChip | Addr | Run | Status       | DV0   | DV1   | Code  | Temp C | ReadyA | ReadyB | LastRawA   | LastRawB\n");
    for (uint8_t c = 0; c < s_cap->completed_chips && c < MM40T_DIE_MAX_CHIPS; c++) {
        const capture_chip_t *cc = &s_cap->chips[c];
        for (uint8_t r = 0; r < cc->run_count && r < CAPTURE_MAX_SAMPLES; r++) {
            const capture_run_t *rn = &cc->runs[r];
            char tstr[12];
            if (rn->dec.valid) snprintf(tstr, sizeof(tstr), "%6.2f", (double)rn->dec.temp_c);
            else               snprintf(tstr, sizeof(tstr), "   -- ");
            APPEND("#%02u  | 0x%02X |  %u  | %-12s | %5u | %5u | %5ld | %s | %2u/20  | %2u/20  | 0x%08X | 0x%08X\n",
                   (unsigned)(cc->chip_idx + 1u), (unsigned)cc->chip_addr, (unsigned)(r + 1u),
                   mm40t_die_status_str(rn->dec.status),
                   (unsigned)rn->dec.dv0_mean, (unsigned)rn->dec.dv1_mean, (long)rn->dec.code,
                   tstr, (unsigned)rn->dec.ready_a, (unsigned)rn->dec.ready_b,
                   (unsigned)rn->dec.raw_a, (unsigned)rn->dec.raw_b);
        }
    }
    xSemaphoreGive(s_lock);
#undef APPEND
    return buf;
}
