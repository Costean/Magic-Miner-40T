#ifndef STRATUM_V2_TASK_H
#define STRATUM_V2_TASK_H

#include <stdbool.h>
#include <stdint.h>

typedef struct GlobalState GlobalState;

void stratum_v2_task(void *pvParameters);
void stratum_v2_close_connection(GlobalState *GLOBAL_STATE);
int stratum_v2_submit_share(GlobalState *GLOBAL_STATE, uint32_t job_id, uint32_t nonce,
                            uint32_t ntime, uint32_t version);
int stratum_v2_submit_share_extended(GlobalState *GLOBAL_STATE, uint32_t job_id,
                                     uint32_t nonce, uint32_t ntime, uint32_t version,
                                     const uint8_t *extranonce, uint8_t extranonce_len);
bool stratum_v2_is_extended_channel(GlobalState *GLOBAL_STATE);
/* Decode a base58check SV2 authority key (version 0x0001 + 32-byte x-only key). */
bool stratum_v2_decode_authority_pubkey(const char *b58_key, uint8_t out[32]);

#endif // STRATUM_V2_TASK_H
