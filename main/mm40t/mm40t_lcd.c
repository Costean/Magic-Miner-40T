// Costean OS - Magic Miner 40T front LCD driver.
// Panel and bus values come from the stock firmware (display_lcd.c init): ST7789 on SPI2 at 40 MHz, mode 0,
// 8-bit command/parameter, RGB order, 16 bpp, colour inversion on, gap (0,35), backlight GPIO32 active low.
// The geometry (swap XY, 320x170 landscape) follows the proven ST7789 170x320 handling in display.c.
#include "mm40t_lcd.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include "sdkconfig.h"
#include "esp_log.h"
#include "esp_err.h"
#include "esp_check.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "lvgl.h"
#include "esp_lvgl_port.h"
#include "nvs.h"
#include "global_state.h"
#include "connect.h"
#include "mm40t_core.h"
#include "mm40t_power.h"
#include "mm40t_die_temp.h"
#include "mm40t_lcd_pages.h"
#include "pool_split.h"
#include "esp_app_desc.h"
#include "esp_timer.h"
#include "nvs_config.h"
#include "esp_heap_caps.h"
#include "mm40t_lcd_guard.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "costean/costean_core.h"
#include "mm40t_lcd_screen.h"

#define LCD_HOST        SPI2_HOST
#define LCD_HRES        320
#define LCD_VRES        170
#define LCD_GAP_X       0
#define LCD_GAP_Y       35
#define LCD_BUF_LINES   20
#define LCD_PCLK_HZ     (40 * 1000 * 1000)
#define LCD_BL_ON       0      /* the stock firmware drives the backlight pin low to turn it on */
#define LCD_BL_OFF      1
#define NVS_NS          "mm40t"
#define NVS_KEY_ORIENT  "lcd_orient"
#define DEFAULT_ORIENT  1      /* bit0 mirror X. Real glass (Dec 10): preset 1 is upright; 3 is mirrored L-R, 2 upside down+mirrored */

static const char *TAG = "mm40t_lcd";

static esp_lcd_panel_handle_t s_panel;
#define LCD_PAGE_MS     5000
#define LCD_REFRESH_MS  1000
#define LCD_TASK_PRIO   4      /* the 40t.3 value (proven at every boot); 40t.5/.6 used 2 and hung at boot twice */
#define LCD_TASK_STACK  8192   /* in PSRAM */

static GlobalState *s_gs;
static bool s_running;
static uint8_t s_orient = DEFAULT_ORIENT;

static uint8_t orient_load(void)
{
    nvs_handle_t h;
    uint8_t v = DEFAULT_ORIENT;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        uint8_t t;
        if (nvs_get_u8(h, NVS_KEY_ORIENT, &t) == ESP_OK && t <= 3) v = t;
        nvs_close(h);
    }
    return v;
}

static void orient_apply(uint8_t p)
{
    if (!s_panel) return;
    esp_lcd_panel_mirror(s_panel, p & 1, (p >> 1) & 1);
}

uint8_t mm40t_lcd_get_orientation(void) { return s_orient; }
bool mm40t_lcd_running(void) { return s_running; }

bool mm40t_lcd_set_orientation(uint8_t preset)
{
    if (!s_running || preset > 3) return false;
    mm40t_lcd_wake();   /* 40t.2: a rotation change lights a timed-out screen */
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, NVS_KEY_ORIENT, preset);
        nvs_commit(h);
        nvs_close(h);
    }
    s_orient = preset;
    if (lvgl_port_lock(MM40T_LCD_LOCK_SHORT_MS)) {   /* never wait forever for the LCD from an HTTP handler */
        orient_apply(preset);
        lv_obj_invalidate(lv_screen_active());
        lvgl_port_unlock();
    } else {
        ESP_LOGW(TAG, "orientation saved, LCD busy: it applies at the next boot");
    }
    return true;
}

static uint8_t s_screen_mode = 0;   /* init lights the glass itself, then forces a re-apply */
/* NVS-backed values, read every 10 s rather than every frame */
static float s_freq;
static uint16_t s_mv, s_target;
static char s_hostname[40];
static int s_nvs_tick;

