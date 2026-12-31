// Costean OS - Magic Miner 40T front LCD: the text and gauge values of every page (pure functions, no hardware,
// host-testable). Layout follows the approved mockups in docs (320x170, copper theme, LVGL Montserrat fonts).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MM40T_LCD_LINE_LEN 96
#define MM40T_LCD_POOLS 4
#define MM40T_LCD_SPARK 60          /* 1 h of hashrate, one point per minute */

/* LVGL built-in Montserrat sizes the 40T enables (lv_conf.h). Index into mm40t_lcd_fontw.h. */
typedef enum { MM40T_F10, MM40T_F12, MM40T_F14, MM40T_F16, MM40T_F20, MM40T_F28, MM40T_F40, MM40T_FONTS } mm40t_lcd_font_t;

typedef enum { MM40T_PAGE_MAIN, MM40T_PAGE_THERMALS, MM40T_PAGE_POWER, MM40T_PAGE_POOLS, MM40T_PAGE_NETWORK,
               MM40T_PAGE_ROTATION, MM40T_PAGE_FAULT = MM40T_PAGE_ROTATION, MM40T_PAGE_BLOCK, MM40T_PAGE_SHUTDOWN, MM40T_PAGES } mm40t_lcd_page_t;

typedef enum {
    /* main */
    E_M_HASH, E_M_UNIT, E_M_PCT, E_M_OK, E_M_REJ, E_M_POOL, E_M_IP, E_M_UP, E_M_BLOCKS,
    /* thermals */
    E_T_CHIP, E_T_BOARD, E_T_TARGET, E_T_DIE, E_T_FAN1_PCT, E_T_FAN1_RPM, E_T_FAN2_PCT, E_T_FAN2_RPM,
    /* power */
    E_P_W, E_P_UNIT, E_P_PROFILE, E_P_EFF, E_P_VOUT, E_P_IOUT, E_P_VIN, E_P_FOOT,
    /* pools: 4 rows */
    E_PL_NAME0, E_PL_NAME1, E_PL_NAME2, E_PL_NAME3,
    E_PL_PCT0, E_PL_PCT1, E_PL_PCT2, E_PL_PCT3,
    E_PL_HEALTH0, E_PL_HEALTH1, E_PL_HEALTH2, E_PL_HEALTH3,
    E_PL_OK0, E_PL_OK1, E_PL_OK2, E_PL_OK3,
    E_PL_REJ0, E_PL_REJ1, E_PL_REJ2, E_PL_REJ3,
    E_PL_SPLIT, E_PL_FAILOVER, E_PL_TOTAL,
    /* network */
    E_N_IF, E_N_STATE, E_N_IP, E_N_HOST, E_N_WIFI, E_N_URL,
    /* fault override */
    E_F_TITLE, E_F_REASON, E_F_SUB, E_F_FOOT,
    /* BLOCK FOUND takeover (below FAULT in priority) */
    E_B_TITLE, E_B_HEIGHT, E_B_POOL, E_B_DIFF, E_B_FOOT,
    /* 40t.17 SHUTTING DOWN / SAFE TO UNPLUG (below FAULT, above BLOCK FOUND) */
    E_S_TITLE, E_S_SUB, E_S_DETAIL, E_S_FOOT,
    MM40T_LCD_LINES
} mm40t_lcd_line_t;

/* Pixel width available to each text element and the font it is drawn in. */
int mm40t_lcd_line_budget(mm40t_lcd_line_t id);
mm40t_lcd_font_t mm40t_lcd_line_font(mm40t_lcd_line_t id);
int mm40t_lcd_font_px(mm40t_lcd_font_t f);                         /* 10, 12, ... 40 */
/* Width in px (glyph advances, UTF-8 aware for the degree sign and bullet) of the widest '\n' segment. */
int mm40t_lcd_text_px(const char *text, mm40t_lcd_font_t f);
/* true when every element fits its budget. */
bool mm40t_lcd_lines_fit(char lines[MM40T_LCD_LINES][MM40T_LCD_LINE_LEN]);

typedef struct {
    const char *host;           /* full host or URL */
    uint16_t effective_pct;     /* share of work now */
    bool healthy, backup;
    uint64_t ok, rej;
} mm40t_lcd_pool_t;

