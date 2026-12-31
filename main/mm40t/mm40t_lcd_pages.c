// Costean OS - Magic Miner 40T front LCD pages (LVGL only: no ESP-IDF calls, so the same code renders the
// host preview in tools/mm40t_lcd_preview). Layout = the approved mockups (Dec 10), 320x170, copper theme.
#include "mm40t_lcd_pages.h"
#include <stdio.h>
#include <string.h>

#define LCD_HRES 320
#define LCD_VRES 170

/* LVGL built-in Montserrat, in mm40t_lcd_font_t order (sizes enabled for the 40T in lv_conf.h). */
static const lv_font_t *const k_font[MM40T_FONTS] = {
    &lv_font_montserrat_10, &lv_font_montserrat_12, &lv_font_montserrat_14, &lv_font_montserrat_16,
    &lv_font_montserrat_20, &lv_font_montserrat_28, &lv_font_montserrat_40,
};

static lv_obj_t *s_lbl[MM40T_LCD_LINES];
static lv_obj_t *s_page[MM40T_PAGES];
static lv_obj_t *s_qr, *s_qr_none;
static int s_cur_page;
static bool s_fault_shown, s_block_shown, s_sd_shown;
static int s_sd_style_drawn;   /* 0 shutting down (amber), 1 safe (green), 2 scheduled standby (blue) */
static bool s_sd_standby_shown;
static lv_obj_t *s_sd_frame, *s_sd_icon;
static char s_qr_url[MM40T_LCD_LINE_LEN];

/* ---------- theme (approved mockups, Dec 10) ---------- */
#define C_BG        lv_color_make(10, 11, 14)
#define C_LINE      lv_color_make(48, 44, 40)
#define C_TRACK     lv_color_make(36, 35, 34)
#define C_ARC_BG    lv_color_make(40, 38, 36)
#define C_COPPER    lv_color_make(232, 140, 78)
#define C_COPPER_HI lv_color_make(255, 176, 110)
#define C_TEXT      lv_color_make(240, 236, 230)
#define C_MUTE      lv_color_make(150, 146, 140)
#define C_GREEN     lv_color_make(92, 242, 166)
#define C_YELLOW    lv_color_make(246, 203, 110)
#define C_RED       lv_color_make(240, 84, 74)
#define C_BLUE      lv_color_make(90, 176, 255)
#define C_SPARK     lv_color_make(96, 56, 32)
#define C_FAULT_BG  lv_color_make(120, 14, 12)
#define C_SD_BG     lv_color_make(70, 44, 8)       /* 40t.17 SHUTTING DOWN: dark amber */
#define C_SAFE_BG   lv_color_make(10, 78, 44)      /* 40t.17 SAFE TO UNPLUG: dark green */
#define C_STBY_BG   lv_color_make(12, 34, 74)      /* 40t.3 SCHEDULED STANDBY: dark blue */

static lv_color_t pool_color(int i)
{
    switch (i) { case 0: return C_COPPER; case 1: return C_BLUE; case 2: return C_GREEN; default: return C_YELLOW; }
}

/* main */
static lv_obj_t *s_arc, *s_spark_line, *s_spark_col[MM40T_LCD_SPARK], *s_spark_wait;
static lv_point_precise_t s_spark_pts[MM40T_LCD_SPARK];
static mm40t_spark_t s_spark;
static int64_t s_spark_next_us;
#define LCD_SPARK_US (60LL * 1000000)   /* one sparkline point a minute = 1 h window */
/* thermals */
typedef struct { lv_obj_t *fill; int w; } gbar_t;
static gbar_t s_bar_chip, s_bar_board, s_bar_fan[2];
static lv_obj_t *s_target_mark;
/* power */
static lv_obj_t *s_pill, *s_unit[4];
/* pools */
static lv_obj_t *s_seg[MM40T_LCD_POOLS], *s_seg_track, *s_pool_dot[MM40T_LCD_POOLS], *s_health_dot[MM40T_LCD_POOLS];
static int s_rows_layout = -1;
/* network */
static lv_obj_t *s_icon_eth, *s_icon_wifi;
/* dim overlay */
static lv_obj_t *s_dim;
static char (*s_text)[MM40T_LCD_LINE_LEN];

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, lv_color_t c, int radius)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, c, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *text(lv_obj_t *parent, const char *s, int x, int y, int w, mm40t_lcd_font_t f, lv_color_t c, lv_text_align_t al)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_CLIP);
    if (w > 0) lv_obj_set_width(l, w);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_style_text_font(l, k_font[f], 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_obj_set_style_text_align(l, al, 0);
    lv_label_set_text(l, s);
    return l;
}

/* A text element whose content comes from mm40t_lcd_format (font and width from the fit table). */
static lv_obj_t *elem(lv_obj_t *parent, mm40t_lcd_line_t id, int x, int y, lv_color_t c, lv_text_align_t al)
{
    lv_obj_t *l = text(parent, "", x, y, mm40t_lcd_line_budget(id) + 2, mm40t_lcd_line_font(id), c, al);
    s_lbl[id] = l;
    return l;
}

