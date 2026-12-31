// Host unit tests for Magic Miner 40T per-chip frequency tuning core (40t.10).
// Covers: clamp, step, rolling 1m/10m stats & hash/nonce share, suggest state machine, NVS encoding, and fallback logic.
#include "mm40t_chips_core.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond) do {     if (cond) { g_pass++; }     else { g_fail++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

#define CHECK_NEAR(a, b, eps) CHECK(fabsf((a) - (b)) <= (eps))

static void test_clamp_and_step(void)
{
    float lo = 0, hi = 0;

    /* Eco 500 MHz -> [350, 525] */
    mm40t_chip_freq_bounds(500.0f, &lo, &hi);
    CHECK_NEAR(lo, 350.0f, 0.01f);
    CHECK_NEAR(hi, 525.0f, 0.01f);
    CHECK_NEAR(mm40t_chip_clamp_freq(300.0f, 500.0f), 350.0f, 0.01f);
    CHECK_NEAR(mm40t_chip_clamp_freq(600.0f, 500.0f), 525.0f, 0.01f);
    CHECK_NEAR(mm40t_chip_clamp_freq(487.5f, 500.0f), 487.5f, 0.01f);
    CHECK_NEAR(mm40t_chip_clamp_freq(490.0f, 500.0f), 487.5f, 0.01f); /* snaps to 6.25 grid */

    /* Global 512.5 MHz -> still capped at 525 MHz (no chip above 525 unless global is higher) */
    mm40t_chip_freq_bounds(512.5f, &lo, &hi);
    CHECK_NEAR(lo, 362.5f, 0.01f);
    CHECK_NEAR(hi, 525.0f, 0.01f);
    CHECK_NEAR(mm40t_chip_clamp_freq(537.5f, 512.5f), 525.0f, 0.01f);

    /* Global 550 MHz (> 525) -> upper bound is global (550), lower is 400 */
    mm40t_chip_freq_bounds(550.0f, &lo, &hi);
    CHECK_NEAR(lo, 400.0f, 0.01f);
    CHECK_NEAR(hi, 550.0f, 0.01f);
    CHECK_NEAR(mm40t_chip_clamp_freq(575.0f, 550.0f), 550.0f, 0.01f);
    CHECK_NEAR(mm40t_chip_clamp_freq(550.0f, 550.0f), 550.0f, 0.01f);

    /* Global 300 MHz -> lower bound floored at ABS_MIN (200 MHz), upper 325 MHz */
    mm40t_chip_freq_bounds(300.0f, &lo, &hi);
    CHECK_NEAR(lo, 200.0f, 0.01f);
    CHECK_NEAR(hi, 325.0f, 0.01f);

    /* Stepping -1 and +1 */
    CHECK_NEAR(mm40t_chip_step_freq(500.0f, -1, 500.0f), 493.75f, 0.01f);
    CHECK_NEAR(mm40t_chip_step_freq(500.0f, +1, 500.0f), 506.25f, 0.01f);
    CHECK_NEAR(mm40t_chip_step_freq(350.0f, -1, 500.0f), 350.0f, 0.01f);  /* clamped at min */
    CHECK_NEAR(mm40t_chip_step_freq(525.0f, +1, 500.0f), 525.0f, 0.01f);  /* clamped at max */

    /* Offset step conversions */
    CHECK(mm40t_chip_freq_to_offset_steps(487.5f, 500.0f) == -2);
    CHECK(mm40t_chip_freq_to_offset_steps(525.0f, 500.0f) == 4);
    CHECK(mm40t_chip_freq_to_offset_steps(350.0f, 500.0f) == -24);
    CHECK_NEAR(mm40t_chip_offset_steps_to_freq(-2, 500.0f), 487.5f, 0.01f);
    CHECK_NEAR(mm40t_chip_offset_steps_to_freq(4, 512.5f), 525.0f, 0.01f); /* soft cap enforced */
}

