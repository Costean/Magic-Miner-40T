// Costean split with Stratum V2: per-pool SV2 job state (pool_split_sv2_core.c, fed real SV2 message
// encodings through the upstream parsers) and the mixed V1 / V1+TLS / SV2 weighted round robin
// with failover and credited-difficulty tracking (costean_split + PoolSplit). No timer anywhere:
// the dispatcher only reacts to job requests.
#include "check.h"
#include <string.h>
#include <math.h>
#include <stdint.h>
#include <vector>
extern "C" {
#include "pool_split_sv2_core.h"
#include "pool_split_core.h"
#include "costean_split.h"
}

static void u32(std::vector<uint8_t> &b, uint32_t v) { for (int i = 0; i < 4; i++) b.push_back((uint8_t)(v >> (8 * i))); }
static void u16(std::vector<uint8_t> &b, uint16_t v) { b.push_back((uint8_t)v); b.push_back((uint8_t)(v >> 8)); }
static void fill(std::vector<uint8_t> &b, uint8_t v, int n) { for (int i = 0; i < n; i++) b.push_back(v); }

static std::vector<uint8_t> new_mining_job(uint32_t job, bool current, uint32_t ntime, uint32_t version, uint8_t mr)
{
    std::vector<uint8_t> b; u32(b, 7); u32(b, job);
    b.push_back(current ? 1 : 0); if (current) u32(b, ntime);
    u32(b, version); fill(b, mr, 32); return b;
}
static std::vector<uint8_t> new_ext_job(uint32_t job, bool current, uint32_t ntime, bool vroll)
{
    std::vector<uint8_t> b; u32(b, 7); u32(b, job);
    b.push_back(current ? 1 : 0); if (current) u32(b, ntime);
    u32(b, 0x20000000); b.push_back(vroll ? 1 : 0);
    b.push_back(1); fill(b, 0xAB, 32);                  // one merkle branch
    u16(b, 10); fill(b, 0x11, 10);                      // coinbase prefix
    u16(b, 6); fill(b, 0x22, 6);                        // coinbase suffix
    return b;
}
static std::vector<uint8_t> prev_hash(uint32_t job, uint8_t ph, uint32_t ntime, uint32_t nbits)
{
    std::vector<uint8_t> b; u32(b, 7); u32(b, job); fill(b, ph, 32); u32(b, ntime); u32(b, nbits); return b;
}
static std::vector<uint8_t> set_target(uint8_t hi)
{
    std::vector<uint8_t> b; u32(b, 7); fill(b, 0xFF, 28); b.push_back(0); b.push_back(0); b.push_back(hi); b.push_back(0); return b;
}
static std::vector<uint8_t> success(uint32_t last_seq, uint32_t count)
{
    std::vector<uint8_t> b; u32(b, 7); u32(b, last_seq); u32(b, count); fill(b, 0, 8); return b;
}
static std::vector<uint8_t> error_msg(uint32_t seq, const char *code)
{
    std::vector<uint8_t> b; u32(b, 7); u32(b, seq); b.push_back((uint8_t)strlen(code));
    for (const char *p = code; *p; p++) b.push_back((uint8_t)*p);
    return b;
}
static int feed(sv2_split_slot_t *s, uint8_t type, const std::vector<uint8_t> &p, sv2_split_event_t *ev)
{
    return sv2_split_slot_handle(s, type, p.data(), (uint32_t)p.size(), ev);
}

