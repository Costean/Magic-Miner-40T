/* Costean split: one Stratum V2 pool connection (Noise NX, ChaCha20-Poly1305) running side by side
 * with the V1 / V1+TLS split connections. The handshake and channel setup follow upstream
 * ESP-Miner's stratum_v2_task.c (GPL-3.0) using components/stratum_v2 unchanged; the difference is
 * that jobs go into this pool's own slot (pool_split_sv2_core) instead of the shared work queue, so
 * the split dispatcher can interleave them with the other pools' work by percentage (no timer). */
#include "pool_split.h"

#include <string.h>
#include <stdlib.h>
#include <lwip/sockets.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "esp_transport.h"
#include "esp_transport_tcp.h"
#include "esp_heap_caps.h"
#include "freertos/task.h"

#include "global_state.h"
#include "system.h"
#include "connect.h"
#include "mining.h"
#include "utils.h"
#include "stratum_socket.h"
#include "stratum_v2_task.h"
#include "sv2_protocol.h"
#include "sv2_noise.h"
#include "pool_split_sv2_core.h"

#define MAX_RETRY_ATTEMPTS 5
#define TRANSPORT_TIMEOUT_MS 5000
#define SV2_SPLIT_FRAME_SIZE 8192

static const char *TAG = "stratum_split_sv2";

/* Tear the session down. The pool lock is held while the Noise context and the slot are freed so
 * the share submitter (ASIC result task) never uses a dead session. */
static void close_sv2(CosteanPoolRuntime *rt)
{
    esp_transport_handle_t t = NULL;
    if (xSemaphoreTake(rt->lock, portMAX_DELAY) == pdTRUE) {
        if (rt->sv2_noise) {
            sv2_noise_destroy((sv2_noise_ctx_t *)rt->sv2_noise);
            rt->sv2_noise = NULL;
        }
        sv2_split_slot_free(rt->sv2);
        rt->sv2_has_work = false;
        taskENTER_CRITICAL(&rt->mux);
        t = rt->transport;
        rt->transport = NULL;
        rt->connected = false;
        rt->ready = false;
        taskEXIT_CRITICAL(&rt->mux);
        xSemaphoreGive(rt->lock);
    }
    if (t) {
        esp_transport_close(t);
        esp_transport_destroy(t);
    }
    pool_split_refresh_effective();
}

static sv2_channel_type_t channel_for(const PoolConfig *pool)
{
    /* Extended is the default (extranonce rolling gives every dispatch unique work). Standard is
     * used only when the pool is set to it; then ntime rolling keeps re-dispatches unique. */
    return pool->sv2_channel_type == SV2_CHANNEL_STANDARD ? SV2_CHANNEL_STANDARD : SV2_CHANNEL_EXTENDED;
}

int pool_split_sv2_submit(CosteanPoolRuntime *rt, uint32_t job_id, uint32_t nonce, uint32_t ntime,
                          uint32_t version, const char *extranonce2_hex, double diff)
{
    if (!rt || !rt->is_sv2 || !rt->sv2) {
        return -1;
    }
    if (xSemaphoreTake(rt->lock, pdMS_TO_TICKS(2000)) != pdTRUE) {
        return -1;
    }
    int ret = -1;
    sv2_noise_ctx_t *noise = (sv2_noise_ctx_t *)rt->sv2_noise;
    esp_transport_handle_t t = rt->transport;
    sv2_split_slot_t *s = rt->sv2;
    if (noise && t && rt->connected && s->conn.channel_opened) {
        uint8_t buf[SV2_FRAME_HEADER_SIZE + 24 + 1 + 32];
        uint32_t seq = sv2_split_slot_record_submit(s, diff);
        int len;
        if (s->conn.channel_type == SV2_CHANNEL_EXTENDED) {
            uint8_t en2[32] = {0};
            uint8_t en2_len = s->conn.extranonce_size;
            if (en2_len > sizeof(en2)) {
                en2_len = sizeof(en2);
            }
            if (extranonce2_hex) {
                hex2bin(extranonce2_hex, en2, en2_len);
            }
            len = sv2_build_submit_shares_extended(buf, sizeof(buf), s->conn.channel_id, seq, job_id, nonce,
                                                   ntime, version, en2, en2_len);
        } else {
            len = sv2_build_submit_shares_standard(buf, sizeof(buf), s->conn.channel_id, seq, job_id, nonce,
                                                   ntime, version);
        }
        if (len > 0) {
            ret = sv2_noise_send(noise, t, buf, len);
        }
    }
    xSemaphoreGive(rt->lock);
    return ret;
}

