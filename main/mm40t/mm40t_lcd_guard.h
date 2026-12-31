// Costean OS - Magic Miner 40T front LCD: fail-soft helpers (pure, host-testable). The LCD must never be able to hold
// up mining or the web server: every LVGL lock is taken with a timeout, and a timeout just means "skip the LCD".
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define MM40T_LCD_LOCK_MS 2000          /* LCD init steps */
#define MM40T_LCD_LOCK_SHORT_MS 500     /* API calls (orientation) */

typedef bool (*mm40t_lcd_lock_fn)(uint32_t timeout_ms);
typedef void (*mm40t_lcd_unlock_fn)(void);
typedef bool (*mm40t_lcd_work_fn)(void *arg);

typedef struct { uint32_t timeouts, runs; } mm40t_lcd_guard_t;

/* Runs work(arg) with the LVGL lock held. Returns false (work NOT run) when the lock is not obtained within
 * timeout_ms; otherwise unlocks and returns work's result. */
static inline bool mm40t_lcd_with_lock(mm40t_lcd_guard_t *g, mm40t_lcd_lock_fn lock, mm40t_lcd_unlock_fn unlock,
                                       uint32_t timeout_ms, mm40t_lcd_work_fn work, void *arg)
{
    if (!lock(timeout_ms)) { if (g) g->timeouts++; return false; }
    bool ok = work(arg);
    unlock();
    if (g) g->runs++;
    return ok;
}

/* Breadcrumbs: one log line per init step so a stall shows exactly where it stopped (GET /api/system/logs). */
typedef enum {
    MM40T_LCD_STEP_START, MM40T_LCD_STEP_LVGL, MM40T_LCD_STEP_BACKLIGHT, MM40T_LCD_STEP_SPI_BUS, MM40T_LCD_STEP_PANEL_IO,
    MM40T_LCD_STEP_PANEL, MM40T_LCD_STEP_ADD_DISP, MM40T_LCD_STEP_PAGES, MM40T_LCD_STEP_LIGHT, MM40T_LCD_STEPS
} mm40t_lcd_step_t;

static inline const char *mm40t_lcd_step_name(int s)
{
    static const char *const n[MM40T_LCD_STEPS] = {"start", "LVGL port", "backlight pin", "SPI bus", "panel IO", "panel reset/init",
                                                   "add display", "build pages", "backlight on"};
    return (s >= 0 && s < MM40T_LCD_STEPS) ? n[s] : "?";
}