TEST(ext_future_job_waits_for_prev_hash)
{
    sv2_split_slot_t s; memset(&s, 0, sizeof(s)); sv2_split_slot_reset(&s, SV2_CHANNEL_EXTENDED);
    sv2_split_event_t ev;
    CHECK_EQ(feed(&s, SV2_MSG_NEW_EXTENDED_MINING_JOB, new_ext_job(5, false, 0, true), &ev), 0);
    CHECK(!ev.new_work); CHECK(!sv2_split_slot_has_work(&s));
    CHECK_EQ(feed(&s, SV2_MSG_SET_NEW_PREV_HASH, prev_hash(5, 0x33, 1700000000, 0x1703a30c), &ev), 0);
    CHECK(ev.new_work); CHECK(ev.clean); CHECK(ev.prev_hash); CHECK_EQ(ev.nbits, 0x1703a30c);
    CHECK(sv2_split_slot_has_work(&s));
    CHECK_EQ(s.ext_job->job_id, 5); CHECK_EQ(s.ext_job->ntime, 1700000000u); CHECK_EQ(s.ext_job->prev_hash[0], 0x33);
    CHECK_EQ(s.ext_job->coinbase_prefix_len, 10); CHECK(s.ext_job->version_rolling_allowed);
    // a current (non-future) job on the same prev hash replaces it at once
    CHECK_EQ(feed(&s, SV2_MSG_NEW_EXTENDED_MINING_JOB, new_ext_job(6, true, 1700000005, false), &ev), 0);
    CHECK(ev.new_work); CHECK_EQ(s.ext_job->job_id, 6); CHECK_EQ(s.ext_job->prev_hash[31], 0x33);
    CHECK(!s.ext_job->version_rolling_allowed);
    // duplicate is ignored
    CHECK_EQ(feed(&s, SV2_MSG_NEW_EXTENDED_MINING_JOB, new_ext_job(6, true, 1700000005, false), &ev), 0);
    CHECK(!ev.new_work);
    sv2_split_slot_free(&s);
}

TEST(std_job_and_ntime_roll)
{
    sv2_split_slot_t s; memset(&s, 0, sizeof(s)); sv2_split_slot_reset(&s, SV2_CHANNEL_STANDARD);
    sv2_split_event_t ev;
    feed(&s, SV2_MSG_NEW_MINING_JOB, new_mining_job(9, false, 0, 0x20000000, 0x44), &ev);
    CHECK(!sv2_split_slot_has_work(&s));
    feed(&s, SV2_MSG_SET_NEW_PREV_HASH, prev_hash(9, 0x55, 1000, 0x1d00ffff), &ev);
    CHECK(sv2_split_slot_has_work(&s)); CHECK(ev.clean);
    CHECK_EQ(s.std_job.job_id, 9); CHECK_EQ(s.std_job.merkle_root[0], 0x44); CHECK_EQ(s.std_job.prev_hash[0], 0x55);
    CHECK_EQ(sv2_split_slot_next_std_ntime(&s), 1000);
    CHECK_EQ(sv2_split_slot_next_std_ntime(&s), 1001);
    CHECK_EQ(sv2_split_slot_next_std_ntime(&s), 1002);
    for (int i = 0; i < 2000; i++) sv2_split_slot_next_std_ntime(&s);
    CHECK_EQ(sv2_split_slot_next_std_ntime(&s), 1000 + SV2_SPLIT_MAX_NTIME_ROLL);   // capped
    // a new job resets the roll
    feed(&s, SV2_MSG_NEW_MINING_JOB, new_mining_job(10, true, 1500, 0x20000000, 0x66), &ev);
    CHECK(ev.new_work); CHECK_EQ(sv2_split_slot_next_std_ntime(&s), 1500);
    sv2_split_slot_free(&s);
}

TEST(prev_hash_without_job_drops_stale_work)
{
    sv2_split_slot_t s; memset(&s, 0, sizeof(s)); sv2_split_slot_reset(&s, SV2_CHANNEL_EXTENDED);
    sv2_split_event_t ev;
    feed(&s, SV2_MSG_NEW_EXTENDED_MINING_JOB, new_ext_job(1, false, 0, true), &ev);
    feed(&s, SV2_MSG_SET_NEW_PREV_HASH, prev_hash(1, 0x01, 100, 0x1d00ffff), &ev);
    CHECK(sv2_split_slot_has_work(&s));
    feed(&s, SV2_MSG_SET_NEW_PREV_HASH, prev_hash(77, 0x02, 200, 0x1d00ffff), &ev);
    CHECK(ev.work_lost); CHECK(!sv2_split_slot_has_work(&s));
    sv2_split_slot_free(&s);
}