static void apply_events(GlobalState *gs, CosteanPoolRuntime *rt, const sv2_split_event_t *ev)
{
    if (ev->prev_hash && ev->nbits) {
        gs->network_nonce_diff = (uint64_t)networkDifficulty(ev->nbits);
        suffixString(gs->network_nonce_diff, gs->network_diff_string, DIFF_STRING_SIZE, 0);
    }
    if (ev->new_work) {
        rt->work_received++;
        gs->SYSTEM_MODULE.work_received++;
        if (ev->ntime) {
            SYSTEM_notify_new_ntime(gs, ev->ntime);
        }
    }
    if (ev->accepted) {
        rt->shares_accepted += ev->accepted;
        pool_split_on_accepted(rt->slot, ev->accepted_diff);
        for (uint32_t i = 0; i < ev->accepted; i++) {
            SYSTEM_notify_accepted_share(gs);
        }
    }
    if (ev->rejected) {
        rt->shares_rejected++;
        char err[sizeof(ev->error)];
        memcpy(err, ev->error, sizeof(err));
        err[sizeof(err) - 1] = '\0';
        ESP_LOGW(TAG, "Pool %d share rejected: %s", rt->pool_index, err);
        SYSTEM_notify_rejected_share(gs, err);
    }
}

/* SV2 handshake on a connected transport. Returns true when the mining channel is open. */
static bool open_channel(GlobalState *gs, CosteanPoolRuntime *rt, PoolConfig *pool, esp_transport_handle_t transport,
                         sv2_noise_ctx_t *noise, sv2_channel_type_t type, uint8_t *frame, uint8_t *recv)
{
    uint8_t hdr_buf[6];
    sv2_frame_header_t hdr;
    int payload_len = 0;
    sv2_split_slot_t *s = rt->sv2;

    const char *model = gs->DEVICE_CONFIG.family.asic.name;
    int n = sv2_build_setup_connection(frame, SV2_SPLIT_FRAME_SIZE, pool->url, pool->port, "bitaxe",
                                       model ? model : "", "", "", type == SV2_CHANNEL_STANDARD ? 0x01 : 0x00);
    if (n < 0 || sv2_noise_send(noise, transport, frame, n) != 0) {
        pool_set_last_error(pool, "SV2: connection lost during setup");
        return false;
    }
    if (sv2_noise_recv(noise, transport, hdr_buf, recv, SV2_SPLIT_FRAME_SIZE, &payload_len) != 0) {
        pool_set_last_error(pool, "SV2: pool not responding");
        return false;
    }
    sv2_parse_frame_header(hdr_buf, &hdr);
    uint16_t used_version;
    uint32_t flags;
    if (hdr.msg_type != SV2_MSG_SETUP_CONNECTION_SUCCESS ||
        sv2_parse_setup_connection_success(recv, payload_len, &used_version, &flags) != 0) {
        pool_set_last_error(pool, "SV2: pool rejected the connection setup");
        return false;
    }

    /* Ask for a channel sized to this pool's share of the miner. */
    float ghs = gs->SYSTEM_MODULE.hashrate_10m > 0 ? gs->SYSTEM_MODULE.hashrate_10m : 1000.0f;
    unsigned pct = rt->configured_percent ? rt->configured_percent : 10;
    float nominal = ghs * 1e9f * (float)pct / 100.0f;
    const char *user = pool->user ? pool->user : "";
    if (type == SV2_CHANNEL_EXTENDED) {
        n = sv2_build_open_extended_mining_channel(frame, SV2_SPLIT_FRAME_SIZE, 1, user, nominal, 2);
    } else {
        n = sv2_build_open_standard_mining_channel(frame, SV2_SPLIT_FRAME_SIZE, 1, user, nominal);
    }
    if (n < 0 || sv2_noise_send(noise, transport, frame, n) != 0) {
        pool_set_last_error(pool, "SV2: connection lost opening the channel");
        return false;
    }
    if (sv2_noise_recv(noise, transport, hdr_buf, recv, SV2_SPLIT_FRAME_SIZE, &payload_len) != 0) {
        pool_set_last_error(pool, "SV2: pool not responding");
        return false;
    }
    sv2_parse_frame_header(hdr_buf, &hdr);
    uint8_t expect = type == SV2_CHANNEL_EXTENDED ? SV2_MSG_OPEN_EXTENDED_MINING_CHANNEL_SUCCESS
                                                  : SV2_MSG_OPEN_STANDARD_MINING_CHANNEL_SUCCESS;
    if (hdr.msg_type != expect) {
        pool_set_last_error(pool, "SV2: pool rejected the miner (check the user / channel type)");
        return false;
    }
    uint32_t request_id, channel_id, group_id;
    uint8_t target[32];
    uint8_t prefix[32];
    uint8_t prefix_len = 0;
    if (xSemaphoreTake(rt->lock, portMAX_DELAY) != pdTRUE) {
        return false;
    }
    bool ok;
    if (type == SV2_CHANNEL_EXTENDED) {
        uint16_t en_size = 0;
        ok = sv2_parse_open_extended_channel_success(recv, payload_len, &request_id, &channel_id, target, &en_size,
                                                     prefix, &prefix_len, &group_id) == 0;
        if (ok && en_size > 32) {
            ok = false;   /* larger than the ASIC job's extranonce buffer */
        }
        if (ok) {
            s->conn.extranonce_size = (uint8_t)en_size;
            s->conn.extranonce_prefix_len = prefix_len;
            memcpy(s->conn.extranonce_prefix, prefix, prefix_len);
            s->en2_counter = 0;
        }
    } else {
        ok = sv2_parse_open_channel_success(recv, payload_len, &request_id, &channel_id, target, prefix, &prefix_len,
                                            &group_id) == 0;
    }
    if (ok) {
        s->conn.channel_id = channel_id;
        s->conn.channel_opened = true;
        memcpy(s->conn.target, target, 32);
        s->diff = hash_to_pdiff(target);
        rt->difficulty = s->diff;
    }
    xSemaphoreGive(rt->lock);
    if (!ok) {
        pool_set_last_error(pool, "SV2: could not read the channel reply");
        return false;
    }
    ESP_LOGI(TAG, "Pool %d SV2 %s channel %lu open, difficulty %g", rt->pool_index,
             type == SV2_CHANNEL_EXTENDED ? "extended" : "standard", (unsigned long)channel_id, rt->difficulty);
    return true;
}