static void feed_constant(mm40t_chips_stats_t *st, int secs, const float *err_pcts)
{
    float tot[MM40T_CHIPS_MAX];
    float err[MM40T_CHIPS_MAX];
    for (uint8_t i = 0; i < st->chip_count; i++) {
        tot[i] = 1000.0f;
        err[i] = 1000.0f * (err_pcts[i] / 100.0f);
    }
    for (int s = 0; s < secs; s++) {
        mm40t_chips_stats_sample(st, tot, err, st->chip_count);
    }
}

static void test_rolling_stats(void)
{
    mm40t_chips_stats_t st;
    mm40t_chips_stats_init(&st, 30);

    float errs[MM40T_CHIPS_MAX];
    memset(errs, 0, sizeof(errs));
    errs[0] = 10.0f;
    errs[1] = 2.0f;
    /* Feed 2 minutes at 10% on chip 0, then 1 minute at 4% on chip 0 */
    feed_constant(&st, 120, errs);
    errs[0] = 4.0f;
    feed_constant(&st, 60, errs);

    mm40t_chip_snapshot_t snap;
    mm40t_chips_stats_snapshot(&st, 0, &snap);
    CHECK_NEAR(snap.err_1m_pct, 4.0f, 0.05f);
    /* 10m window has 2 min @ 10% + 1 min @ 4% = 24 / 3 = 8.0% */
    CHECK_NEAR(snap.err_10m_pct, 8.0f, 0.05f);
    CHECK_NEAR(snap.hash_share_pct, 100.0f / 30.0f, 0.05f);

    /* Nonces share */
    for (int k = 0; k < 3; k++) mm40t_chips_stats_add_nonce(&st, 0);
    mm40t_chips_stats_add_nonce(&st, 1);
    mm40t_chips_stats_snapshot(&st, 0, &snap);
    CHECK(snap.nonces == 3);
    CHECK_NEAR(snap.nonce_share_pct, 75.0f, 0.05f);
}