TEST(current_job_before_first_prev_hash_is_used)
{
    sv2_split_slot_t s; memset(&s, 0, sizeof(s)); sv2_split_slot_reset(&s, SV2_CHANNEL_STANDARD);
    sv2_split_event_t ev;
    feed(&s, SV2_MSG_NEW_MINING_JOB, new_mining_job(3, true, 50, 0x20000000, 0x10), &ev);
    CHECK(!ev.new_work);   // no prev hash yet
    feed(&s, SV2_MSG_SET_NEW_PREV_HASH, prev_hash(99, 0x20, 60, 0x1d00ffff), &ev);
    CHECK(ev.new_work); CHECK_EQ(s.std_job.job_id, 3); CHECK_EQ(s.std_job.ntime, 60u);
    sv2_split_slot_free(&s);
}

TEST(target_and_parse_errors)
{
    sv2_split_slot_t s; memset(&s, 0, sizeof(s)); sv2_split_slot_reset(&s, SV2_CHANNEL_EXTENDED);
    sv2_split_event_t ev;
    CHECK_EQ(feed(&s, SV2_MSG_SET_TARGET, set_target(0x7f), &ev), 0);
    CHECK(ev.target_changed); CHECK_EQ(s.conn.target[30], 0x7f);
    std::vector<uint8_t> shortmsg(5, 0);
    CHECK_EQ(feed(&s, SV2_MSG_SET_NEW_PREV_HASH, shortmsg, &ev), -1);
    CHECK_EQ(feed(&s, SV2_MSG_NEW_EXTENDED_MINING_JOB, shortmsg, &ev), -1);
    CHECK_EQ(feed(&s, 0x99, shortmsg, &ev), 1);
    sv2_split_slot_free(&s);
}

TEST(credited_difficulty_follows_submitted_shares)
{
    sv2_split_slot_t s; memset(&s, 0, sizeof(s)); sv2_split_slot_reset(&s, SV2_CHANNEL_EXTENDED);
    s.diff = 1000;
    sv2_split_event_t ev;
    CHECK_EQ(sv2_split_slot_record_submit(&s, 100), 0);
    CHECK_EQ(sv2_split_slot_record_submit(&s, 200), 1);
    CHECK_EQ(sv2_split_slot_record_submit(&s, 300), 2);
    feed(&s, SV2_MSG_SUBMIT_SHARES_ERROR, error_msg(1, "difficulty-too-low"), &ev);
    CHECK(ev.rejected); CHECK(strcmp(ev.error, "difficulty-too-low") == 0);
    feed(&s, SV2_MSG_SUBMIT_SHARES_SUCCESS, success(2, 2), &ev);   // batched ack of seq 0 and 2
    CHECK_EQ(ev.accepted, 2); CHECK(fabs(ev.accepted_diff - 400) < 1e-9);
    CHECK_EQ(s.conn.resolved_shares, 3);
    // an ack for a share we have no record of is credited at the current difficulty
    feed(&s, SV2_MSG_SUBMIT_SHARES_SUCCESS, success(2, 1), &ev);
    CHECK(fabs(ev.accepted_diff - 1000) < 1e-9);
    // sequence numbers wrap the ring without mixing up shares
    for (int i = 0; i < 3 * SV2_SPLIT_SEQ_SLOTS; i++) sv2_split_slot_record_submit(&s, 7);
    uint32_t last = s.conn.sequence_number - 1;
    feed(&s, SV2_MSG_SUBMIT_SHARES_SUCCESS, success(last, 10), &ev);
    CHECK(fabs(ev.accepted_diff - 70) < 1e-9);
    sv2_split_slot_free(&s);
}

// --- mixed-protocol dispatch ---------------------------------------------------------------
// Pools: 0 = V1 (50 %), 1 = V1+TLS (30 %), 2 = SV2 (20 %). The dispatcher does not know or care
// about the protocol: it hands out ASIC jobs by weight, and the protocol-specific part (which
// connection the share goes back to) is keyed by the slot stored in the job.
static std::vector<int> dispatch(int n)
{
    std::vector<int> c(4, 0);
    for (int i = 0; i < n; i++) { int s = costean_split_next(); if (s >= 0) c[s]++; }
    return c;
}