static lv_obj_t *new_page(lv_obj_t *scr, const char *title)
{
    lv_obj_t *p = box(scr, 0, 0, LCD_HRES, LCD_VRES, C_BG, 0);
    lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
    if (title) {
        lv_obj_t *a = text(p, "COSTEAN", 8, 4, 0, MM40T_F10, C_COPPER, LV_TEXT_ALIGN_LEFT);
        lv_obj_set_style_text_letter_space(a, 1, 0);
        text(p, "OS 40T", 8 + mm40t_lcd_text_px("COSTEAN", MM40T_F10) + 7 + 5, 4, 0, MM40T_F10, C_MUTE, LV_TEXT_ALIGN_LEFT);
        text(p, title, 160, 4, 152, MM40T_F10, C_TEXT, LV_TEXT_ALIGN_RIGHT);
        box(p, 8, 20, 304, 1, C_LINE, 0);
    }
    return p;
}

/* Bar with a green -> yellow -> red gradient across `span` (per mille of the bar width; 1000 = the whole bar).
 * The fill is a clipping box whose width follows the value; the gradient inside stays fixed, as in the mockup. */
static gbar_t gbar(lv_obj_t *parent, int x, int y, int w, int h, int span)
{
    gbar_t b = {.w = w};
    box(parent, x, y, w, h, C_TRACK, h / 2);
    b.fill = box(parent, x, y, 0, h, C_TRACK, h / 2);
    lv_obj_set_style_clip_corner(b.fill, true, 0);
    int gw = w * 1000 / span, half = gw / 2;
    lv_obj_t *g1 = box(b.fill, 0, 0, half, h, C_GREEN, 0);
    lv_obj_set_style_bg_grad_color(g1, C_YELLOW, 0);
    lv_obj_set_style_bg_grad_dir(g1, LV_GRAD_DIR_HOR, 0);
    lv_obj_t *g2 = box(b.fill, half, 0, gw - half, h, C_YELLOW, 0);
    lv_obj_set_style_bg_grad_color(g2, C_RED, 0);
    lv_obj_set_style_bg_grad_dir(g2, LV_GRAD_DIR_HOR, 0);
    return b;
}

static void gbar_set(gbar_t *b, int permille)
{
    int w = b->w * permille / 1000;
    if (lv_obj_get_width(b->fill) != w) lv_obj_set_width(b->fill, w);
}

/* ---- own icons from simple shapes ---- */
static void icon_thermo(lv_obj_t *p, int x, int y)
{
    lv_obj_t *t = box(p, x + 3, y, 5, 11, C_BG, 3);
    lv_obj_set_style_border_color(t, C_COPPER, 0);
    lv_obj_set_style_border_width(t, 1, 0);
    box(p, x + 1, y + 8, 9, 9, C_COPPER, LV_RADIUS_CIRCLE);
}

static lv_obj_t *icon_eth(lv_obj_t *p, int x, int y)
{
    lv_obj_t *g = box(p, x, y, 14, 14, C_BG, 0);
    lv_obj_set_style_bg_opa(g, LV_OPA_TRANSP, 0);
    lv_obj_t *r = box(g, 0, 0, 14, 10, C_BG, 2);
    lv_obj_set_style_border_color(r, C_COPPER, 0);
    lv_obj_set_style_border_width(r, 1, 0);
    for (int i = 0; i < 4; i++) box(g, 2 + i * 3, 10, 2, 3, C_COPPER, 0);
    return g;
}