static void nvs_refresh(void)
{
    s_freq = nvs_config_get_float(NVS_CONFIG_ASIC_FREQUENCY);
    s_mv = nvs_config_get_u16(NVS_CONFIG_ASIC_VOLTAGE);
    s_target = nvs_config_get_u16(NVS_CONFIG_TEMP_TARGET);
    char *h = nvs_config_get_string(NVS_CONFIG_HOSTNAME);
    snprintf(s_hostname, sizeof s_hostname, "%s", h ? h : "");
    free(h);
}

/* 40t.2: backlight and dim follow the Costean night schedule (0 normal, 1 dim, 2 off) and the screen timeout;
 * FAULT / COOLING, the shutdown screens and BLOCK FOUND always light the glass (mm40t_lcd_screen.h). */
static mm40t_scr_t s_scr;
static volatile uint32_t s_wake_req;
static volatile uint8_t s_scr_reason = MM40T_SCR_NORMAL;
static volatile int32_t s_scr_left_s = -1;
static volatile int32_t s_scr_timeout_min = -1;

void mm40t_lcd_wake(void) { s_wake_req = s_wake_req + 1; }

void mm40t_lcd_screen_status(mm40t_lcd_screen_status_t *o)
{
    o->mode = s_screen_mode > 2 ? 0 : s_screen_mode;
    o->reason = (mm40t_scr_reason_t) s_scr_reason;
    o->timeout_min = s_scr_timeout_min;
    o->timeout_left_s = s_scr_left_s;
    o->sched_mode = costean_screen_mode();
}

static void apply_screen_mode(bool fault, bool shutdown, bool block, int64_t now_us)
{
    int32_t tmo = nvs_config_get_i32(NVS_CONFIG_DISPLAY_TIMEOUT);
    uint32_t wk = s_wake_req;
    uint8_t m = mm40t_scr_eval(&s_scr, costean_screen_mode(), tmo, fault, shutdown, block, wk, now_us);
    s_scr_reason = (uint8_t) s_scr.reason;
    s_scr_timeout_min = tmo > 0 ? tmo : -1;
    s_scr_left_s = mm40t_scr_timeout_left_s(&s_scr, tmo, now_us);
    if (m == s_screen_mode) return;
    if (s_screen_mode <= 2) ESP_LOGI(TAG, "screen %s -> %s (%s)", s_screen_mode == 2 ? "off" : s_screen_mode == 1 ? "dim" : "normal",
                                     m == 2 ? "off" : m == 1 ? "dim" : "normal", mm40t_scr_reason_key(s_scr.reason));
    s_screen_mode = m;
    gpio_set_level(MM40T_LCD_PIN_BL, m == 2 ? LCD_BL_OFF : LCD_BL_ON);
    mm40t_lcd_pages_dim(m == 1);
}

/* Pool URLs are freed and replaced by the HTTP handlers when a pool is saved, so the LCD task copies each one once
 * (bounded, NUL-terminated) and formats from its own copy, never from the live pointer. */
static char s_url[MM40T_LCD_POOLS][80];
static const char *url_copy(int slot, const char *u)
{
    char *d = s_url[slot];
    size_t i = 0;
    if (u) for (; i < sizeof s_url[0] - 1 && u[i]; i++) d[i] = u[i];
    d[i] = 0;
    return d;
}

/* ---- BLOCK FOUND event: written by the mining task / HTTP handler, read by the LCD task (mm40t_lcd_blockstate.h). ---- */
static volatile mm40t_blk_evt_t s_blk_evt;
static mm40t_blk_state_t s_blk;
static bool s_blk_was_due;
static uint32_t s_blk_height;
static char s_blk_pool[48];

void mm40t_lcd_block_found(double diff, double network_diff)
{
    ESP_LOGI(TAG, "BLOCK FOUND screen: trigger received (real block, share diff %.3g vs network %.3g, pinned until dismissed in the web UI)", diff, network_diff);
    mm40t_blk_post(&s_blk_evt, false, 0, diff, network_diff, (int64_t) time(NULL));
}