TEST(mixed_v1_tls_sv2_split_by_percentage)
{
    pool_split_config_t cfg; memset(&cfg, 0, sizeof(cfg)); cfg.count = 4;
    cfg.percent[0] = 50; cfg.percent[1] = 30; cfg.percent[2] = 20;
    cfg.has_url[0] = cfg.has_url[1] = cfg.has_url[2] = true; cfg.is_sv2[2] = true;
    CHECK_EQ(pool_split_validate(&cfg, true), POOL_SPLIT_OK);
    uint8_t w[3] = {50, 30, 20};
    costean_split_setup(w, 3);
    bool h[3] = {true, true, true}; uint8_t eff[4] = {0};
    costean_split_update(h, 1000, eff);
    CHECK_EQ(eff[0], 50); CHECK_EQ(eff[1], 30); CHECK_EQ(eff[2], 20);
    std::vector<int> c = dispatch(1000);
    CHECK_EQ(c[0], 500); CHECK_EQ(c[1], 300); CHECK_EQ(c[2], 200);   // exact: smooth WRR
    // interleaved, not batched: in any 10 consecutive jobs each pool gets its share
    std::vector<int> win(3, 0);
    for (int i = 0; i < 10; i++) win[costean_split_next()]++;
    CHECK_EQ(win[0], 5); CHECK_EQ(win[1], 3); CHECK_EQ(win[2], 2);
}

TEST(any_combination_and_failover_to_100)
{
    const bool sv2_sets[4][3] = {{false, false, true}, {true, true, false}, {true, true, true}, {true, false, true}};
    for (auto &set : sv2_sets) {
        pool_split_config_t cfg; memset(&cfg, 0, sizeof(cfg)); cfg.count = 4;
        cfg.percent[0] = 60; cfg.percent[1] = 25; cfg.percent[2] = 15;
        for (int i = 0; i < 3; i++) { cfg.has_url[i] = true; cfg.is_sv2[i] = set[i]; }
        CHECK_EQ(pool_split_validate(&cfg, true), POOL_SPLIT_OK);
        uint8_t w[3] = {60, 25, 15};
        costean_split_setup(w, 3);
        uint8_t eff[4] = {0};
        bool all[3] = {true, true, true};
        costean_split_update(all, 1000, eff);
        // pool 0 drops: its share moves to the others in proportion
        bool down0[3] = {false, true, true};
        costean_split_update(down0, 2000, eff);
        CHECK_EQ(eff[0], 0); CHECK_EQ(eff[1] + eff[2], 100); CHECK(eff[1] > eff[2]);
        CHECK(costean_split_failover());
        std::vector<int> c = dispatch(400);
        CHECK_EQ(c[0], 0);
        // only pool 2 left: 100 %
        bool only2[3] = {false, false, true};
        costean_split_update(only2, 3000, eff);
        CHECK_EQ(eff[2], 100);
        c = dispatch(100); CHECK_EQ(c[2], 100);
        // nothing healthy: no work handed out
        bool none[3] = {false, false, false};
        costean_split_update(none, 4000, eff);
        CHECK_EQ(costean_split_next(), -1);
        // pools come back: share restored after the rejoin hold-off
        costean_split_update(all, 5000, eff);
        costean_split_update(all, 5000 + 31000, eff);
        CHECK_EQ(eff[0], 60); CHECK_EQ(eff[1], 25); CHECK_EQ(eff[2], 15);
    }
}

TEST(sv2_backup_takes_over_only_when_weighted_pools_fail)
{
    pool_split_config_t cfg; memset(&cfg, 0, sizeof(cfg)); cfg.count = 4;
    cfg.percent[0] = 70; cfg.percent[1] = 30; cfg.percent[2] = 0;
    for (int i = 0; i < 3; i++) cfg.has_url[i] = true;
    cfg.is_sv2[2] = true;
    CHECK(pool_split_is_member(&cfg, 2));
    uint8_t w[3] = {70, 30, 0};
    costean_split_setup(w, 3);
    uint8_t eff[4] = {0};
    bool all[3] = {true, true, true};
    costean_split_update(all, 1000, eff);
    CHECK_EQ(eff[2], 0);
    CHECK_EQ(dispatch(100)[2], 0);
    bool only_backup[3] = {false, false, true};
    costean_split_update(only_backup, 2000, eff);
    CHECK_EQ(eff[2], 100);
    CHECK_EQ(dispatch(50)[2], 50);
}

