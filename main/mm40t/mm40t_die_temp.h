// Costean OS - Magic Miner 40T BM1370 per-chip die temperature runtime poller & diagnostic capture.
// DISPLAY-ONLY & EXPERIMENTAL in 40t.7: never drives thermal shutdown, fan control, or throttling.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct GlobalState GlobalState;

/* Start the low-priority background die-temp polling task (internal RAM stack). */
void mm40t_die_temp_start(GlobalState *gs);

/* Called from asic_result_task when a 0xBD register reply arrives. */
/* 40t.8: reg_addr tells 0xBD data apart from 0xB8..0xBC control readbacks. */
void mm40t_die_temp_on_rx(uint8_t asic_nr, uint8_t reg_addr, uint32_t value, uint64_t timestamp_us);

/* Display-only polling toggle (default true, persisted in NVS). Safety use is hard-disabled. */
bool mm40t_die_temp_is_enabled(void);
void mm40t_die_temp_set_enabled(bool enabled);

/* Full JSON for GET /api/costean/mm40t/die-temp (and embedded in GET /api/costean/mm40t). */
cJSON *mm40t_die_temp_status_json(GlobalState *gs);

/* Start a multi-sample diagnostic validation capture across all chips (non-blocking).
 * Returns NULL on success or an error string if already running / disabled / invalid. */
/* 40t.8: variant is NULL/"" (legacy), "legacy", "broadcast", "long_settle", "rearm" or "all".
 * readback enables 0xB8..0xBC readback at each phase checkpoint (diagnostic capture only).
 * Returns NULL on success or an error string. */
const char *mm40t_die_temp_start_capture_ex(GlobalState *gs, const char *label, uint8_t samples_per_chip,
                                           const char *variant, bool readback);
const char *mm40t_die_temp_start_capture(GlobalState *gs, const char *label, uint8_t samples_per_chip);

/* Capture result as JSON (caller deletes) or heap-allocated plain text (caller frees). */
cJSON *mm40t_die_temp_capture_json(void);
char  *mm40t_die_temp_capture_text(void);

/* Hottest valid chip for the LCD Thermals page (returns false if disabled or no valid chip yet). */
bool mm40t_die_temp_lcd_max(float *out_max_c, int *out_chip_num_1based);

#ifdef __cplusplus
}
#endif
