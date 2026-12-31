/* Costean split: per-pool Stratum V2 job state. See pool_split_sv2_core.h.
 * Job/prev-hash pairing follows the upstream ESP-Miner stratum_v2_task.c (GPL-3.0), reworked so
 * each split pool keeps one current job instead of feeding the single shared work queue. */
#include "pool_split_sv2_core.h"

#include <stdlib.h>
#include <string.h>

static void free_ext_pending(sv2_conn_t *c)
{
    for (int i = 0; i < SV2_PENDING_JOBS_SIZE; i++) {
        if (c->ext_pending_jobs[i]) {
            sv2_ext_job_free(c->ext_pending_jobs[i]);
            c->ext_pending_jobs[i] = NULL;
        }
    }
}

void sv2_split_slot_free(sv2_split_slot_t *s)
{
    if (!s) {
        return;
    }
    free_ext_pending(&s->conn);
    if (s->ext_job) {
        sv2_ext_job_free(s->ext_job);
        s->ext_job = NULL;
    }
    s->has_std_job = false;
}

void sv2_split_slot_reset(sv2_split_slot_t *s, sv2_channel_type_t type)
{
    if (!s) {
        return;
    }
    sv2_split_slot_free(s);
    memset(s, 0, sizeof(*s));
    s->conn.channel_type = type;
}

bool sv2_split_slot_has_work(const sv2_split_slot_t *s)
{
    if (!s) {
        return false;
    }
    return s->conn.channel_type == SV2_CHANNEL_EXTENDED ? s->ext_job != NULL : s->has_std_job;
}

static void set_std_job(sv2_split_slot_t *s, uint32_t job_id, uint32_t version, const uint8_t merkle_root[32],
                        uint32_t ntime, sv2_split_event_t *ev)
{
    s->std_job.job_id = job_id;
    s->std_job.version = version;
    memcpy(s->std_job.merkle_root, merkle_root, 32);
    memcpy(s->std_job.prev_hash, s->conn.prev_hash, 32);
    s->std_job.ntime = ntime;
    s->std_job.nbits = s->conn.prev_hash_nbits;
    s->std_job.clean_jobs = true;
    s->has_std_job = true;
    s->std_dispatches = 0;
    ev->new_work = true;
    ev->clean = true;
    ev->ntime = ntime;
}

static void set_ext_job(sv2_split_slot_t *s, sv2_ext_job_t *job, uint32_t ntime, sv2_split_event_t *ev)
{
    memcpy(job->prev_hash, s->conn.prev_hash, 32);
    job->ntime = ntime;
    job->nbits = s->conn.prev_hash_nbits;
    job->clean_jobs = true;
    if (s->ext_job) {
        sv2_ext_job_free(s->ext_job);
    }
    s->ext_job = job;
    ev->new_work = true;
    ev->clean = true;
    ev->ntime = ntime;
}

static int on_new_mining_job(sv2_split_slot_t *s, const uint8_t *p, uint32_t len, sv2_split_event_t *ev)
{
    uint32_t channel_id, job_id, version, min_ntime;
    bool has_min_ntime;
    uint8_t merkle_root[32];
    if (sv2_parse_new_mining_job(p, len, &channel_id, &job_id, &has_min_ntime, &min_ntime, &version, merkle_root) != 0) {
        return -1;
    }
    if (s->has_std_job && s->std_job.job_id == job_id) {
        return 0;   /* duplicate */
    }
    if (has_min_ntime && s->conn.has_prev_hash) {
        set_std_job(s, job_id, version, merkle_root, min_ntime, ev);
        return 0;
    }
    sv2_pending_job_t *pj = &s->conn.pending_jobs[job_id % SV2_PENDING_JOBS_SIZE];
    pj->job_id = job_id;
    pj->version = version;
    memcpy(pj->merkle_root, merkle_root, 32);
    pj->valid = true;
    return 0;
}