TEST(achieved_split_from_credited_difficulty_mixed)
{
    // Each pool is paid by accepted difficulty. SV2 acks arrive batched; V1 acks one by one.
    uint8_t w[3] = {50, 30, 20};
    costean_split_setup(w, 3);
    bool all[3] = {true, true, true}; uint8_t eff[4];
    costean_split_update(all, 0, eff);
    sv2_split_slot_t sv; memset(&sv, 0, sizeof(sv)); sv2_split_slot_reset(&sv, SV2_CHANNEL_EXTENDED);
    sv.diff = 512;
    const double d[3] = {1024, 2048, 512};   // per-pool share difficulty
    uint64_t now = 1000;
    int pending = 0;
    sv2_split_event_t ev;
    for (int i = 0; i < 6000; i++) {
        int s = costean_split_next();
        now += 50;
        // every job of pool s yields work worth (job count) at that pool; turn it into shares at d[s]
        // with equal expected hashes per job: shares per job = 1 / d (scaled)
        static double acc[3] = {0, 0, 0};
        acc[s] += 2048.0 / d[s];
        while (acc[s] >= 1.0) {
            acc[s] -= 1.0;
            if (s == 2) {
                sv2_split_slot_record_submit(&sv, d[2]);
                if (++pending == 5) {   // pool acks 5 at a time
                    std::vector<uint8_t> m = success(sv.conn.sequence_number - 1, 5);
                    sv2_split_slot_handle(&sv, SV2_MSG_SUBMIT_SHARES_SUCCESS, m.data(), (uint32_t)m.size(), &ev);
                    costean_split_on_accepted(2, ev.accepted_diff, now);
                    pending = 0;
                }
            } else {
                costean_split_on_accepted(s, d[s], now);
            }
        }
    }
    double g[3], tot = 0;
    for (int i = 0; i < 3; i++) { g[i] = costean_split_credited_ghs(i, now); tot += g[i]; }
    CHECK(tot > 0);
    CHECK(fabs(g[0] / tot - 0.50) < 0.02);
    CHECK(fabs(g[1] / tot - 0.30) < 0.02);
    CHECK(fabs(g[2] / tot - 0.20) < 0.02);
    printf("     achieved split from credited difficulty: %.1f / %.1f / %.1f %%\n", 100 * g[0] / tot, 100 * g[1] / tot, 100 * g[2] / tot);
    sv2_split_slot_free(&sv);
}

TEST(four_pools_v1_tls_sv2_even_split_and_failover)
{
    pool_split_config_t cfg; memset(&cfg, 0, sizeof(cfg)); cfg.count = 4;
    for (int i = 0; i < 4; i++) { cfg.percent[i] = 25; cfg.has_url[i] = true; }
    cfg.is_sv2[2] = true; cfg.is_sv2[3] = true;                       // V1, V1+TLS, SV2, SV2
    CHECK_EQ(pool_split_validate(&cfg, true), POOL_SPLIT_OK);
    cfg.percent[0] = 34; cfg.percent[1] = 33; cfg.percent[2] = 33; cfg.percent[3] = 0;   // three weighted + one backup
    CHECK_EQ(pool_split_validate(&cfg, true), POOL_SPLIT_OK);
    cfg.percent[3] = 1; CHECK_EQ(pool_split_validate(&cfg, true), POOL_SPLIT_ERR_SUM);
    uint8_t w[4] = {25, 25, 25, 25};
    costean_split_setup(w, 4);
    bool h[4] = {true, true, true, true}; uint8_t eff[4] = {0};
    costean_split_update(h, 1000000, eff);
    CHECK_EQ(eff[0], 25); CHECK_EQ(eff[1], 25); CHECK_EQ(eff[2], 25); CHECK_EQ(eff[3], 25);
    std::vector<int> c = dispatch(1000);
    CHECK_EQ(c[0], 250); CHECK_EQ(c[1], 250); CHECK_EQ(c[2], 250); CHECK_EQ(c[3], 250);
    h[2] = false;                                                      // the first SV2 pool drops
    costean_split_update(h, 2000000, eff);
    CHECK_EQ(eff[2], 0); CHECK_EQ(eff[0] + eff[1] + eff[3], 100);
    h[0] = false; h[1] = false; costean_split_update(h, 3000000, eff);
    CHECK_EQ(eff[3], 100);                                              // one pool left takes everything
}

int main() { return run_all("split_sv2"); }