static void test_suggest_state_machine(void)
{
    mm40t_chips_stats_t st;
    mm40t_chips_stats_init(&st, 30);

    float errs[MM40T_CHIPS_MAX];
    memset(errs, 0, sizeof(errs));
    errs[10] = 15.0f; /* worst */
    errs[17] = 8.0f;  /* second worst */
    errs[5]  = 1.5f;  /* below 2% threshold -> must be skipped */
    feed_constant(&st, 60, errs);

    int8_t offs[MM40T_CHIPS_MAX];
    memset(offs, 0, sizeof(offs));
    mm40t_suggest_t sg;
    mm40t_suggest_init(&sg, 30);

    /* Never auto-starts */
    mm40t_suggest_action_t acts[2];
    CHECK(mm40t_suggest_tick(&sg, 100, 500.0f, offs, &st, acts) == 0);
    CHECK(sg.state == MM40T_SUGGEST_IDLE);

    /* User starts suggest_run -> picks chip 10 first */
    mm40t_suggest_action_t act;
    CHECK(mm40t_suggest_start(&sg, 100, 500.0f, offs, &st, &act));
    CHECK(sg.state == MM40T_SUGGEST_TRIAL);
    CHECK(act.kind == MM40T_SUGGEST_ACT_APPLY_CHIP);
    CHECK(act.chip == 10);
    CHECK(act.offset_steps == -1);
    CHECK(offs[10] == -1);

    /* Before 60s elapsed -> no action */
    CHECK(mm40t_suggest_tick(&sg, 159, 500.0f, offs, &st, acts) == 0);

    /* Simulate chip 10 improving from 15% down to 9% over 60s */
    errs[10] = 9.0f;
    feed_constant(&st, 60, errs);
    uint8_t na = mm40t_suggest_tick(&sg, 160, 500.0f, offs, &st, acts);
    CHECK(na == 2); /* SAVE_ONLY for chip 10 + APPLY_CHIP for next candidate chip 17 */
    CHECK(acts[0].kind == MM40T_SUGGEST_ACT_SAVE_ONLY);
    CHECK(acts[0].save_nvs == true);
    CHECK(offs[10] == -1); /* kept */
    CHECK(sg.chips_kept == 1);
    CHECK(sg.chips_reverted == 0);
    CHECK(acts[1].kind == MM40T_SUGGEST_ACT_APPLY_CHIP);
    CHECK(acts[1].chip == 17);
    CHECK(offs[17] == -1);

    /* Simulate chip 17 NOT improving (stays at 7.9%) -> must revert, then DONE (chip 5 is <2%) */
    errs[17] = 7.9f;
    feed_constant(&st, 60, errs);
    na = mm40t_suggest_tick(&sg, 220, 500.0f, offs, &st, acts);
    CHECK(na == 1); /* revert chip 17, no next candidate */
    CHECK(acts[0].kind == MM40T_SUGGEST_ACT_APPLY_CHIP);
    CHECK(acts[0].chip == 17);
    CHECK(acts[0].offset_steps == 0);
    CHECK(offs[17] == 0); /* reverted */
    CHECK(sg.chips_reverted == 1);
    CHECK(sg.state == MM40T_SUGGEST_DONE);
    CHECK(strcmp(sg.done_reason, "no_candidates") == 0);

    /* Test suggest_stop reverts active trial */
    memset(offs, 0, sizeof(offs));
    CHECK(mm40t_suggest_start(&sg, 300, 500.0f, offs, &st, &act));
    uint8_t active = act.chip;
    CHECK(offs[active] == -1);
    CHECK(mm40t_suggest_stop(&sg, offs, &act));
    CHECK(offs[active] == 0);
    CHECK(sg.state == MM40T_SUGGEST_STOPPED);

    /* Test 10-chip cap */
    mm40t_chips_stats_reset(&st);
    for (int i = 0; i < 15; i++) errs[i] = 5.0f + (float)i * 0.5f;
    for (int i = 15; i < 30; i++) errs[i] = 0.0f;
    feed_constant(&st, 60, errs);
    memset(offs, 0, sizeof(offs));
    CHECK(mm40t_suggest_start(&sg, 1000, 500.0f, offs, &st, &act));
    uint32_t t = 1000;
    for (int k = 0; k < 10; k++) {
        t += 60;
        mm40t_suggest_tick(&sg, t, 500.0f, offs, &st, acts);
    }
    CHECK(sg.chips_tried == MM40T_SUGGEST_MAX_CHIPS);
    CHECK(sg.state == MM40T_SUGGEST_DONE);
    CHECK(strcmp(sg.done_reason, "chip_cap") == 0);

    /* Test 15-minute (900s) time cap */
    memset(offs, 0, sizeof(offs));
    CHECK(mm40t_suggest_start(&sg, 2000, 500.0f, offs, &st, &act));
    mm40t_suggest_tick(&sg, 2905, 500.0f, offs, &st, acts);
    CHECK(sg.state == MM40T_SUGGEST_DONE);
    CHECK(strcmp(sg.done_reason, "time_cap") == 0);
}

static void test_nvs_encoding(void)
{
    int8_t in[MM40T_CHIPS_MAX];
    int8_t out[MM40T_CHIPS_MAX];
    for (uint8_t i = 0; i < MM40T_CHIPS_MAX; i++) {
        in[i] = (int8_t)((i % 2 == 0) ? -((int)i % 10) : ((int)i % 5));
    }
    in[29] = -24;
    in[28] = 4;

    uint8_t blob[MM40T_CHIPS_NVS_BLOB_LEN];
    size_t len = mm40t_chips_encode_nvs(in, MM40T_CHIPS_MAX, blob, sizeof(blob));
    CHECK(len == MM40T_CHIPS_NVS_BLOB_LEN);

    uint8_t cnt = 0;
    memset(out, 0, sizeof(out));
    CHECK(mm40t_chips_decode_nvs(blob, len, out, MM40T_CHIPS_MAX, &cnt));
    CHECK(cnt == MM40T_CHIPS_MAX);
    CHECK(memcmp(in, out, MM40T_CHIPS_MAX) == 0);

    /* Corrupt CRC */
    blob[10] ^= 0x01;
    CHECK(!mm40t_chips_decode_nvs(blob, len, out, MM40T_CHIPS_MAX, &cnt));
    blob[10] ^= 0x01;

    /* Bad magic */
    blob[0] = 'X';
    CHECK(!mm40t_chips_decode_nvs(blob, len, out, MM40T_CHIPS_MAX, &cnt));
    blob[0] = 'C';

    /* Bad version */
    blob[2] = 99;
    CHECK(!mm40t_chips_decode_nvs(blob, len, out, MM40T_CHIPS_MAX, &cnt));

    /* Truncated buffer */
    CHECK(!mm40t_chips_decode_nvs(blob, 10, out, MM40T_CHIPS_MAX, &cnt));

    /* All-zero helper */
    memset(out, 0, sizeof(out));
    CHECK(!mm40t_chips_any_nonzero(out, MM40T_CHIPS_MAX));
    out[10] = -1;
    CHECK(mm40t_chips_any_nonzero(out, MM40T_CHIPS_MAX));
}

