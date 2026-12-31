/* Costean OS - Persistent operational event timeline (1.0.0-40t.6). */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"
#include "event_log_core.h"

#ifdef __cplusplus
extern "C" {
#endif

void costean_event_log_init(void);
void costean_event_log_sync_clock(void);
void costean_event_record(costean_ev_sev_t sev, costean_ev_cat_t cat, const char *code, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));
uint32_t costean_event_boot_id(void);
cJSON *costean_events_json(void);

#ifdef __cplusplus
}
#endif