static int on_new_ext_job(sv2_split_slot_t *s, const uint8_t *p, uint32_t len, sv2_split_event_t *ev)
{
    uint32_t channel_id;
    sv2_ext_job_t *job = sv2_parse_new_extended_mining_job(p, len, &channel_id);
    if (!job) {
        return -1;
    }
    if (s->ext_job && s->ext_job->job_id == job->job_id) {
        sv2_ext_job_free(job);
        return 0;
    }
    if (job->ntime > 0 && s->conn.has_prev_hash) {
        set_ext_job(s, job, job->ntime, ev);
        return 0;
    }
    int slot = job->job_id % SV2_PENDING_JOBS_SIZE;
    if (s->conn.ext_pending_jobs[slot]) {
        sv2_ext_job_free(s->conn.ext_pending_jobs[slot]);
    }
    s->conn.ext_pending_jobs[slot] = job;
    return 0;
}

static int on_set_new_prev_hash(sv2_split_slot_t *s, const uint8_t *p, uint32_t len, sv2_split_event_t *ev)
{
    uint32_t channel_id, job_id, min_ntime, nbits;
    uint8_t prev_hash[32];
    if (sv2_parse_set_new_prev_hash(p, len, &channel_id, &job_id, prev_hash, &min_ntime, &nbits) != 0) {
        return -1;
    }
    bool first = !s->conn.has_prev_hash;
    memcpy(s->conn.prev_hash, prev_hash, 32);
    s->conn.prev_hash_ntime = min_ntime;
    s->conn.prev_hash_nbits = nbits;
    s->conn.has_prev_hash = true;
    ev->prev_hash = true;
    ev->nbits = nbits;

    bool found = false;
    /* standard channel future jobs */
    sv2_pending_job_t *pj = &s->conn.pending_jobs[job_id % SV2_PENDING_JOBS_SIZE];
    if (pj->valid && pj->job_id == job_id) {
        set_std_job(s, job_id, pj->version, pj->merkle_root, min_ntime, ev);
        found = true;
    } else if (first) {
        /* a non-future job that arrived before the first prev hash: newest one wins */
        int best = -1;
        for (int i = 0; i < SV2_PENDING_JOBS_SIZE; i++) {
            if (s->conn.pending_jobs[i].valid &&
                (best < 0 || s->conn.pending_jobs[i].job_id > s->conn.pending_jobs[best].job_id)) {
                best = i;
            }
        }
        if (best >= 0) {
            sv2_pending_job_t *b = &s->conn.pending_jobs[best];
            set_std_job(s, b->job_id, b->version, b->merkle_root, min_ntime, ev);
            found = true;
        }
    }
    /* extended channel future jobs */
    int slot = job_id % SV2_PENDING_JOBS_SIZE;
    sv2_ext_job_t *ej = s->conn.ext_pending_jobs[slot];
    if (ej && ej->job_id == job_id) {
        s->conn.ext_pending_jobs[slot] = NULL;
        set_ext_job(s, ej, min_ntime, ev);
        found = true;
    } else if (first) {
        int best = -1;
        for (int i = 0; i < SV2_PENDING_JOBS_SIZE; i++) {
            sv2_ext_job_t *c = s->conn.ext_pending_jobs[i];
            if (c && (best < 0 || c->job_id > s->conn.ext_pending_jobs[best]->job_id)) {
                best = i;
            }
        }
        if (best >= 0) {
            ej = s->conn.ext_pending_jobs[best];
            s->conn.ext_pending_jobs[best] = NULL;
            set_ext_job(s, ej, min_ntime, ev);
            found = true;
        }
    }
    /* Jobs announced for the old block are stale now. */
    for (int i = 0; i < SV2_PENDING_JOBS_SIZE; i++) {
        s->conn.pending_jobs[i].valid = false;
    }
    free_ext_pending(&s->conn);

    if (!found) {
        /* The pool moved to a new block without a job we know: never hash the old block. */
        if (s->ext_job) {
            sv2_ext_job_free(s->ext_job);
            s->ext_job = NULL;
        }
        s->has_std_job = false;
        ev->work_lost = true;
    }
    return 0;
}

