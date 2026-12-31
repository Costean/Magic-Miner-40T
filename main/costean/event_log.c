/* Costean OS - Persistent operational event timeline (PSRAM NOINIT, zero flash wear, survives soft reboots). */
#include "event_log.h"
#include "costean_core.h"
#include "log_buffer.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "event_log";

static EXT_RAM_NOINIT_ATTR costean_event_store_t s_store;
static SemaphoreHandle_t s_ev_mutex = NULL;

static void sync_store_cache(void)
{
    esp_cache_msync(&s_store, sizeof(s_store), ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
}

static int64_t current_utc_s(void)
{
    time_t t = time(NULL);
    return (t >= COSTEAN_EVENT_MIN_EPOCH) ? (int64_t)t : 0;
}

void costean_event_log_init(void)
{
    if (!s_ev_mutex) {
        s_ev_mutex = xSemaphoreCreateMutex();
    }
    if (!s_ev_mutex) return;
    if (xSemaphoreTake(s_ev_mutex, portMAX_DELAY) == pdTRUE) {
        bool warm = costean_event_store_init(&s_store);
        sync_store_cache();
        uint32_t bid = s_store.boot_id;
        uint32_t cnt = s_store.count;
        xSemaphoreGive(s_ev_mutex);
        ESP_LOGI(TAG, "%s (boot #%lu, %lu events retained)",
                 warm ? "Soft reboot: event timeline preserved" : "Cold boot: event timeline initialized",
                 (unsigned long)bid, (unsigned long)cnt);
    }
}

void costean_event_log_sync_clock(void)
{
    int64_t utc = current_utc_s();
    if (utc < COSTEAN_EVENT_MIN_EPOCH) return;
    int64_t up_ms = esp_timer_get_time() / 1000LL;

    log_buffer_update_clock(utc, up_ms);

    if (!s_ev_mutex) return;
    if (xSemaphoreTake(s_ev_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        costean_event_store_sync_clock(&s_store, utc, up_ms);
        sync_store_cache();
        xSemaphoreGive(s_ev_mutex);
    }
}

void costean_event_record(costean_ev_sev_t sev, costean_ev_cat_t cat, const char *code, const char *fmt, ...)
{
    if (!s_ev_mutex) return;
    char msg[COSTEAN_EVENT_MSG_LEN];
    msg[0] = '\0';
    if (fmt) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(msg, sizeof(msg), fmt, ap);
        va_end(ap);
    }
    int64_t up_ms = esp_timer_get_time() / 1000LL;
    int64_t utc = current_utc_s();
    if (utc >= COSTEAN_EVENT_MIN_EPOCH) {
        log_buffer_update_clock(utc, up_ms);
    }
    if (xSemaphoreTake(s_ev_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        costean_event_store_push(&s_store, sev, cat, code, msg, up_ms, utc);
        sync_store_cache();
        xSemaphoreGive(s_ev_mutex);
    }
}

uint32_t costean_event_boot_id(void)
{
    if (!s_ev_mutex) return 0;
    uint32_t bid = 0;
    if (xSemaphoreTake(s_ev_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        bid = s_store.boot_id;
        xSemaphoreGive(s_ev_mutex);
    }
    return bid;
}

cJSON *costean_events_json(void)
{
    costean_event_log_sync_clock();

    int64_t up_ms = esp_timer_get_time() / 1000LL;
    int64_t utc = current_utc_s();
    bool clock_valid = (utc >= COSTEAN_EVENT_MIN_EPOCH);

    char tz[48] = "UTC";
    costean_timezone(tz, sizeof(tz));
    int tz_off_min = clock_valid ? costean_tz_offset_min(utc) : costean_tz_offset_min(1766840000LL);

    uint32_t boot_id = 0;
    int64_t boot_epoch_s = 0;
    costean_event_t *snap = (costean_event_t *)calloc(COSTEAN_EVENT_CAPACITY, sizeof(costean_event_t));
    uint32_t count = 0;

    if (s_ev_mutex && snap && xSemaphoreTake(s_ev_mutex, pdMS_TO_TICKS(200)) == pdTRUE) {
        boot_id = s_store.boot_id;
        boot_epoch_s = s_store.boot_epoch_s;
        count = costean_event_store_snapshot(&s_store, snap, COSTEAN_EVENT_CAPACITY);
        xSemaphoreGive(s_ev_mutex);
    }

    log_boot_segment_t segs[LOG_BUFFER_MAX_SEGMENTS];
    size_t seg_count = log_buffer_get_boot_segments(segs, LOG_BUFFER_MAX_SEGMENTS);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "nowUtc", (double)utc);
    cJSON_AddNumberToObject(root, "uptimeMs", (double)up_ms);
    cJSON_AddBoolToObject(root, "clockValid", clock_valid);
    cJSON_AddStringToObject(root, "timeZone", tz);
    cJSON_AddNumberToObject(root, "tzOffsetMin", tz_off_min);
    cJSON_AddNumberToObject(root, "bootId", (double)boot_id);
    cJSON_AddNumberToObject(root, "bootEpochS", (double)boot_epoch_s);

    cJSON *seg_arr = cJSON_CreateArray();
    for (size_t i = 0; i < seg_count; i++) {
        cJSON *so = cJSON_CreateObject();
        cJSON_AddNumberToObject(so, "bootId", (double)segs[i].boot_id);
        cJSON_AddNumberToObject(so, "startPos", (double)segs[i].start_pos);
        cJSON_AddNumberToObject(so, "bootEpochS", (double)segs[i].boot_epoch_s);
        cJSON_AddItemToArray(seg_arr, so);
    }
    cJSON_AddItemToObject(root, "segments", seg_arr);

    cJSON *ev_arr = cJSON_CreateArray();
    for (uint32_t i = 0; i < count; i++) {
        cJSON *eo = cJSON_CreateObject();
        cJSON_AddNumberToObject(eo, "seq", (double)snap[i].seq);
        cJSON_AddNumberToObject(eo, "bootId", (double)snap[i].boot_id);
        cJSON_AddNumberToObject(eo, "uptimeMs", (double)snap[i].uptime_ms);
        cJSON_AddNumberToObject(eo, "epochS", (double)snap[i].epoch_s);
        cJSON_AddStringToObject(eo, "severity", costean_ev_sev_str(snap[i].severity));
        cJSON_AddStringToObject(eo, "category", costean_ev_cat_str(snap[i].category));
        cJSON_AddStringToObject(eo, "code", snap[i].code);
        cJSON_AddStringToObject(eo, "message", snap[i].message);
        cJSON_AddItemToArray(ev_arr, eo);
    }
    cJSON_AddItemToObject(root, "events", ev_arr);

    free(snap);
    return root;
}
