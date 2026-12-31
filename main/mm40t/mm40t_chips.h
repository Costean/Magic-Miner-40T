// Costean OS - Magic Miner 40T per-chip BM1370 frequency tuning runtime manager.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct GlobalState GlobalState;

/* Start the per-chip stats & frequency tuning manager task. */
void mm40t_chips_start(GlobalState *gs);

/* Increment per-chip valid nonce counter (called from asic_result_task). */
void mm40t_chips_on_nonce(uint8_t asic_nr);

/* Notify that global ASIC_set_frequency ran (all chips are now at global_mhz).
 * Reapplies saved non-zero per-chip offsets once hashing is stable again. */
void mm40t_chips_on_global_freq_changed(float global_mhz);

/* Notify that the hashboard stopped (off / standby / fault). */
void mm40t_chips_on_hashboard_off(void);

/* GET /api/costean/mm40t/chips JSON response (caller deletes). */
cJSON *mm40t_chips_status_json(GlobalState *gs);

/* POST /api/costean/mm40t/chips handler.
 * Actions: set {chip, mhz}, step {chip, dir:-1|+1}, reset {chip}, reset_all, suggest_run, suggest_stop.
 * Returns NULL on success or an error string on bad request. */
const char *mm40t_chips_handle_post(GlobalState *gs, const cJSON *body);

#ifdef __cplusplus
}
#endif
