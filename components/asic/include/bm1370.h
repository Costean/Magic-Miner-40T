#ifndef BM1370_H_
#define BM1370_H_

#include "asic_common.h"

typedef struct GlobalState GlobalState;
typedef struct bm_job bm_job;

#define BM1370_SERIALTX_DEBUG false
#define BM1370_SERIALRX_DEBUG false
#define BM1370_DEBUG_WORK false //causes insane amount of debug output
#define BM1370_DEBUG_JOBS false //causes insane amount of debug output

typedef struct __attribute__((__packed__))
{
    uint8_t job_id;
    uint8_t num_midstates;
    uint8_t starting_nonce[4];
    uint8_t nbits[4];
    uint8_t ntime[4];
    uint8_t merkle_root[32];
    uint8_t prev_block_hash[32];
    uint8_t version[4];
} BM1370_job;

uint8_t BM1370_init(GlobalState * GLOBAL_STATE);
void BM1370_send_work(GlobalState * GLOBAL_STATE, bm_job * next_bm_job);
void BM1370_set_version_mask(uint32_t version_mask);
int BM1370_set_max_baud(void);
float BM1370_send_hash_frequency(float frequency);
/* 40t.10: single-chip PLL0 (0x08) frequency write addressed by chip_addr (chip * address_interval). */
float BM1370_send_chip_hash_frequency(uint8_t chip_addr, float target_freq);
task_result * BM1370_process_work(GlobalState * GLOBAL_STATE);
void BM1370_read_registers(GlobalState * GLOBAL_STATE);
void BM1370_set_nonce_space(double nonce_percent, float frequency, uint16_t asic_count, uint16_t cores);
uint8_t BM1370_get_address_interval(void);
void BM1370_write_chip_register(uint8_t chip_addr, uint8_t reg_addr, uint32_t value);
void BM1370_read_chip_register(uint8_t chip_addr, uint8_t reg_addr);
/* 40t.8: broadcast register write (all chips), diagnostic die-temp variant only. */
void BM1370_write_broadcast_register(uint8_t reg_addr, uint32_t value);

#endif /* BM1370_H_ */
