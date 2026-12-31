// Host preview of the 40T front LCD: renders the real page code (main/mm40t/mm40t_lcd_pages.c) with LVGL into a
// 320x170 RGB565 buffer and writes one PPM per page. Data = sample values like the mockups.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "lvgl.h"
#include "mm40t_lcd_pages.h"
#include "mm40t_core.h"

#include <time.h>
static uint16_t fb[170][320];
static unsigned long flushed_px;
static uint8_t draw_buf[320 * 170 * 2];

static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    uint16_t *p = (uint16_t *) px;
    flushed_px += (unsigned long) (a->x2 - a->x1 + 1) * (a->y2 - a->y1 + 1);
    for (int y = a->y1; y <= a->y2; y++)
        for (int x = a->x1; x <= a->x2; x++) fb[y][x] = *p++;
    lv_display_flush_ready(d);
}

static uint32_t tick_ms;
static uint32_t tick_cb(void) { return tick_ms; }

static void save(const char *path)
{
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n320 170\n255\n");
    for (int y = 0; y < 170; y++)
        for (int x = 0; x < 320; x++) {
            uint16_t c = fb[y][x];
            uint8_t rgb[3] = {(uint8_t) (((c >> 11) & 31) * 255 / 31), (uint8_t) (((c >> 5) & 63) * 255 / 63), (uint8_t) ((c & 31) * 255 / 31)};
            fwrite(rgb, 1, 3, f);
        }
    fclose(f);
}

static void render(void) { for (int i = 0; i < 5; i++) { tick_ms += 50; lv_timer_handler(); } lv_refr_now(NULL); }

