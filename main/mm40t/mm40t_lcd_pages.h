// Costean OS - Magic Miner 40T front LCD pages (LVGL objects only; the driver in mm40t_lcd.c owns the panel).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"
#include "mm40t_lcd_text.h"

/* Builds the 5 rotation pages + the FAULT and BLOCK FOUND pages on scr. text_buf holds MM40T_LCD_LINES lines (kept). */
bool mm40t_lcd_pages_build(lv_obj_t *scr, char (*text_buf)[MM40T_LCD_LINE_LEN]);
/* Updates every page from v (call about once a second); returns true while the FAULT override is up.
 * Priority: FAULT > BLOCK FOUND > rotation. The BLOCK page animation runs only while that page is on screen. */
bool mm40t_lcd_pages_update(const mm40t_lcd_view_t *v, int64_t now_us);
bool mm40t_lcd_pages_block_shown(void);    /* true while the BLOCK FOUND takeover is on screen */
bool mm40t_lcd_pages_shutdown_shown(void);
bool mm40t_lcd_pages_standby_shown(void);    /* 40t.3: that screen is SCHEDULED STANDBY (not forced lit) */   /* 40t.17: SHUTTING DOWN / SAFE TO UNPLUG is on the glass */
void mm40t_lcd_pages_next(void);           /* rotation step (ignored while FAULT or BLOCK FOUND is shown) */
void mm40t_lcd_pages_show(int page);       /* preview / tests */
void mm40t_lcd_pages_dim(bool on);         /* night-schedule dim overlay */