static void forget_seq(sv2_split_slot_t *s, uint32_t seq)
{
    int i = seq % SV2_SPLIT_SEQ_SLOTS;
    if (s->seq_tag[i] == seq + 1u) {
        s->seq_tag[i] = 0;
        s->seq_diff[i] = 0;
    }
}

uint32_t sv2_split_slot_record_submit(sv2_split_slot_t *s, double diff)
{
    uint32_t seq = s->conn.sequence_number++;
    int i = seq % SV2_SPLIT_SEQ_SLOTS;
    s->seq_tag[i] = seq + 1u;
    s->seq_diff[i] = diff;
    return seq;
}

double sv2_split_slot_credit(sv2_split_slot_t *s, uint32_t last_seq, uint32_t count, double fallback_diff)
{
    double total = 0;
    uint32_t credited = 0;
    uint32_t seq = last_seq;
    for (int step = 0; step < SV2_SPLIT_SEQ_SLOTS && credited < count; step++, seq--) {
        int i = seq % SV2_SPLIT_SEQ_SLOTS;
        if (s->seq_tag[i] == seq + 1u) {
            total += s->seq_diff[i];
            s->seq_tag[i] = 0;
            s->seq_diff[i] = 0;
            credited++;
        }
        if (seq == 0) {
            break;
        }
    }
    if (credited < count) {
        total += (double)(count - credited) * fallback_diff;
    }
    return total;
}

uint32_t sv2_split_slot_next_std_ntime(sv2_split_slot_t *s)
{
    uint32_t roll = s->std_dispatches;
    if (roll > SV2_SPLIT_MAX_NTIME_ROLL) {
        roll = SV2_SPLIT_MAX_NTIME_ROLL;
    } else {
        s->std_dispatches++;
    }
    return s->std_job.ntime + roll;
}

int sv2_split_slot_handle(sv2_split_slot_t *s, uint8_t msg_type, const uint8_t *payload,
                          uint32_t len, sv2_split_event_t *ev)
{
    memset(ev, 0, sizeof(*ev));
    switch (msg_type) {
        case SV2_MSG_NEW_MINING_JOB:
            return on_new_mining_job(s, payload, len, ev);
        case SV2_MSG_NEW_EXTENDED_MINING_JOB:
            return on_new_ext_job(s, payload, len, ev);
        case SV2_MSG_SET_NEW_PREV_HASH:
            return on_set_new_prev_hash(s, payload, len, ev);
        case SV2_MSG_SET_TARGET: {
            uint32_t channel_id;
            uint8_t t[32];
            if (sv2_parse_set_target(payload, len, &channel_id, t) != 0) {
                return -1;
            }
            memcpy(s->conn.target, t, 32);
            ev->target_changed = true;
            return 0;
        }
        case SV2_MSG_SUBMIT_SHARES_SUCCESS: {
            uint32_t channel_id, last_seq, accepted;
            if (sv2_parse_submit_shares_success(payload, len, &channel_id, &last_seq, &accepted) != 0) {
                return -1;
            }
            ev->accepted = accepted;
            ev->accepted_diff = sv2_split_slot_credit(s, last_seq, accepted, s->diff);
            if (last_seq + 1u > s->conn.resolved_shares) {
                s->conn.resolved_shares = last_seq + 1u;
            }
            return 0;
        }
        case SV2_MSG_SUBMIT_SHARES_ERROR: {
            uint32_t channel_id, seq;
            if (sv2_parse_submit_shares_error(payload, len, &channel_id, &seq, ev->error, sizeof(ev->error)) != 0) {
                return -1;
            }
            ev->rejected = true;
            forget_seq(s, seq);
            if (seq + 1u > s->conn.resolved_shares) {
                s->conn.resolved_shares = seq + 1u;
            }
            return 0;
        }
        default:
            return 1;
    }
}