int main(int argc, char **argv)
{
    const char *out = argc > 1 ? argv[1] : ".";
    lv_init();
    lv_tick_set_cb(tick_cb);
    lv_display_t *d = lv_display_create(320, 170);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, draw_buf, NULL, sizeof draw_buf, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush);

    lv_mem_monitor_t m0, m1;
    lv_mem_monitor(&m0);
    static char text[MM40T_LCD_LINES][MM40T_LCD_LINE_LEN];
    if (!mm40t_lcd_pages_build(lv_screen_active(), text)) { fprintf(stderr, "build failed\n"); return 1; }

    mm40t_lcd_view_t v = {0};
    v.hashrate_ghs = 30560; v.expected_ghs = 30600; v.ip = "192.0.2.40"; v.iface = "ethernet"; v.hostname = "MagicMiner40T";
    v.profile = "Power Saving"; v.freq_mhz = 500; v.volt_mv = 11000; v.chip_c = 65.0f; v.board_c = 51.3f; v.target_c = 65;
    v.fan_pct = 33; v.fan_rpm = 1772; v.fan2_rpm = 1882; v.power_w = 487; v.psu_v = 10.98f; v.psu_a = 44.4f; v.ac_v = 117;
    v.pool_configured = v.net_up = v.pool_ready = true; v.shares_ok = 55; v.uptime_s = 3600 + 12 * 60;
    v.npools = 2; v.split_on = true; v.safety_state = MM40T_STATE_RUNNING;
    v.pools[0] = (mm40t_lcd_pool_t) {"stratum+tcp://canada.sample-pools.nl:9999", 50, true, false, 31, 0};
    v.pools[1] = (mm40t_lcd_pool_t) {"stratum+tcp://second-pool.example:3333", 50, true, false, 24, 0};
    static const float trend[16] = {29.8f, 30.1f, 30.4f, 30.2f, 30.6f, 30.5f, 30.3f, 30.7f, 30.5f, 30.6f, 30.4f, 30.8f, 30.6f, 30.5f, 30.7f, 30.56f};
    int64_t now = 0;
    for (int i = 0; i < 16; i++) { v.hashrate_ghs = trend[i] * 1000; mm40t_lcd_pages_update(&v, now); now += 60LL * 1000000; }
    v.hashrate_ghs = 30560;
    mm40t_lcd_pages_update(&v, now - 1);
    lv_mem_monitor(&m1);

    static const char *names[] = {"1-main", "2-thermals", "3-power", "4-pools", "5-network", "6-fault"};
    char path[512];
    for (int p = 0; p < 5; p++) { mm40t_lcd_pages_show(p); render(); snprintf(path, sizeof path, "%s/%s.ppm", out, names[p]); save(path); }
    /* 4-pool split with failover */
    v.npools = 4; v.failover = true;
    v.pools[2] = (mm40t_lcd_pool_t) {"stratum+tcp://public-pool.io:21496", 0, false, false, 3, 1};
    v.pools[3] = (mm40t_lcd_pool_t) {"stratum+tcp://solo.ckpool.org:3333", 0, true, true, 0, 0};
    mm40t_lcd_pages_update(&v, now - 1); mm40t_lcd_pages_show(3); render();
    snprintf(path, sizeof path, "%s/4b-pools-4way.ppm", out); save(path);
    v.npools = 2; v.failover = false;
    /* FAULT override */
    v.safety_state = MM40T_STATE_FAULT; v.last_trip = MM40T_TRIP_ASIC_HOT;
    bool f = mm40t_lcd_pages_update(&v, now - 1); render();
    snprintf(path, sizeof path, "%s/%s.ppm", out, names[5]); save(path);
    mm40t_lcd_pages_next(); render();   /* rotation must not leave FAULT */
    uint16_t px_fault = fb[85][4];
    v.safety_state = MM40T_STATE_RUNNING;
    bool f2 = mm40t_lcd_pages_update(&v, now - 1); render();
    uint16_t px_main = fb[85][4];
    printf("fault override: shown=%d stays-through-rotation=%d cleared=%d back-to-main=%d\n", f, px_fault != 0x0861 ? 1 : 0, !f2, px_main != px_fault);
    /* BLOCK FOUND takeover: animation frames every 100 ms tick (same timer period as the firmware), sample block values */
    {
        mm40t_lcd_view_t b = v;
        b.npools = 1; b.split_on = false; b.pools[0] = (mm40t_lcd_pool_t) {"stratum+tcp://192.0.2.224:7331", 100, true, false, 55, 0};
        b.block_show = true; b.block_count = 1; b.block_height = 989421; b.block_diff = 2.13e14; b.block_net_diff = 1.35e14;
        b.block_epoch_s = 1796946900; /* 2026-12-10 18:55 EST (sample) */
        snprintf(b.block_pool, sizeof b.block_pool, "192.0.2.224");
        lv_mem_monitor_t q0, q1; lv_mem_monitor(&q0);
        bool fb_ = mm40t_lcd_pages_update(&b, now - 1);
        lv_mem_monitor(&q1);
        struct timespec t0, t1; unsigned long px0 = flushed_px; double busy = 0;
        for (int i = 0; i < 90; i++) {
            clock_gettime(CLOCK_MONOTONIC, &t0);
            tick_ms += 100; lv_timer_handler(); lv_refr_now(NULL);
            clock_gettime(CLOCK_MONOTONIC, &t1); busy += (t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6;
            { snprintf(path, sizeof path, "%s/anim/f%03d.raw", out, i); save(path); }
        }
        printf("block animation: %.3f ms/frame host CPU, %lu px flushed per frame on average (%.0f%% of the 54400 px screen)\n", busy / 90, (flushed_px - px0) / 90, (flushed_px - px0) / 90.0 / 543.0);
        snprintf(path, sizeof path, "%s/7-block-found.ppm", out); save(path);
        printf("block page: shown=%d fault_flag=%d block_shown=%d\n", mm40t_lcd_pages_block_shown(), fb_, mm40t_lcd_pages_block_shown());
        /* a safety trip during the block screen must win, and the block screen must come back once the fault clears */
        b.safety_state = MM40T_STATE_FAULT; b.last_trip = MM40T_TRIP_ASIC_HOT;
        bool f3 = mm40t_lcd_pages_update(&b, now - 1); tick_ms += 100; lv_timer_handler(); lv_refr_now(NULL);
        printf("fault during block: fault=%d block_shown=%d\n", f3, mm40t_lcd_pages_block_shown());
        snprintf(path, sizeof path, "%s/7c-fault-over-block.ppm", out); save(path);
        b.safety_state = MM40T_STATE_RUNNING;
        mm40t_lcd_pages_update(&b, now - 1);
        printf("fault cleared, block still due: block_shown=%d\n", mm40t_lcd_pages_block_shown());
        mm40t_lcd_pages_next(); printf("rotation ignored during block: %d\n", mm40t_lcd_pages_block_shown());
        b.block_test = true; mm40t_lcd_pages_update(&b, now - 1);
        for (int i = 0; i < 12; i++) { tick_ms += 100; lv_timer_handler(); } lv_refr_now(NULL);
        snprintf(path, sizeof path, "%s/7b-block-test.ppm", out); save(path);
        /* after the timeout the screen returns to MAIN with the small marker, and the timer stops */
        b.block_show = false; b.block_test = false; mm40t_lcd_pages_update(&b, now - 1); render();
        snprintf(path, sizeof path, "%s/1b-main-after-block.ppm", out); save(path);
        printf("after timeout: block_shown=%d; LVGL mem for page content update: %u B (pages total see above)\n", mm40t_lcd_pages_block_shown(), (unsigned) (q0.free_size - q1.free_size));
        lv_mem_monitor_t m2; lv_mem_monitor(&m2);
        printf("LVGL pool used overall after all pages incl. block: %u B\n", (unsigned) (m2.total_size - m2.free_size));
    }
    /* 40t.17 shutdown screens: SHUTTING DOWN (cooling) and SAFE TO UNPLUG; a pinned block screen loses to them, FAULT wins */
    {
        mm40t_lcd_view_t d = v;
        d.safety_state = MM40T_STATE_OFF; d.board_c = 52.4f; d.hashrate_ghs = 0;
        d.sd_phase = MM40T_SD_COOLING; d.sd_cool_s = 17; d.sd_rail_mv = 120; d.block_show = true; d.block_count = 1;
        mm40t_lcd_pages_update(&d, now - 1); render();
        printf("shutdown page: shown=%d block_shown=%d\n", mm40t_lcd_pages_shutdown_shown(), mm40t_lcd_pages_block_shown());
        snprintf(path, sizeof path, "%s/8-shutting-down.ppm", out); save(path);
        d.sd_phase = MM40T_SD_SAFE; d.board_c = 41.0f;
        mm40t_lcd_pages_update(&d, now - 1); render();
        snprintf(path, sizeof path, "%s/8b-safe-to-unplug.ppm", out); save(path);
        d.safety_state = MM40T_STATE_FAULT; d.last_trip = MM40T_TRIP_PSU_OFF_FAIL; d.sd_phase = MM40T_SD_FAILED;
        bool f4 = mm40t_lcd_pages_update(&d, now - 1); render();
        printf("failed shutdown: fault=%d shutdown_shown=%d\n", f4, mm40t_lcd_pages_shutdown_shown());
        snprintf(path, sizeof path, "%s/8c-shutdown-failed-fault.ppm", out); save(path);
        d.safety_state = MM40T_STATE_RUNNING; d.sd_phase = MM40T_SD_NONE; d.block_show = false;
        mm40t_lcd_pages_update(&d, now - 1);
    }
    /* 40t.3 scheduled standby: blue STANDBY screen with the resume time; held at boot without network time */
    {
        mm40t_lcd_view_t d = v;
        d.safety_state = MM40T_STATE_OFF; d.board_c = 36.0f; d.hashrate_ghs = 0; d.fan_pct = 25;
        d.sd_phase = MM40T_SD_SAFE; d.sd_rail_mv = 120; d.standby = 1; d.resume_min = 7 * 60;
        mm40t_lcd_pages_update(&d, now - 1); render();
        printf("standby page: shown=%d standby_shown=%d\n", mm40t_lcd_pages_shutdown_shown(), mm40t_lcd_pages_standby_shown());
        snprintf(path, sizeof path, "%s/9-scheduled-standby.ppm", out); save(path);
        d.sd_phase = MM40T_SD_NONE; d.standby = 2; d.resume_min = -1;
        mm40t_lcd_pages_update(&d, now - 1); render();
        snprintf(path, sizeof path, "%s/9b-standby-waiting-for-time.ppm", out); save(path);
        d.safety_state = MM40T_STATE_FAULT; d.last_trip = MM40T_TRIP_PSU_OFF_FAIL;
        mm40t_lcd_pages_update(&d, now - 1); render();
        printf("fault during standby: standby_shown=%d\n", mm40t_lcd_pages_standby_shown());
        snprintf(path, sizeof path, "%s/9c-fault-over-standby.ppm", out); save(path);
        d.safety_state = MM40T_STATE_RUNNING; d.sd_phase = MM40T_SD_NONE; d.standby = 0;
        mm40t_lcd_pages_update(&d, now - 1);
    }
    /* no data at boot */
    mm40t_lcd_view_t z = {0};
    z.iface = "none"; z.safety_state = MM40T_STATE_OFF;
    mm40t_lcd_pages_update(&z, now); mm40t_lcd_pages_show(0); render();
    snprintf(path, sizeof path, "%s/0-boot-main.ppm", out); save(path);
    mm40t_lcd_pages_show(4); render();
    snprintf(path, sizeof path, "%s/0-boot-network.ppm", out); save(path);
    printf("LVGL pool: %u used by pages (of %u), frag %u%%\n", (unsigned) (m0.free_size - m1.free_size), (unsigned) m1.total_size, m1.frag_pct);
    return 0;
}