bool mm40t_lcd_test_block(int seconds)
{
    if (!s_running) { ESP_LOGW(TAG, "BLOCK FOUND test trigger ignored: the front LCD is not running"); return false; }
    if (seconds < 5) seconds = 5;
    if (seconds > 120) seconds = 120;
    ESP_LOGI(TAG, "BLOCK FOUND screen: trigger received (TEST, %d s)", seconds);
    /* obviously made-up numbers; the footer says TEST */
    mm40t_blk_post(&s_blk_evt, true, seconds, 213.0e12, 135.0e12, (int64_t) time(NULL));
    return true;
}

static void refresh_cb(lv_timer_t *t)
{
    (void) t;
    GlobalState *gs = s_gs;
    if (!gs) return;
    if (s_nvs_tick-- <= 0) { nvs_refresh(); s_nvs_tick = 10; }
    static const char *names[] = {"Power Saving", "Balanced", "Performance", "Custom"};
    int cfg = 0, first = -1;
    for (int i = 0; i < MAX_POOLS; i++) {
        if (mm40t_pool_is_configured(gs->SYSTEM_MODULE.pools[i].url, gs->SYSTEM_MODULE.pools[i].user)) {
            cfg++;
            if (first < 0) first = i;
        }
    }
    const mm40t_safety_t *sf = mm40t_safety_state();
    float die_max_c = 0.0f;
    int die_max_chip = 0;
    mm40t_die_temp_lcd_max(&die_max_c, &die_max_chip);
    mm40t_lcd_view_t v = {
        .hashrate_ghs = gs->SYSTEM_MODULE.current_hashrate,
        .expected_ghs = gs->POWER_MANAGEMENT_MODULE.expected_hashrate,
        .ip = gs->SYSTEM_MODULE.ip_addr_str,
        .iface = net_active_interface(),
        .ap_ssid = gs->SYSTEM_MODULE.ap_ssid,
        .hostname = s_hostname,
        .profile = names[mm40t_profile_match(s_freq, s_mv)],
        .freq_mhz = s_freq,
        .volt_mv = s_mv,
        .chip_c = gs->POWER_MANAGEMENT_MODULE.chip_temp_avg,
        .board_c = gs->POWER_MANAGEMENT_MODULE.vr_temp,
        .target_c = s_target,
        .fan_pct = gs->POWER_MANAGEMENT_MODULE.fan_perc,
        .fan_rpm = gs->POWER_MANAGEMENT_MODULE.fan_rpm,
        .fan2_rpm = gs->POWER_MANAGEMENT_MODULE.fan2_rpm,
        .power_w = gs->POWER_MANAGEMENT_MODULE.power,
        .psu_v = gs->POWER_MANAGEMENT_MODULE.core_voltage / 1000.0f,
        .psu_a = gs->POWER_MANAGEMENT_MODULE.current / 1000.0f,
        .ac_v = gs->POWER_MANAGEMENT_MODULE.ac_input_v,
        .power_estimated = gs->POWER_MANAGEMENT_MODULE.power_estimated,
        .pool_configured = cfg > 0,
        .net_up = net_is_connected(),
        .pool_ready = gs->SYSTEM_MODULE.pool_ready,
        .shares_ok = gs->SYSTEM_MODULE.shares_accepted,
        .shares_rej = gs->SYSTEM_MODULE.shares_rejected,
        .uptime_s = esp_timer_get_time() / 1000000ULL,
        .split_on = pool_split_is_enabled(),
        .failover = pool_split_is_enabled() && pool_split_failover_active(),
        .safety_state = sf->state,
        .last_trip = sf->last_trip,
        .sd_phase = mm40t_shutdown_phase(),
        .sd_cool_s = mm40t_shutdown_cool_s(),
        .sd_rail_mv = mm40t_shutdown_rail_mv(),
        .die_max_c = die_max_c,
        .die_max_chip = (uint8_t)(die_max_chip > 0 ? die_max_chip : 0),
        .resume_min = -1,
    };
    {   /* 40t.3 scheduled standby screen */
        mm40t_standby_status_t sb;
        mm40t_standby_status(&sb);
        if (sb.mode == MM40T_SB_HOLD) v.standby = 2;
        else if (sb.mode == MM40T_SB_STANDBY) v.standby = 1;
        if (v.standby && sb.clock_valid && sb.standby_window_now && sb.next_change_local > 0)
            v.resume_min = (int16_t) ((sb.next_change_local % 86400) / 60);
        if (v.standby == 2 && sb.clock_valid) v.standby = 1;
    }
    if (v.split_on) {
        int n = pool_split_participant_count();
        for (int i = 0; i < n && v.npools < MM40T_LCD_POOLS; i++) {
            CosteanPoolRuntime *rt = pool_split_get(i);
            if (!rt || rt->pool_index < 0 || rt->pool_index >= MAX_POOLS) continue;
            pool_split_stats_t st;
            pool_split_stats(i, &st);
            mm40t_lcd_pool_t *p = &v.pools[v.npools++];
            p->host = url_copy(v.npools - 1, gs->SYSTEM_MODULE.pools[rt->pool_index].url);
            p->effective_pct = rt->effective_percent;
            p->healthy = st.healthy;
            p->backup = st.backup;
            p->ok = rt->shares_accepted;
            p->rej = rt->shares_rejected;
        }
    }
    if (v.npools == 0 && first >= 0) {   /* plain single-pool (or fallback) mining */
        int idx = (gs->SYSTEM_MODULE.is_using_fallback && cfg > 1) ? first + 1 : first;
        if (idx >= MAX_POOLS) idx = first;
        v.npools = 1;
        v.pools[0] = (mm40t_lcd_pool_t) {.host = url_copy(0, gs->SYSTEM_MODULE.pools[idx].url), .effective_pct = 100,
                                         .healthy = v.pool_ready, .ok = v.shares_ok, .rej = v.shares_rej};
    }

    /* BLOCK FOUND: pick up a new event; a real block stays pinned until the web UI banner is dismissed, a TEST ends after its seconds. */
    const int64_t now_us = esp_timer_get_time();
    bool is_new = false;
    bool blk = mm40t_blk_poll(&s_blk, &s_blk_evt, now_us, gs->SYSTEM_MODULE.show_new_block, &is_new);
    if (is_new) {
        s_blk_height = gs->block_height > 0 ? (uint32_t) gs->block_height : 0;
        snprintf(s_blk_pool, sizeof s_blk_pool, "%s", v.npools > 0 ? v.pools[0].host : "");
        mm40t_lcd_pool_name(s_blk_pool, s_blk_pool, sizeof s_blk_pool);
    }
    v.block_count = s_blk.count;
    v.block_show = blk;
    v.block_test = s_blk.test_on;
    v.block_height = s_blk_height;
    v.block_diff = s_blk.diff;
    v.block_net_diff = s_blk.net_diff;
    v.block_epoch_s = s_blk.epoch_s;
    snprintf(v.block_pool, sizeof v.block_pool, "%s", s_blk_pool);

    bool fault = mm40t_lcd_pages_update(&v, now_us);
    /* FAULT, a found block and the shutdown screen always light the glass (SAFE TO UNPLUG must be readable at night) */
    /* 40t.3: SCHEDULED STANDBY is a calm state: it follows the dim/off windows and the timeout like the normal pages */
    apply_screen_mode(fault, mm40t_lcd_pages_shutdown_shown() && !mm40t_lcd_pages_standby_shown(), mm40t_lcd_pages_block_shown(), now_us);
    if (blk != s_blk_was_due) {   /* log both ends so a missing screen can be told apart from a missing trigger */
        s_blk_was_due = blk;
        if (blk) ESP_LOGI(TAG, "BLOCK FOUND screen: due now (%s, %s on glass)", s_blk.test_on ? "test, timed" : "real block, pinned until dismissed in the web UI",
                           fault ? "FAULT page wins" : "BLOCK page");
        else ESP_LOGI(TAG, "BLOCK FOUND screen: ended (%s), back to the normal pages",
                      s_blk.test_on ? "test time up" : (gs->SYSTEM_MODULE.show_new_block ? "replaced or cleared" : "web UI banner dismissed"));
    }
}