typedef struct {
    float hashrate_ghs, expected_ghs;
    const char *ip;              /* "" when there is no address yet */
    const char *iface;           /* "ethernet", "wifi", "hotspot", "none" */
    const char *ap_ssid;         /* setup hotspot name ("" / NULL = unknown); used while iface is "hotspot" */
    const char *hostname;
    const char *profile;         /* "Power Saving" ... */
    float freq_mhz;
    uint16_t volt_mv;
    float chip_c, board_c;       /* <= 0 means no reading */
    float die_max_c;             /* 40t.7 experimental display-only hottest BM1370 die temp; <= 0 = hidden */
    uint8_t die_max_chip;        /* 1..30 chip number for die_max_c */
    float target_c;
    float fan_pct;
    uint16_t fan_rpm, fan2_rpm;
    float power_w, psu_v, psu_a, ac_v;
    bool power_estimated;
    bool pool_configured, net_up, pool_ready;
    uint64_t shares_ok, shares_rej;
    uint64_t uptime_s;
    int npools;                  /* participants shown on the pools page (0..4) */
    mm40t_lcd_pool_t pools[MM40T_LCD_POOLS];
    bool split_on, failover;
    int safety_state;            /* mm40t_state_t */
    int last_trip;               /* mm40t_trip_t */
    /* BLOCK FOUND: the driver sets block_show while the takeover screen is due (FAULT still wins over it). */
    bool block_show, block_test; /* block_test: manual preview, footer says so */
    uint32_t block_count;        /* blocks found since boot (also drives the small marker on the main page) */
    uint32_t block_height;       /* 0 = unknown */
    double block_diff, block_net_diff;
    int64_t block_epoch_s;       /* wall clock (UTC seconds) when found; < 1.7e9 = clock not synced */
    char block_pool[48];         /* pool name at that moment ("" = unknown) */
    /* 40t.17 safe shutdown */
    int sd_phase;                /* mm40t_sd_phase_t (0 = none) */
    uint32_t sd_cool_s;          /* seconds of cooling after the rail went off */
    uint16_t sd_rail_mv;         /* rail readback after OFF */
    /* 40t.3 scheduled standby: 0 none, 1 the schedule has the board off, 2 held at boot until network time is set */
    uint8_t standby;
    int16_t resume_min;          /* local minute of the day when mining resumes, -1 unknown */
} mm40t_lcd_view_t;

/* Non-text values the pages draw (gauges and bars), in 0..1000 per mille. */
typedef struct {
    int gauge;                   /* hashrate / expected */
    int chip_bar, board_bar, target_mark;
    int fan_bar;
    int pool_w[MM40T_LCD_POOLS]; /* split bar segment widths, sum 1000 when any */
    int npools;
    bool fault;                  /* full-screen override (FAULT or COOLING after a trip) */
    bool block;                  /* BLOCK FOUND takeover is due and no fault is up (FAULT outranks it) */
    bool shutdown;               /* 40t.17: SHUTTING DOWN / SAFE TO UNPLUG screen (FAULT outranks it, it outranks BLOCK) */
    bool sd_safe;                /* that screen is the green SAFE TO UNPLUG one */
    bool sd_standby;             /* 40t.3: that screen is the blue SCHEDULED STANDBY one (follows dim/off/timeout) */
} mm40t_lcd_gauges_t;

void mm40t_lcd_format(const mm40t_lcd_view_t *v, char lines[MM40T_LCD_LINES][MM40T_LCD_LINE_LEN], mm40t_lcd_gauges_t *g);
#define MM40T_HOTSPOT_IP "192.168.4.1"   /* esp-netif default for the setup hotspot */
void mm40t_lcd_wifi_qr(const char *ssid, char *out, size_t n);   /* "WIFI:T:nopass;S:<escaped>;;" */
void mm40t_lcd_hashrate(float ghs, char *num, size_t n, const char **unit);  /* "30.56" + "TH/s" */
void mm40t_lcd_uptime(uint64_t s, char *out, size_t n);           /* "1h 12m", "3d 4h", "42s" */
void mm40t_lcd_host(const char *url, char *out, size_t n);        /* "stratum+tcp://pool.example:3333" -> "pool.example" */
void mm40t_lcd_pool_name(const char *url, char *out, size_t n);   /* "canada.sample-pools.nl" -> "sample-pools" */
const char *mm40t_lcd_trip_short(int trip);
void mm40t_lcd_diff(double d, char *out, size_t n);               /* 118.4e12 -> "118.4T" (K M G T P E) */
/* UTC seconds -> "Dec 10, 3:42 PM EST" in US Eastern time (EST/EDT by the US DST rules); "" when t is not a real date. */
void mm40t_lcd_et_clock(int64_t utc_s, char *out, size_t n);
/* Animated-particle maths for the BLOCK FOUND screen (pure, host-tested): firework spark offset from its burst centre. */
void mm40t_lcd_spark_pos(int dir, int ndir, int age, int speed, int *dx, int *dy);                       /* "Chip over 80 °C" */

/* 1 h sparkline: one sample per minute, oldest first when read. */
typedef struct { float v[MM40T_LCD_SPARK]; int head, count; } mm40t_spark_t;
void mm40t_spark_push(mm40t_spark_t *s, float v);
/* Fills out[0..count) oldest first scaled to 0..1000 between the min and max of the window; returns count. */
int mm40t_spark_scaled(const mm40t_spark_t *s, int out[MM40T_LCD_SPARK]);