static void test_fallback_logic(void)
{
    mm40t_chips_fallback_t fb;
    mm40t_chips_fb_init(&fb);

    /* Boot 1: abnormal while armed -> abnormal_boots=1, still allowed */
    mm40t_chips_fb_on_apply(&fb, true);
    CHECK(fb.armed == 1);
    mm40t_chips_fb_on_boot(&fb, true, 6 /* WDT */);
    CHECK(fb.abnormal_boots == 1);
    CHECK(fb.fallback_disabled == 0);

    /* Boot 2: abnormal while armed -> abnormal_boots=2, still allowed (>2 required) */
    mm40t_chips_fb_on_apply(&fb, true);
    mm40t_chips_fb_on_boot(&fb, true, 4 /* PANIC */);
    CHECK(fb.abnormal_boots == 2);
    CHECK(fb.fallback_disabled == 0);

    /* Boot 3: abnormal while armed -> abnormal_boots=3 (>2) => fallback_disabled=1! */
    mm40t_chips_fb_on_apply(&fb, true);
    mm40t_chips_fb_on_boot(&fb, true, 5 /* INT_WDT */);
    CHECK(fb.abnormal_boots == 3);
    CHECK(fb.fallback_disabled == 1);
    CHECK(fb.armed == 0);

    /* Encode/decode round-trip */
    uint8_t blob[MM40T_CHIPS_FB_BLOB_LEN];
    CHECK(mm40t_chips_fb_encode(&fb, blob, sizeof(blob)) == MM40T_CHIPS_FB_BLOB_LEN);
    mm40t_chips_fallback_t fb2;
    CHECK(mm40t_chips_fb_decode(blob, sizeof(blob), &fb2));
    CHECK(fb2.abnormal_boots == 3 && fb2.fallback_disabled == 1 && fb2.last_reset_reason == 5);
    blob[2] ^= 0xFF;
    CHECK(!mm40t_chips_fb_decode(blob, sizeof(blob), &fb2));

    /* Manual clear resets fallback */
    mm40t_chips_fb_clear(&fb);
    CHECK(fb.fallback_disabled == 0 && fb.abnormal_boots == 0 && fb.armed == 0);

    /* 5-minute stable run disarms and clears abnormal count */
    mm40t_chips_fb_on_apply(&fb, true);
    mm40t_chips_fb_on_boot(&fb, true, 6);
    mm40t_chips_fb_on_apply(&fb, true);
    mm40t_chips_fb_on_stable(&fb);
    CHECK(fb.armed == 0 && fb.abnormal_boots == 0 && fb.fallback_disabled == 0);

    /* Clean reboot while armed resets abnormal count */
    mm40t_chips_fb_on_apply(&fb, true);
    mm40t_chips_fb_on_boot(&fb, true, 6);
    CHECK(fb.abnormal_boots == 1);
    mm40t_chips_fb_on_apply(&fb, true);
    mm40t_chips_fb_on_boot(&fb, false, 1 /* POWERON */);
    CHECK(fb.abnormal_boots == 0 && fb.armed == 0 && fb.fallback_disabled == 0);
}

int main(void)
{
    test_clamp_and_step();
    test_rolling_stats();
    test_suggest_state_machine();
    test_nvs_encoding();
    test_fallback_logic();
    printf("test_mm40t_chips: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
