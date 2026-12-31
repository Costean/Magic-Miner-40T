#ifndef POOL_SPLIT_SV2_CORE_H_
#define POOL_SPLIT_SV2_CORE_H_
/* Costean split: per-pool Stratum V2 job state (pure C, no ESP-IDF, host tested in
 * test/host/test_pool_split_sv2_core.c).
 *
 * In split mode every SV2 pool keeps its own channel and its own "current job" here; the split
 * dispatcher (create_jobs_task) builds ASIC work from it whenever the weighted round robin picks
 * the pool. Messages are parsed with the upstream components/stratum_v2 parsers. The connection
 * task (stratum_split_sv2_task.c) owns the socket and Noise session and calls into this module
 * while holding the pool's lock. */

#include <stdbool.h>
#include <stdint.h>
#include "sv2_protocol.h"

/* Difficulty remembered per submitted share (by sequence number) so the achieved split credits
 * exactly the difficulty that was submitted, including batched SubmitShares.Success acks. */
#define SV2_SPLIT_SEQ_SLOTS 64
/* Standard channels: each re-dispatch of the same job rolls ntime by one second so the ASIC never
 * redoes the same header range (no duplicate shares). Capped well inside the network's +2 h rule. */
#define SV2_SPLIT_MAX_NTIME_ROLL 600

typedef struct sv2_split_slot {
    sv2_conn_t conn;              /* channel id, target, pending future jobs, prev hash (upstream struct) */
    bool has_std_job;
    sv2_job_t std_job;            /* current standard-channel job (prev hash applied) */
    uint32_t std_dispatches;      /* times std_job was handed to the ASIC (ntime roll) */
    sv2_ext_job_t *ext_job;       /* current extended-channel job (owned) */
    uint64_t en2_counter;         /* extended channels: next extranonce_2 */
    double diff;                  /* current share difficulty (set by the connection task from conn.target) */
    double seq_diff[SV2_SPLIT_SEQ_SLOTS];
    uint32_t seq_tag[SV2_SPLIT_SEQ_SLOTS];   /* sequence number + 1 stored in that slot (0 = empty) */
} sv2_split_slot_t;

typedef struct {
    bool new_work;          /* the current job changed */
    bool clean;             /* ... and old work is stale (new prev hash) */
    bool work_lost;         /* a new prev hash arrived with no matching job: stop using old work */
    bool target_changed;    /* conn.target holds the new share target */
    bool prev_hash;         /* new network prev hash; nbits below */
    uint32_t nbits;
    uint32_t ntime;         /* ntime of the new work (for the clock) */
    uint32_t accepted;      /* shares the pool accepted in this message */
    double accepted_diff;   /* their submitted difficulty, summed */
    bool rejected;
    char error[64];
} sv2_split_event_t;

/* Start a fresh session on this slot (frees any owned jobs). */
void sv2_split_slot_reset(sv2_split_slot_t *s, sv2_channel_type_t type);
void sv2_split_slot_free(sv2_split_slot_t *s);

/* Feed one decrypted SV2 message. 0 = handled, 1 = not a job/share message, -1 = parse error. */
int sv2_split_slot_handle(sv2_split_slot_t *s, uint8_t msg_type, const uint8_t *payload,
                          uint32_t len, sv2_split_event_t *ev);

bool sv2_split_slot_has_work(const sv2_split_slot_t *s);

/* Standard channel: ntime to use for the next dispatch of the current job (rolls, capped). */
uint32_t sv2_split_slot_next_std_ntime(sv2_split_slot_t *s);

/* A share is about to be submitted at difficulty diff: returns its sequence number. */
uint32_t sv2_split_slot_record_submit(sv2_split_slot_t *s, double diff);

/* Sum (and forget) the recorded difficulty of `count` shares ending at last_seq. Shares we have no
 * record of are credited at fallback_diff. */
double sv2_split_slot_credit(sv2_split_slot_t *s, uint32_t last_seq, uint32_t count, double fallback_diff);

#endif /* POOL_SPLIT_SV2_CORE_H_ */