static void page_cb(lv_timer_t *t)
{
    (void) t;
    mm40t_lcd_pages_next();
}

static bool build_screen(void)
{
    char (*buf)[MM40T_LCD_LINE_LEN] = heap_caps_calloc(MM40T_LCD_LINES, MM40T_LCD_LINE_LEN, MALLOC_CAP_SPIRAM);   /* ~6 KB, PSRAM */
    if (!buf) buf = calloc(MM40T_LCD_LINES, MM40T_LCD_LINE_LEN);
    if (!buf || !mm40t_lcd_pages_build(lv_screen_active(), buf)) return false;
    lv_timer_create(refresh_cb, LCD_REFRESH_MS, NULL);
    lv_timer_create(page_cb, LCD_PAGE_MS, NULL);
    refresh_cb(NULL);
    return true;
}

#define CRUMB(step) ESP_LOGI(TAG, "init step %d/%d: %s (t=%lld ms)", (step) + 1, MM40T_LCD_STEPS, mm40t_lcd_step_name(step), \
                             (long long) (esp_timer_get_time() / 1000))

/* Runs in its own task (see mm40t_lcd_init): a stall or failure here can never delay mining, power or the web server. */
static esp_err_t lcd_bringup(void)
{
    s_orient = orient_load();
    esp_err_t err;
    CRUMB(MM40T_LCD_STEP_LVGL);

    lvgl_port_cfg_t lvgl_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    lvgl_cfg.task_stack_caps = MALLOC_CAP_SPIRAM;
    lvgl_cfg.task_stack = LCD_TASK_STACK;
    lvgl_cfg.task_priority = LCD_TASK_PRIO;   /* drawing never pre-empts mining */
    err = lvgl_port_init(&lvgl_cfg);
    if (err != ESP_OK) {   /* nothing else can run without the LVGL task lock */
        ESP_LOGW(TAG, "LVGL init failed (%s): front LCD disabled", esp_err_to_name(err));
        return err;
    }

    /* backlight off until the first frame is drawn */
    CRUMB(MM40T_LCD_STEP_BACKLIGHT);
    gpio_config_t bl = {.pin_bit_mask = 1ULL << MM40T_LCD_PIN_BL, .mode = GPIO_MODE_OUTPUT};
    ESP_RETURN_ON_ERROR(gpio_config(&bl), TAG, "backlight pin");
    gpio_set_level(MM40T_LCD_PIN_BL, LCD_BL_OFF);

    CRUMB(MM40T_LCD_STEP_SPI_BUS);
    spi_bus_config_t bus = {
        .mosi_io_num = MM40T_LCD_PIN_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = MM40T_LCD_PIN_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = LCD_HRES * LCD_BUF_LINES * sizeof(uint16_t),
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO), TAG, "SPI bus");

    CRUMB(MM40T_LCD_STEP_PANEL_IO);
    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num = MM40T_LCD_PIN_DC,
        .cs_gpio_num = MM40T_LCD_PIN_CS,
        .pclk_hz = LCD_PCLK_HZ,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = 0,
        .trans_queue_depth = 10,
    };
    err = esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t) LCD_HOST, &io_cfg, &io);
    if (err != ESP_OK) goto fail_bus;

    CRUMB(MM40T_LCD_STEP_PANEL);
    esp_lcd_panel_dev_config_t pc = {
        .reset_gpio_num = MM40T_LCD_PIN_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    err = esp_lcd_new_panel_st7789(io, &pc, &s_panel);
    if (err != ESP_OK) goto fail_io;
    if ((err = esp_lcd_panel_reset(s_panel)) != ESP_OK) goto fail_panel;
    if ((err = esp_lcd_panel_init(s_panel)) != ESP_OK) goto fail_panel;
    esp_lcd_panel_invert_color(s_panel, true);
    esp_lcd_panel_swap_xy(s_panel, true);
    orient_apply(s_orient);
    esp_lcd_panel_set_gap(s_panel, LCD_GAP_X, LCD_GAP_Y);

    const lvgl_port_display_cfg_t dcfg = {
        .io_handle = io,
        .panel_handle = s_panel,
        .buffer_size = LCD_HRES * LCD_BUF_LINES,
        .double_buffer = true,
        .hres = LCD_HRES,
        .vres = LCD_VRES,
        .monochrome = false,
        .rotation = {.swap_xy = true, .mirror_x = s_orient & 1, .mirror_y = (s_orient >> 1) & 1},
        .color_format = LV_COLOR_FORMAT_RGB565,
        .flags = {.buff_dma = true, .buff_spiram = false, .swap_bytes = true, .sw_rotate = false},
    };
    CRUMB(MM40T_LCD_STEP_ADD_DISP);
    lv_disp_t *disp = lvgl_port_add_disp(&dcfg);
    if (!disp) { err = ESP_FAIL; goto fail_panel; }

    CRUMB(MM40T_LCD_STEP_PAGES);
    size_t int_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL), ps_before = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    bool built = false;
    if (lvgl_port_lock(MM40T_LCD_LOCK_MS)) {
        built = build_screen();
        lvgl_port_unlock();
    } else {
        ESP_LOGW(TAG, "LVGL lock not obtained within %d ms while building the pages", MM40T_LCD_LOCK_MS);
    }
    if (!built) { err = ESP_ERR_TIMEOUT; goto fail_disp; }
    esp_lcd_panel_disp_on_off(s_panel, true);
    vTaskDelay(pdMS_TO_TICKS(80));            /* let the first frame reach the glass before the light comes on */
    CRUMB(MM40T_LCD_STEP_LIGHT);
    gpio_set_level(MM40T_LCD_PIN_BL, LCD_BL_ON);
    if (lvgl_port_lock(MM40T_LCD_LOCK_MS)) { s_screen_mode = 0xff; lvgl_port_unlock(); }   /* next refresh applies the night schedule */
    s_running = true;
    ESP_LOGI(TAG, "front LCD up: ST7789 %dx%d on SPI2 (MOSI %d SCLK %d CS %d DC %d RST %d BL %d), orientation preset %u",
             LCD_HRES, LCD_VRES, MM40T_LCD_PIN_MOSI, MM40T_LCD_PIN_SCLK, MM40T_LCD_PIN_CS, MM40T_LCD_PIN_DC,
             MM40T_LCD_PIN_RST, MM40T_LCD_PIN_BL, (unsigned) s_orient);
    ESP_LOGI(TAG, "LCD pages: 5 rotating every %d s + FAULT override, LVGL task prio %d stack %d (PSRAM); "
             "heap free after init: internal %u (pages used %d), PSRAM %u (pages used %d), internal min %u",
             LCD_PAGE_MS / 1000, LCD_TASK_PRIO, LCD_TASK_STACK,
             (unsigned) heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (int) (int_before - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             (unsigned) heap_caps_get_free_size(MALLOC_CAP_SPIRAM), (int) (ps_before - heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
             (unsigned) heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    return ESP_OK;

fail_disp:
    lvgl_port_remove_disp(disp);

fail_panel:
    esp_lcd_panel_del(s_panel);
    s_panel = NULL;
fail_io:
    esp_lcd_panel_io_del(io);
fail_bus:
    spi_bus_free(LCD_HOST);
    ESP_LOGW(TAG, "front LCD not started (%s); mining carries on without it", esp_err_to_name(err));
    return err;
}

static void lcd_task(void *arg)
{
    (void) arg;
    ESP_LOGI(TAG, "init step 1/%d: %s (background task, t=%lld ms)", MM40T_LCD_STEPS, mm40t_lcd_step_name(MM40T_LCD_STEP_START),
             (long long) (esp_timer_get_time() / 1000));
    esp_err_t e = lcd_bringup();
    if (e != ESP_OK) ESP_LOGW(TAG, "front LCD unavailable (%s); mining and the web UI are not affected", esp_err_to_name(e));
    vTaskDelete(NULL);
}

/* Returns at once: the panel is brought up in a short-lived background task, so a slow or stuck LCD can never delay
 * boot (the 40t.5/.6 main task hung here twice). Success is reported by mm40t_lcd_running() and the "front LCD up" log. */
esp_err_t mm40t_lcd_init(GlobalState *gs)
{
    s_gs = gs;
    if (xTaskCreate(lcd_task, "lcd_init", 8192, NULL, 3, NULL) != pdPASS) {
        ESP_LOGW(TAG, "could not start the LCD init task; continuing without the front LCD");
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