void pool_split_sv2_connection_task(void *pvParameters)
{
    CosteanPoolRuntime *rt = (CosteanPoolRuntime *)pvParameters;
    GlobalState *gs = pool_split_global();
    if (!gs || !rt || !rt->sv2) {
        ESP_LOGE(TAG, "SV2 split task started without state");
        vTaskDelete(NULL);
        return;
    }
    uint8_t *frame = heap_caps_malloc(SV2_SPLIT_FRAME_SIZE, MALLOC_CAP_SPIRAM);
    uint8_t *recv = heap_caps_malloc(SV2_SPLIT_FRAME_SIZE, MALLOC_CAP_SPIRAM);
    if (!frame || !recv) {
        ESP_LOGE(TAG, "Pool %d: no memory for SV2 frame buffers", rt->pool_index);
        free(frame);
        free(recv);
        vTaskDelete(NULL);
        return;
    }

    PoolConfig *pool = &gs->SYSTEM_MODULE.pools[rt->pool_index];
    ESP_LOGI(TAG, "Split SV2 connection starting for pool %d (%s:%u, %u%%)", rt->pool_index,
             pool->url ? pool->url : "?", pool->port, rt->configured_percent);
    int retry_attempts = 0;

    while (!rt->should_stop) {
        if (!net_is_connected()) {
            vTaskDelay(pdMS_TO_TICKS(2000));
            continue;
        }
        if (!gs->ASIC_initalized) {
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        if (retry_attempts >= MAX_RETRY_ATTEMPTS) {
            ESP_LOGW(TAG, "Pool %d reached max retries, backing off", rt->pool_index);
            close_sv2(rt);
            retry_attempts = 0;
            vTaskDelay(pdMS_TO_TICKS(15000));
            continue;
        }
        pool = &gs->SYSTEM_MODULE.pools[rt->pool_index];
        if (!pool->url || !pool->url[0]) {
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }
        close_sv2(rt);

        stratum_connection_info_t ci;
        if (stratum_socket_resolve(pool->url, pool->port, &ci) != ESP_OK) {
            pool_set_last_error(pool, "SV2: pool address could not be resolved");
            retry_attempts++;
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }
        esp_transport_handle_t transport = esp_transport_tcp_init();
        if (!transport) {
            retry_attempts++;
            vTaskDelay(pdMS_TO_TICKS(2000));
            continue;
        }
        ESP_LOGI(TAG, "Connecting pool %d to stratum2+tcp://%s:%u (%s)", rt->pool_index, pool->url, pool->port, ci.host_ip);
        if (esp_transport_connect(transport, ci.host_ip, pool->port, TRANSPORT_TIMEOUT_MS) != ESP_OK) {
            pool_set_last_error(pool, "SV2: pool unreachable");
            esp_transport_close(transport);
            esp_transport_destroy(transport);
            retry_attempts++;
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }
        stratum_socket_set_options(transport);

        sv2_channel_type_t type = channel_for(pool);
        sv2_noise_ctx_t *noise = sv2_noise_create();
        if (xSemaphoreTake(rt->lock, portMAX_DELAY) == pdTRUE) {
            sv2_split_slot_reset(rt->sv2, type);
            rt->sv2_has_work = false;
            rt->version_mask = STRATUM_DEFAULT_VERSION_MASK;
            rt->difficulty = 1.0;
            rt->sv2_noise = noise;
            taskENTER_CRITICAL(&rt->mux);
            rt->transport = transport;
            taskEXIT_CRITICAL(&rt->mux);
            xSemaphoreGive(rt->lock);
        }
        if (!noise) {
            close_sv2(rt);
            retry_attempts++;
            vTaskDelay(pdMS_TO_TICKS(2000));
            continue;
        }

        uint8_t auth_key[32];
        bool has_auth = stratum_v2_decode_authority_pubkey(pool->sv2_authority_pubkey, auth_key);
        if (pool->sv2_require_auth && !has_auth) {
            pool_set_last_error(pool, "SV2: authority key required but none is saved");
            close_sv2(rt);
            retry_attempts++;
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }
        if (sv2_noise_handshake(noise, transport, has_auth ? auth_key : NULL) != 0) {
            pool_set_last_error(pool, has_auth ? "SV2: handshake failed (check the authority key)" : "SV2: handshake failed");
            close_sv2(rt);
            retry_attempts++;
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }
        if (!open_channel(gs, rt, pool, transport, noise, type, frame, recv)) {
            close_sv2(rt);
            retry_attempts++;
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }
        pool_set_last_error(pool, "");
        taskENTER_CRITICAL(&rt->mux);
        rt->connected = true;
        taskEXIT_CRITICAL(&rt->mux);
        pool_split_refresh_effective();

        while (!rt->should_stop) {
            uint8_t hdr_buf[6];
            sv2_frame_header_t hdr;
            int payload_len = 0;
            if (sv2_noise_recv(noise, transport, hdr_buf, recv, SV2_SPLIT_FRAME_SIZE, &payload_len) != 0) {
                ESP_LOGW(TAG, "Pool %d: SV2 receive failed, reconnecting", rt->pool_index);
                retry_attempts++;
                break;
            }
            sv2_parse_frame_header(hdr_buf, &hdr);
            if (hdr.msg_length > (uint32_t)payload_len) {
                hdr.msg_length = (uint32_t)payload_len;
            }
            sv2_split_event_t ev;
            bool kick = false;
            int rc = 1;
            if (xSemaphoreTake(rt->lock, portMAX_DELAY) == pdTRUE) {
                rc = sv2_split_slot_handle(rt->sv2, hdr.msg_type, recv, hdr.msg_length, &ev);
                if (rc == 0) {
                    if (ev.target_changed) {
                        rt->sv2->diff = hash_to_pdiff(rt->sv2->conn.target);
                        rt->difficulty = rt->sv2->diff;
                        ESP_LOGI(TAG, "Pool %d difficulty %g", rt->pool_index, rt->difficulty);
                    }
                    if (ev.new_work && rt->sv2->conn.channel_type == SV2_CHANNEL_EXTENDED) {
                        rt->sv2->en2_counter = 0;
                    }
                    rt->sv2_has_work = sv2_split_slot_has_work(rt->sv2);
                    rt->ready = rt->connected && rt->sv2_has_work;
                    kick = ev.new_work && ev.clean;
                }
                xSemaphoreGive(rt->lock);
            }
            if (rc < 0) {
                ESP_LOGW(TAG, "Pool %d: could not parse SV2 message 0x%02x", rt->pool_index, hdr.msg_type);
                continue;
            }
            if (rc > 0) {
                ESP_LOGD(TAG, "Pool %d: SV2 message 0x%02x ignored", rt->pool_index, hdr.msg_type);
                continue;
            }
            apply_events(gs, rt, &ev);
            if (ev.new_work || ev.work_lost) {
                pool_split_refresh_effective();
            }
            if (kick) {
                pool_split_kick(rt->slot);
            }
            if (ev.new_work) {
                retry_attempts = 0;
            }
        }
        close_sv2(rt);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }

    close_sv2(rt);
    free(frame);
    free(recv);
    vTaskDelete(NULL);
}