static void build_main(lv_obj_t *p)
{
    const int cx = 84, cy = 92, r = 58, aw = 9;
    s_arc = lv_arc_create(p);
    lv_obj_set_size(s_arc, 2 * r + aw, 2 * r + aw);
    lv_obj_set_pos(s_arc, cx - r - aw / 2, cy - r - aw / 2);
    lv_arc_set_rotation(s_arc, 135);
    lv_arc_set_bg_angles(s_arc, 0, 270);
    lv_arc_set_range(s_arc, 0, 1000);
    lv_arc_set_value(s_arc, 0);
    lv_obj_remove_style(s_arc, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(s_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_pad_all(s_arc, 0, 0);
    lv_obj_set_style_arc_width(s_arc, aw, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_arc, C_ARC_BG, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_arc, aw, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_arc, C_COPPER, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(s_arc, true, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(s_arc, true, LV_PART_MAIN);
    /* expected-hashrate tick at the end of the scale (405 deg = lower right) */
    static lv_point_precise_t tick[2];
    const float c = 0.70710678f;
    tick[0].x = cx + (r - 7) * c; tick[0].y = cy + (r - 7) * c;
    tick[1].x = cx + (r + 7) * c; tick[1].y = cy + (r + 7) * c;
    lv_obj_t *tl = lv_line_create(p);
    lv_line_set_points(tl, tick, 2);
    lv_obj_set_style_line_color(tl, C_TEXT, 0);
    lv_obj_set_style_line_width(tl, 2, 0);

    elem(p, E_M_HASH, cx - 49, cy - 30, C_TEXT, LV_TEXT_ALIGN_CENTER);
    elem(p, E_M_UNIT, cx - 41, cy + 3, C_COPPER_HI, LV_TEXT_ALIGN_CENTER);
    elem(p, E_M_PCT, cx - 49, cy + 21, C_MUTE, LV_TEXT_ALIGN_CENTER);

    /* small gold marker once this boot has found a block (stays after the takeover screen ends) */
    elem(p, E_M_BLOCKS, 140, 4, C_YELLOW, LV_TEXT_ALIGN_RIGHT);
    const int x = 158;
    text(p, "SHARES", x, 25, 0, MM40T_F10, C_MUTE, LV_TEXT_ALIGN_LEFT);
    elem(p, E_M_OK, x, 36, C_GREEN, LV_TEXT_ALIGN_LEFT);
    elem(p, E_M_REJ, x + 70, 36, C_TEXT, LV_TEXT_ALIGN_LEFT);
    text(p, "POOL", x, 57, 0, MM40T_F10, C_MUTE, LV_TEXT_ALIGN_LEFT);
    elem(p, E_M_POOL, x, 68, C_TEXT, LV_TEXT_ALIGN_LEFT);
    text(p, "IP", x, 88, 0, MM40T_F10, C_MUTE, LV_TEXT_ALIGN_LEFT);
    elem(p, E_M_IP, x, 99, C_TEXT, LV_TEXT_ALIGN_LEFT);
    text(p, "UP", x + 92, 88, 0, MM40T_F10, C_MUTE, LV_TEXT_ALIGN_LEFT);
    elem(p, E_M_UP, x + 92, 99, C_TEXT, LV_TEXT_ALIGN_LEFT);
    text(p, "1 H", x, 121, 0, MM40T_F10, C_MUTE, LV_TEXT_ALIGN_LEFT);
    for (int i = 0; i < MM40T_LCD_SPARK; i++) {
        s_spark_col[i] = box(p, 0, 0, 3, 1, C_SPARK, 0);
        lv_obj_add_flag(s_spark_col[i], LV_OBJ_FLAG_HIDDEN);
    }
    s_spark_line = lv_line_create(p);
    lv_obj_set_style_line_color(s_spark_line, C_COPPER_HI, 0);
    lv_obj_set_style_line_width(s_spark_line, 2, 0);
    lv_obj_set_style_line_rounded(s_spark_line, true, 0);
    lv_obj_add_flag(s_spark_line, LV_OBJ_FLAG_HIDDEN);
    s_spark_wait = text(p, "collecting 1 h trend...", x + 26, 121, 0, MM40T_F10, C_MUTE, LV_TEXT_ALIGN_LEFT);
}

static void spark_draw(void)
{
    int v[MM40T_LCD_SPARK];
    int n = mm40t_spark_scaled(&s_spark, v);
    const int x0 = 158, x1 = 312, yb = 164, yt = 136;
    if (n < 2) {
        lv_obj_add_flag(s_spark_line, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_spark_wait, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_add_flag(s_spark_wait, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < MM40T_LCD_SPARK; i++) {
        if (i >= n) { lv_obj_add_flag(s_spark_col[i], LV_OBJ_FLAG_HIDDEN); continue; }
        int x = x0 + (x1 - x0) * i / (n - 1);
        int y = yb - (yb - yt) * v[i] / 1000;
        s_spark_pts[i].x = x; s_spark_pts[i].y = y;
        int next = (i + 1 < n) ? x0 + (x1 - x0) * (i + 1) / (n - 1) : x + 1;
        int w = next - x; if (w < 1) w = 1;
        lv_obj_set_pos(s_spark_col[i], x, y);
        lv_obj_set_size(s_spark_col[i], w, yb - y + 1);
        lv_obj_clear_flag(s_spark_col[i], LV_OBJ_FLAG_HIDDEN);
    }
    lv_line_set_points(s_spark_line, s_spark_pts, n);
    lv_obj_clear_flag(s_spark_line, LV_OBJ_FLAG_HIDDEN);
}

static void build_thermals(lv_obj_t *p)
{
    icon_thermo(p, 8, 30);
    static const char *names[2] = {"Chip", "Board"};
    static const mm40t_lcd_line_t vals[2] = {E_T_CHIP, E_T_BOARD};
    for (int i = 0; i < 2; i++) {
        int y = 30 + i * 36;
        text(p, names[i], 24, y, 0, MM40T_F12, C_MUTE, LV_TEXT_ALIGN_LEFT);
        elem(p, vals[i], 100, y - 5, C_TEXT, LV_TEXT_ALIGN_RIGHT);
        text(p, "\xC2\xB0" "C", 153, y + 3, 0, MM40T_F10, C_MUTE, LV_TEXT_ALIGN_LEFT);
        gbar_t b = gbar(p, 176, y + 2, 136, 12, 1000);
        if (i == 0) s_bar_chip = b; else s_bar_board = b;
    }
    s_target_mark = box(p, 176, 28, 2, 20, C_TEXT, 0);
    elem(p, E_T_TARGET, 176, 46, C_MUTE, LV_TEXT_ALIGN_CENTER);
    text(p, "FANS", 8, 100, 0, MM40T_F10, C_MUTE, LV_TEXT_ALIGN_LEFT);
    elem(p, E_T_DIE, 120, 100, C_COPPER_HI, LV_TEXT_ALIGN_RIGHT);
    static const mm40t_lcd_line_t pct[2] = {E_T_FAN1_PCT, E_T_FAN2_PCT}, rpm[2] = {E_T_FAN1_RPM, E_T_FAN2_RPM};
    for (int i = 0; i < 2; i++) {
        int y = 116 + i * 24;
        text(p, i ? "Fan 2" : "Fan 1", 8, y, 0, MM40T_F12, C_TEXT, LV_TEXT_ALIGN_LEFT);
        s_bar_fan[i] = gbar(p, 52, y + 3, 166, 10, 600);
        elem(p, pct[i], 224, y, C_TEXT, LV_TEXT_ALIGN_LEFT);
        elem(p, rpm[i], 260, y + 2, C_MUTE, LV_TEXT_ALIGN_LEFT);
    }
}

static void build_power(lv_obj_t *p)
{
    text(p, LV_SYMBOL_CHARGE, 9, 32, 0, MM40T_F20, C_COPPER, LV_TEXT_ALIGN_LEFT);
    elem(p, E_P_W, 28, 22, C_COPPER_HI, LV_TEXT_ALIGN_LEFT);
    elem(p, E_P_UNIT, 140, 44, C_TEXT, LV_TEXT_ALIGN_LEFT);
    s_pill = box(p, 200, 30, 112, 18, C_BG, 9);
    lv_obj_set_style_border_color(s_pill, C_COPPER, 0);
    lv_obj_set_style_border_width(s_pill, 1, 0);
    lv_obj_t *pl = text(s_pill, "", 0, 0, 0, MM40T_F10, C_COPPER_HI, LV_TEXT_ALIGN_CENTER);
    lv_obj_center(pl);
    s_lbl[E_P_PROFILE] = pl;
    box(p, 8, 76, 304, 1, C_LINE, 0);
    static const char *keys[4] = {"Efficiency", "PSU output", "PSU current", "AC input"};
    static const char *units[4] = {"J/TH", "V", "A", "V"};
    static const mm40t_lcd_line_t ids[4] = {E_P_EFF, E_P_VOUT, E_P_IOUT, E_P_VIN};
    for (int i = 0; i < 4; i++) {
        int x = 10 + i * 77;
        text(p, keys[i], x, 84, 0, MM40T_F10, C_MUTE, LV_TEXT_ALIGN_LEFT);
        elem(p, ids[i], x, 96, C_TEXT, LV_TEXT_ALIGN_LEFT);
        s_unit[i] = text(p, units[i], x + 40, 104, 0, MM40T_F10, C_COPPER, LV_TEXT_ALIGN_LEFT);
    }
    elem(p, E_P_FOOT, 10, 140, C_MUTE, LV_TEXT_ALIGN_LEFT);
}

static void build_pools(lv_obj_t *p)
{
    s_seg_track = box(p, 8, 30, 304, 16, C_TRACK, 0);
    for (int i = 0; i < MM40T_LCD_POOLS; i++) {
        s_seg[i] = box(p, 8, 30, 0, 16, pool_color(i), 0);
        lv_obj_add_flag(s_seg[i], LV_OBJ_FLAG_HIDDEN);
        s_pool_dot[i] = box(p, 10, 0, 9, 9, pool_color(i), LV_RADIUS_CIRCLE);
        elem(p, E_PL_NAME0 + i, 26, 0, C_TEXT, LV_TEXT_ALIGN_LEFT);
        elem(p, E_PL_PCT0 + i, 136, 0, C_TEXT, LV_TEXT_ALIGN_RIGHT);
        s_health_dot[i] = box(p, 180, 0, 8, 8, C_GREEN, LV_RADIUS_CIRCLE);
        elem(p, E_PL_HEALTH0 + i, 192, 0, C_GREEN, LV_TEXT_ALIGN_LEFT);
        elem(p, E_PL_OK0 + i, 238, 0, C_TEXT, LV_TEXT_ALIGN_LEFT);
        elem(p, E_PL_REJ0 + i, 280, 0, C_MUTE, LV_TEXT_ALIGN_RIGHT);
    }
    box(p, 8, 116, 304, 1, C_LINE, 0);
    elem(p, E_PL_SPLIT, 8, 122, C_COPPER_HI, LV_TEXT_ALIGN_LEFT);
    elem(p, E_PL_FAILOVER, 200, 122, C_MUTE, LV_TEXT_ALIGN_RIGHT);
    elem(p, E_PL_TOTAL, 8, 142, C_TEXT, LV_TEXT_ALIGN_LEFT);
}

static void pools_layout(int np)
{
    int layout = np > 2;
    if (layout == s_rows_layout) return;
    s_rows_layout = layout;
    for (int i = 0; i < MM40T_LCD_POOLS; i++) {
        int y = layout ? 50 + i * 15 : 60 + i * 26;
        lv_obj_set_y(s_pool_dot[i], y + 4);
        lv_obj_set_y(s_lbl[E_PL_NAME0 + i], y);
        lv_obj_set_y(s_lbl[E_PL_PCT0 + i], y);
        lv_obj_set_y(s_health_dot[i], y + 4);
        lv_obj_set_y(s_lbl[E_PL_HEALTH0 + i], y + 1);
        lv_obj_set_y(s_lbl[E_PL_OK0 + i], y + 1);
        lv_obj_set_y(s_lbl[E_PL_REJ0 + i], y + 1);
    }
}

static void build_network(lv_obj_t *p)
{
    s_icon_eth = icon_eth(p, 10, 33);
    s_icon_wifi = text(p, LV_SYMBOL_WIFI, 8, 31, 0, MM40T_F16, C_COPPER, LV_TEXT_ALIGN_LEFT);
    lv_obj_add_flag(s_icon_wifi, LV_OBJ_FLAG_HIDDEN);
    elem(p, E_N_IF, 30, 27, C_TEXT, LV_TEXT_ALIGN_LEFT);
    elem(p, E_N_STATE, 10, 56, C_GREEN, LV_TEXT_ALIGN_LEFT);
    text(p, "IP ADDRESS", 10, 74, 0, MM40T_F10, C_MUTE, LV_TEXT_ALIGN_LEFT);
    elem(p, E_N_IP, 10, 85, C_COPPER_HI, LV_TEXT_ALIGN_LEFT);
    elem(p, E_N_HOST, 10, 114, C_TEXT, LV_TEXT_ALIGN_LEFT);
    elem(p, E_N_WIFI, 10, 136, C_MUTE, LV_TEXT_ALIGN_LEFT);
    s_qr = lv_qrcode_create(p);
    lv_qrcode_set_size(s_qr, 120);
    lv_qrcode_set_dark_color(s_qr, lv_color_black());
    lv_qrcode_set_light_color(s_qr, lv_color_white());
    lv_obj_set_pos(s_qr, 190, 32);
    lv_obj_set_style_border_color(s_qr, lv_color_white(), 0);
    lv_obj_set_style_border_width(s_qr, 4, 0);
    lv_obj_add_flag(s_qr, LV_OBJ_FLAG_HIDDEN);
    s_qr_none = text(p, "QR code appears\nonce there is an\nIP address", 190, 70, 128, MM40T_F10, C_MUTE, LV_TEXT_ALIGN_CENTER);
}

static void build_fault(lv_obj_t *p)
{
    lv_obj_set_style_bg_color(p, C_FAULT_BG, 0);
    lv_obj_t *o = box(p, 6, 6, LCD_HRES - 12, LCD_VRES - 12, C_FAULT_BG, 8);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(o, lv_color_make(255, 120, 110), 0);
    lv_obj_set_style_border_width(o, 2, 0);
    text(p, LV_SYMBOL_WARNING, 12, 12, 296, MM40T_F20, lv_color_white(), LV_TEXT_ALIGN_CENTER);
    elem(p, E_F_TITLE, 10, 34, lv_color_white(), LV_TEXT_ALIGN_CENTER);
    elem(p, E_F_REASON, 12, 80, lv_color_make(255, 230, 226), LV_TEXT_ALIGN_CENTER);
    elem(p, E_F_SUB, 12, 104, lv_color_make(255, 214, 208), LV_TEXT_ALIGN_CENTER);
    elem(p, E_F_FOOT, 12, 134, lv_color_make(255, 200, 194), LV_TEXT_ALIGN_CENTER);
}

/* 40t.17: SHUTTING DOWN (amber) / SAFE TO UNPLUG (green). Same frame as FAULT so it reads as a status screen. */
static void build_shutdown(lv_obj_t *p)
{
    lv_obj_set_style_bg_color(p, C_SD_BG, 0);
    s_sd_frame = box(p, 6, 6, LCD_HRES - 12, LCD_VRES - 12, C_SD_BG, 8);
    lv_obj_set_style_bg_opa(s_sd_frame, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(s_sd_frame, C_YELLOW, 0);
    lv_obj_set_style_border_width(s_sd_frame, 2, 0);
    s_sd_icon = text(p, LV_SYMBOL_POWER, 12, 14, 296, MM40T_F20, lv_color_white(), LV_TEXT_ALIGN_CENTER);
    elem(p, E_S_TITLE, 12, 40, lv_color_white(), LV_TEXT_ALIGN_CENTER);
    elem(p, E_S_SUB, 12, 80, lv_color_make(255, 240, 220), LV_TEXT_ALIGN_CENTER);
    elem(p, E_S_DETAIL, 12, 106, lv_color_make(250, 232, 210), LV_TEXT_ALIGN_CENTER);
    elem(p, E_S_FOOT, 12, 136, lv_color_make(240, 226, 210), LV_TEXT_ALIGN_CENTER);
    s_sd_style_drawn = 0;
}

static void shutdown_colors(int style)
{
    if (style == s_sd_style_drawn) return;
    s_sd_style_drawn = style;
    lv_obj_set_style_bg_color(s_page[MM40T_PAGE_SHUTDOWN], style == 2 ? C_STBY_BG : style == 1 ? C_SAFE_BG : C_SD_BG, 0);
    lv_obj_set_style_border_color(s_sd_frame, style == 2 ? C_BLUE : style == 1 ? C_GREEN : C_YELLOW, 0);
    lv_label_set_text(s_sd_icon, style == 1 ? LV_SYMBOL_OK : LV_SYMBOL_POWER);
}

/* ---------- BLOCK FOUND takeover: confetti + firework bursts, colour-cycling headline ----------
 * Cost control: 54 small pooled objects (24 confetti + 3 bursts x 10 sparks), one lv_timer at 10 fps (100 ms) that
 * exists paused and runs ONLY while this page is on screen (block_anim_run), no canvas, no images, no per-frame allocation.
 * Particle motion is integer maths with a fixed-seed generator, so the page is deterministic and host-testable. */
#define BLK_CONF      24
#define BLK_BURSTS    3
#define BLK_SPARKS    10
#define BLK_TICK_MS   100
#define BLK_BURST_LEN 22            /* ticks a burst lives (about 2.2 s) */
static lv_obj_t *s_blk_conf[BLK_CONF], *s_blk_spark[BLK_BURSTS][BLK_SPARKS], *s_blk_frame;
static lv_timer_t *s_blk_timer;
static struct { int x, y, vx, vy, col, w; } s_cf[BLK_CONF];                      /* x,y in 1/16 px */
static struct { int cx, cy, age, col; } s_bu[BLK_BURSTS];
static uint32_t s_blk_rng = 0x2545F491u, s_blk_tick;

static uint32_t blk_rand(void) { s_blk_rng = s_blk_rng * 1664525u + 1013904223u; return s_blk_rng >> 8; }

static lv_color_t blk_hue_s(int h, int sat) { return lv_color_hsv_to_rgb((uint16_t) (((h % 360) + 360) % 360), (uint8_t) sat, 100); }
static lv_color_t blk_hue(int h) { return blk_hue_s(h, 100); }

static void blk_confetti_reset(int i, bool first)
{
    s_cf[i].x = (int) (blk_rand() % 316) * 16;
    s_cf[i].y = first ? ((int) (blk_rand() % 190) - 20) * 16 : -8 * 16;     /* staggered start above the glass */
    s_cf[i].vx = (int) (blk_rand() % 21) - 10;                          /* 1/16 px per tick */
    s_cf[i].vy = 26 + (int) (blk_rand() % 22);                          /* ~1.3-2.5 px per 80 ms */
    s_cf[i].col = (int) (blk_rand() % 360);
    s_cf[i].w = 3 + (int) (blk_rand() % 3);
    lv_obj_set_style_bg_color(s_blk_conf[i], blk_hue(s_cf[i].col), 0);
}

static void blk_burst_restart(int b)
{
    s_bu[b].cx = 40 + (int) (blk_rand() % 240);
    s_bu[b].cy = 30 + (int) (blk_rand() % 80);
    s_bu[b].age = -(int) (blk_rand() % 6);                             /* short random pause before it fires */
    s_bu[b].col = (int) (blk_rand() % 360);
    for (int k = 0; k < BLK_SPARKS; k++) lv_obj_set_style_bg_color(s_blk_spark[b][k], blk_hue(s_bu[b].col + k * 6), 0);
}

static void blk_tick_cb(lv_timer_t *t)
{
    (void) t;
    s_blk_tick++;
    for (int i = 0; i < BLK_CONF; i++) {
        s_cf[i].x += s_cf[i].vx; s_cf[i].y += s_cf[i].vy;
        int px = s_cf[i].x / 16, py = s_cf[i].y / 16;
        if (py > 170 || px < -6 || px > 322) { blk_confetti_reset(i, false); continue; }
        if (py < -6) continue;                                          /* still above the glass */
        lv_obj_set_pos(s_blk_conf[i], px, py);
        int w = (s_blk_tick + i) & 2 ? s_cf[i].w : 2;                    /* flip width: looks like tumbling */
        lv_obj_set_size(s_blk_conf[i], w + 1, w > 2 ? 8 : 5);
    }
    for (int b = 0; b < BLK_BURSTS; b++) {
        if (++s_bu[b].age > BLK_BURST_LEN) blk_burst_restart(b);
        int age = s_bu[b].age;
        for (int k = 0; k < BLK_SPARKS; k++) {
            lv_obj_t *o = s_blk_spark[b][k];
            if (age <= 0 || age > BLK_BURST_LEN - 2) { lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN); continue; }
            int dx, dy;
            mm40t_lcd_spark_pos(k, BLK_SPARKS, age, 130, &dx, &dy);
            int sz = age < 6 ? 6 : age < 14 ? 4 : 3;                     /* shrinks as it burns out */
            lv_obj_set_size(o, sz, sz);
            lv_obj_set_pos(o, s_bu[b].cx + dx, s_bu[b].cy + dy);
            lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
        }
    }
    /* headline + frame colour cycle: smooth hue sweep, one full turn in 2.4 s; headline repaints every other tick */
    int h = (int) (s_blk_tick * 15);
    lv_obj_set_style_border_color(s_blk_frame, blk_hue(h + 180), 0);
    if ((s_blk_tick & 1) == 0 && s_lbl[E_B_TITLE]) lv_obj_set_style_text_color(s_lbl[E_B_TITLE], blk_hue_s(h, 55), 0);
}

/* Starts/stops the animation: on = timer running and particles reset; off = timer paused, particles hidden. */
static void block_anim_run(bool on)
{
    if (!s_blk_timer) return;
    if (on) {
        for (int i = 0; i < BLK_CONF; i++) { blk_confetti_reset(i, true); lv_obj_set_pos(s_blk_conf[i], 0, -20); }
        for (int b = 0; b < BLK_BURSTS; b++) { blk_burst_restart(b); s_bu[b].age -= b * 7; }
        s_blk_tick = 0;
        lv_timer_resume(s_blk_timer);
    } else {
        lv_timer_pause(s_blk_timer);
        for (int b = 0; b < BLK_BURSTS; b++) for (int k = 0; k < BLK_SPARKS; k++) lv_obj_add_flag(s_blk_spark[b][k], LV_OBJ_FLAG_HIDDEN);
    }
}

static void build_block(lv_obj_t *p)
{
    lv_obj_set_style_bg_color(p, lv_color_make(10, 6, 30), 0);
    /* particles first so the text sits on top of them */
    for (int i = 0; i < BLK_CONF; i++) {
        s_blk_conf[i] = box(p, 0, -20, 4, 8, C_YELLOW, 1);
        s_cf[i].w = 3;
    }
    for (int b = 0; b < BLK_BURSTS; b++)
        for (int k = 0; k < BLK_SPARKS; k++) {
            s_blk_spark[b][k] = box(p, 0, 0, 6, 6, C_YELLOW, LV_RADIUS_CIRCLE);
            lv_obj_add_flag(s_blk_spark[b][k], LV_OBJ_FLAG_HIDDEN);
        }
    s_blk_frame = box(p, 4, 4, LCD_HRES - 8, LCD_VRES - 8, C_BG, 10);
    lv_obj_set_style_bg_opa(s_blk_frame, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(s_blk_frame, C_YELLOW, 0);
    lv_obj_set_style_border_width(s_blk_frame, 3, 0);
    elem(p, E_B_TITLE, 12, 14, C_YELLOW, LV_TEXT_ALIGN_CENTER);
    elem(p, E_B_HEIGHT, 12, 56, lv_color_white(), LV_TEXT_ALIGN_CENTER);
    elem(p, E_B_POOL, 12, 88, C_COPPER_HI, LV_TEXT_ALIGN_CENTER);
    elem(p, E_B_DIFF, 12, 114, lv_color_make(210, 214, 255), LV_TEXT_ALIGN_CENTER);
    elem(p, E_B_FOOT, 12, 142, lv_color_make(176, 182, 230), LV_TEXT_ALIGN_CENTER);
    s_blk_timer = lv_timer_create(blk_tick_cb, BLK_TICK_MS, NULL);
    lv_timer_pause(s_blk_timer);
}

static void show_page(int page)
{
    block_anim_run(page == MM40T_PAGE_BLOCK);
    for (int i = 0; i < MM40T_PAGES; i++) {
        if (i == page) lv_obj_clear_flag(s_page[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_page[i], LV_OBJ_FLAG_HIDDEN);
    }
}

static void set_text(mm40t_lcd_line_t id, const char *s)
{
    if (s_lbl[id] && strcmp(lv_label_get_text(s_lbl[id]), s) != 0) lv_label_set_text(s_lbl[id], s);
}

bool mm40t_lcd_pages_update(const mm40t_lcd_view_t *v, int64_t now_us)
{
    /* 1 h sparkline: a point a minute, only while hashing */
    if (now_us >= s_spark_next_us) {
        if (v->hashrate_ghs > 0) { mm40t_spark_push(&s_spark, v->hashrate_ghs); spark_draw(); }
        s_spark_next_us = now_us + LCD_SPARK_US;
    }

    char (*L)[MM40T_LCD_LINE_LEN] = s_text;
    mm40t_lcd_gauges_t g;
    mm40t_lcd_format(v, L, &g);
    for (int i = 0; i < MM40T_LCD_LINES; i++) set_text(i, L[i]);

    /* gauges */
    if (lv_arc_get_value(s_arc) != g.gauge) lv_arc_set_value(s_arc, g.gauge);
    gbar_set(&s_bar_chip, g.chip_bar);
    gbar_set(&s_bar_board, g.board_bar);
    gbar_set(&s_bar_fan[0], g.fan_bar);
    gbar_set(&s_bar_fan[1], g.fan_bar);
    {   /* "target 65 °C" centred under the marker, kept inside the bar span */
        int mx = 176 + 136 * g.target_mark / 1000, lw = mm40t_lcd_line_budget(E_T_TARGET) + 2, lx = mx - lw / 2;
        if (lx < 176) lx = 176;
        if (lx > 312 - lw) lx = 312 - lw;
        lv_obj_set_x(s_target_mark, mx - 1);
        lv_obj_set_x(s_lbl[E_T_TARGET], lx);
    }
    /* power: unit after the big number, units after values, pill fits its text */
    lv_obj_set_x(s_lbl[E_P_UNIT], 28 + mm40t_lcd_text_px(L[E_P_W], MM40T_F40) + 5);
    static const mm40t_lcd_line_t ids[4] = {E_P_EFF, E_P_VOUT, E_P_IOUT, E_P_VIN};
    for (int i = 0; i < 4; i++) lv_obj_set_x(s_unit[i], 10 + i * 77 + mm40t_lcd_text_px(L[ids[i]], MM40T_F20) + 3);
    int pw = mm40t_lcd_text_px(L[E_P_PROFILE], MM40T_F10) + 18;
    if (lv_obj_get_width(s_pill) != pw) { lv_obj_set_width(s_pill, pw); lv_obj_set_x(s_pill, 312 - pw); }
    /* pools */
    pools_layout(g.npools);
    int x = 8;
    for (int i = 0; i < MM40T_LCD_POOLS; i++) {
        bool on = i < g.npools;
        int w = 304 * g.pool_w[i] / 1000;
        if (on && w > 2) { lv_obj_set_pos(s_seg[i], x, 30); lv_obj_set_width(s_seg[i], w - 2); lv_obj_clear_flag(s_seg[i], LV_OBJ_FLAG_HIDDEN); }
        else lv_obj_add_flag(s_seg[i], LV_OBJ_FLAG_HIDDEN);
        x += w;
        lv_obj_t *row[] = {s_pool_dot[i], s_health_dot[i], s_lbl[E_PL_NAME0 + i], s_lbl[E_PL_PCT0 + i], s_lbl[E_PL_HEALTH0 + i],
                           s_lbl[E_PL_OK0 + i], s_lbl[E_PL_REJ0 + i]};
        for (size_t k = 0; k < sizeof row / sizeof row[0]; k++) {
            if (on) lv_obj_clear_flag(row[k], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(row[k], LV_OBJ_FLAG_HIDDEN);
        }
        if (on) {
            lv_color_t hc = v->pools[i].backup ? C_MUTE : v->pools[i].healthy ? C_GREEN : C_RED;
            lv_obj_set_style_bg_color(s_health_dot[i], hc, 0);
            lv_obj_set_style_text_color(s_lbl[E_PL_HEALTH0 + i], hc, 0);
        }
    }
    lv_obj_set_style_text_color(s_lbl[E_PL_FAILOVER], v->failover ? C_YELLOW : C_MUTE, 0);
    /* network */
    bool wifi = strcmp(v->iface ? v->iface : "", "ethernet") != 0;
    if (wifi) { lv_obj_add_flag(s_icon_eth, LV_OBJ_FLAG_HIDDEN); lv_obj_clear_flag(s_icon_wifi, LV_OBJ_FLAG_HIDDEN); }
    else { lv_obj_clear_flag(s_icon_eth, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(s_icon_wifi, LV_OBJ_FLAG_HIDDEN); }
    lv_obj_set_style_text_color(s_lbl[E_N_STATE], v->net_up ? C_GREEN : C_YELLOW, 0);
    if (L[E_N_URL][0]) {
        if (strcmp(s_qr_url, L[E_N_URL]) != 0) {
            snprintf(s_qr_url, sizeof s_qr_url, "%s", L[E_N_URL]);
            lv_qrcode_update(s_qr, s_qr_url, strlen(s_qr_url));
        }
        lv_obj_clear_flag(s_qr, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(s_qr_none, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_qr, LV_OBJ_FLAG_HIDDEN); lv_obj_clear_flag(s_qr_none, LV_OBJ_FLAG_HIDDEN);
    }

    /* FAULT takes the whole screen at once and gives it back when cleared; BLOCK FOUND is the next most urgent and
     * is covered by FAULT (a block celebration never hides a safety trip). When FAULT clears while the block screen
     * is still due, the block screen comes back. */
    if (g.shutdown) shutdown_colors(g.sd_standby ? 2 : g.sd_safe ? 1 : 0);
    s_sd_standby_shown = g.shutdown && g.sd_standby && !g.fault;
    /* 40t.17: priority FAULT > SHUTTING DOWN / SAFE TO UNPLUG > BLOCK FOUND > rotation */
    if (g.fault != s_fault_shown || g.block != s_block_shown || g.shutdown != s_sd_shown) {
        s_fault_shown = g.fault;
        s_block_shown = g.block;
        s_sd_shown = g.shutdown;
        if (g.fault) show_page(MM40T_PAGE_FAULT);
        else if (g.shutdown) show_page(MM40T_PAGE_SHUTDOWN);
        else if (g.block) show_page(MM40T_PAGE_BLOCK);
        else { s_cur_page = MM40T_PAGE_MAIN; show_page(s_cur_page); }
    }
    return g.fault;
}


void mm40t_lcd_pages_next(void)
{
    if (s_fault_shown || s_block_shown || s_sd_shown) return;
    s_cur_page = (s_cur_page + 1) % MM40T_PAGE_ROTATION;
    show_page(s_cur_page);
}

void mm40t_lcd_pages_show(int page) { if (page >= 0 && page < MM40T_PAGES) show_page(page); }
bool mm40t_lcd_pages_block_shown(void) { return s_block_shown; }
bool mm40t_lcd_pages_shutdown_shown(void) { return s_sd_shown; }
bool mm40t_lcd_pages_standby_shown(void) { return s_sd_shown && s_sd_standby_shown; }

void mm40t_lcd_pages_dim(bool on)
{
    if (on) lv_obj_clear_flag(s_dim, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_dim, LV_OBJ_FLAG_HIDDEN);
}

bool mm40t_lcd_pages_build(lv_obj_t *scr, char (*text_buf)[MM40T_LCD_LINE_LEN])
{
    s_text = text_buf;
    if (!s_text) return false;
    lv_obj_set_style_bg_color(scr, C_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollbar_mode(scr, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    static const char *titles[MM40T_PAGE_ROTATION] = {"MAIN", "THERMALS", "POWER", "POOLS", "NETWORK"};
    for (int i = 0; i < MM40T_PAGE_ROTATION; i++) s_page[i] = new_page(scr, titles[i]);
    s_page[MM40T_PAGE_FAULT] = new_page(scr, NULL);
    s_page[MM40T_PAGE_BLOCK] = new_page(scr, NULL);
    s_page[MM40T_PAGE_SHUTDOWN] = new_page(scr, NULL);
    build_main(s_page[MM40T_PAGE_MAIN]);
    build_thermals(s_page[MM40T_PAGE_THERMALS]);
    build_power(s_page[MM40T_PAGE_POWER]);
    build_pools(s_page[MM40T_PAGE_POOLS]);
    build_network(s_page[MM40T_PAGE_NETWORK]);
    build_fault(s_page[MM40T_PAGE_FAULT]);
    build_block(s_page[MM40T_PAGE_BLOCK]);
    build_shutdown(s_page[MM40T_PAGE_SHUTDOWN]);
    s_dim = box(scr, 0, 0, LCD_HRES, LCD_VRES, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_dim, LV_OPA_70, 0);
    lv_obj_add_flag(s_dim, LV_OBJ_FLAG_HIDDEN);
    s_cur_page = MM40T_PAGE_MAIN;
    show_page(s_cur_page);
    return true;
}

