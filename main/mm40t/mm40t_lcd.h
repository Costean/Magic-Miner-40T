// Costean OS - Magic Miner 40T front LCD (ST7789, 170x320 glass, SPI2). Failure is never fatal.
#pragma once
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>
#include "mm40t_lcd_blockstate.h"
#include "mm40t_lcd_screen.h"

typedef struct GlobalState GlobalState;

/* Pins taken from the stock firmware's display_lcd init (call arguments in the decompile):
 *   MOSI 29, SCLK 30, CS 28, DC 27, RST 26, backlight 32 (active LOW), SPI2, 40 MHz, mode 0.
 * None overlaps fan GPIO12, tachs 2/3, I2C 20/21 or Ethernet 40-50. */
#define MM40T_LCD_PIN_MOSI 29
#define MM40T_LCD_PIN_SCLK 30
#define MM40T_LCD_PIN_CS   28
#define MM40T_LCD_PIN_DC   27
#define MM40T_LCD_PIN_RST  26
#define MM40T_LCD_PIN_BL   32

/* Brings up LVGL and the panel, starts the 1 s refresh. Returns an error when the panel could not be set up
 * (the caller logs it once and carries on mining). Safe to call once at boot. */
esp_err_t mm40t_lcd_init(GlobalState *gs);

/* Image orientation preset 0..3 (bit0 = mirror X, bit1 = mirror Y; 3 is the stock firmware's 180 deg setting).
 * Saved in NVS and applied at once. Returns false when the LCD is not running or the value is out of range. */
bool mm40t_lcd_set_orientation(uint8_t preset);
uint8_t mm40t_lcd_get_orientation(void);
bool mm40t_lcd_running(void);

/* BLOCK FOUND takeover. mm40t_lcd_block_found() is called from the mining path at the same spot that raises the Discord
 * "block found" alert (SYSTEM_notify_found_nonce, diff >= network difficulty). It only copies a few numbers into a
 * static record (never takes the LVGL lock, never blocks, safe with the LCD off); the LCD task shows the screen
 * (40t.14: pinned until the web UI "block found" banner is dismissed, or until a reboot). FAULT outranks it. */
void mm40t_lcd_block_found(double diff, double network_diff);
/* Test trigger (PATCH /api/costean {"mm40t":{"lcdTestBlock":<seconds>}}; PATCH /api/system accepts it too since 40t.9): shows the screen for 5..120 s with a "TEST
 * SCREEN" footer. Does not change the block counter, send Discord alerts or touch any setting. false = LCD not running. */
bool mm40t_lcd_test_block(int seconds);

/* 40t.2 screen timeout / schedule state. mm40t_lcd_wake(): light the screen and restart the timeout (web UI "Wake screen
 * now" or a saved screen setting). Safe from the HTTP task. */
void mm40t_lcd_wake(void);
typedef struct {
    uint8_t mode;                 /* what is on the glass: 0 normal, 1 dim, 2 backlight off */
    mm40t_scr_reason_t reason;    /* why */
    int32_t timeout_min;          /* screen timeout in minutes, -1 = never */
    int32_t timeout_left_s;       /* seconds until the timeout turns the screen off, -1 = never */
    uint8_t sched_mode;           /* schedule screen mode alone: 0 normal, 1 dim, 2 off */
} mm40t_lcd_screen_status_t;
void mm40t_lcd_screen_status(mm40t_lcd_screen_status_t *out);
