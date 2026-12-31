// Host unit tests for Magic Miner 40T BM1370 per-chip die temperature core.
#include "mm40t_die_temp_core.h"
static int g_checks = 0, g_failed = 0;
#define CHECK(cond) do { g_checks++; if (!(cond)) { g_failed++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#include <math.h>
#include <stdio.h>
#include <string.h>

static uint32_t make_raw_a(uint16_t dv0, bool ready)
{
    return (ready ? MM40T_DIE_DATA_READY_BIT : 0u) | (uint32_t)(dv0 & 0x7FFFu);
}

static uint32_t make_raw_b(uint16_t dv1, bool ready)
{
    return (ready ? MM40T_DIE_DATA_READY_BIT : 0u) | ((uint32_t)(dv1 & 0x7FFFu) << 16);
}

static void test_sequence_steps(void)
{
    CHECK(mm40t_die_seq_len(21) == 134);
    size_t writes = 0, reads = 0, reads_a = 0, reads_b = 0;
    mm40t_die_step_t st;
    for (size_t i = 0; mm40t_die_seq_step(i, 21, &st); i++) {
        if (st.kind == MM40T_DIE_STEP_WRITE) {
            writes++;
        } else {
            CHECK(st.kind == MM40T_DIE_STEP_READ);
            CHECK(st.reg_addr == MM40T_DIE_REG_ADC_DATAOUT);
            reads++;
            if (st.series == 0) reads_a++;
            else if (st.series == 1) reads_b++;
            else CHECK(0);
        }
        /* Check key boundary steps */
        if (i == 0) {
            CHECK(st.reg_addr == 0xB8 && st.value == 0x238C000Du && st.delay_ms == 0);
        } else if (i == 2) {
            CHECK(st.reg_addr == 0xBB && st.value == 0x03340E80u && st.delay_ms == 20);
        } else if (i == 3) {
            CHECK(st.reg_addr == 0xB8 && st.value == 0x23AC000Du && st.delay_ms == 0);
        } else if (i == 4) {
            CHECK(st.reg_addr == 0xB9 && st.value == 0x3F4141AFu && st.delay_ms == 60);
        } else if (i == 5) {
            CHECK(st.kind == MM40T_DIE_STEP_READ && st.series == 0 && st.sample_idx == 0);
        } else if (i == 66) {
            CHECK(st.reg_addr == 0xB8 && st.value == 0x238CE00Du && st.delay_ms == 0);
        } else if (i == 69) {
            CHECK(st.reg_addr == 0xBB && st.value == 0x03340E80u && st.delay_ms == 20);
        } else if (i == 70) {
            CHECK(st.reg_addr == 0xB8 && st.value == 0x23ACE00Du && st.delay_ms == 0);
        } else if (i == 133) {
            CHECK(st.kind == MM40T_DIE_STEP_WRITE && st.reg_addr == 0xB9 && st.value == 0x00004480u);
        }
    }
    CHECK(writes == 92);
    CHECK(reads == 42);
    CHECK(reads_a == 21);
    CHECK(reads_b == 21);
    CHECK(!mm40t_die_seq_step(134, 21, &st));
}

static void test_decode_valid_and_discard_first(void)
{
    uint32_t raw_a[21], raw_b[21];
    /* Put bogus unready garbage in index 0: must be discarded */
    raw_a[0] = 0x00000000u;
    raw_b[0] = 0x00000000u;
    /* Target ~61.5 C: code = (61.5 + 769.25) / 0.0309 = 26885 */
    const uint16_t code_expected = 26885;
    const uint16_t dv0 = code_expected;
    const uint16_t dv1 = (uint16_t)(0x8000u - code_expected); /* 5883 */
    for (int i = 1; i < 21; i++) {
        raw_a[i] = make_raw_a(dv0, true);
        raw_b[i] = make_raw_b(dv1, true);
    }
    mm40t_die_decode_t dec;
    mm40t_die_decode(raw_a, raw_b, 21, false, &dec);
    CHECK(dec.valid);
    CHECK(dec.status == MM40T_DIE_ST_OK);
    CHECK(dec.used_count == 20);
    CHECK(dec.ready_a == 20 && dec.ready_b == 20);
    CHECK(dec.dv0_mean == dv0 && dec.dv1_mean == dv1);
    CHECK(dec.code == (int32_t)code_expected);
    CHECK(fabsf(dec.temp_c - 61.5f) < 0.05f);
    CHECK(dec.raw_a == raw_a[20] && dec.raw_b == raw_b[20]);
}

static void test_decode_bit_validation_and_errors(void)
{
    uint32_t raw_a[21], raw_b[21];
    for (int i = 0; i < 21; i++) {
        raw_a[i] = make_raw_a(26885, true);
        raw_b[i] = make_raw_b(5883, true);
    }

    /* Missing bit 31 on a single used sample -> not_ready */
    raw_a[10] = make_raw_a(26885, false);
    mm40t_die_decode_t dec;
    mm40t_die_decode(raw_a, raw_b, 21, false, &dec);
    CHECK(!dec.valid);
    CHECK(dec.status == MM40T_DIE_ST_NOT_READY);
    CHECK(dec.ready_a == 19 && dec.ready_b == 20);
    CHECK(dec.code == 26885); /* raw/code still preserved for diagnostics */

    /* Restore bit 31, test timeout flag */
    raw_a[10] = make_raw_a(26885, true);
    mm40t_die_decode(raw_a, raw_b, 21, true, &dec);
    CHECK(!dec.valid);
    CHECK(dec.status == MM40T_DIE_ST_TIMEOUT);

    /* Out of range (too cold: code = 16334 -> -264.5 C) */
    for (int i = 0; i < 21; i++) {
        raw_a[i] = make_raw_a(8000, true);
        raw_b[i] = make_raw_b(8100, true);
    }
    mm40t_die_decode(raw_a, raw_b, 21, false, &dec);
    CHECK(!dec.valid);
    CHECK(dec.status == MM40T_DIE_ST_OUT_OF_RANGE);
    CHECK(dec.code == 16334);
}

static void test_scheduler_round_robin(void)
{
    mm40t_die_sched_t s;
    mm40t_die_sched_init(&s, 30, 8, 21, 500);
    CHECK(s.enabled == true);
    CHECK(s.safety_use == false);
    CHECK(s.chips[0].chip_addr == 0x00);
    CHECK(s.chips[29].chip_addr == 29 * 8);

    uint64_t t = 1000;
    for (int i = 0; i < 30; i++) {
        uint8_t chip = 99, addr = 99;
        CHECK(mm40t_die_sched_next(&s, t, &chip, &addr));
        CHECK(chip == i);
        CHECK(addr == (uint8_t)(i * 8));

        mm40t_die_decode_t dec;
        memset(&dec, 0, sizeof(dec));
        dec.valid      = (i != 7); /* simulate chip 7 timeout */
        dec.status     = (i != 7) ? MM40T_DIE_ST_OK : MM40T_DIE_ST_TIMEOUT;
        dec.temp_c     = (i != 7) ? (50.0f + (float)i * 0.5f) : 0.0f;
        dec.code       = 26500 + i * 16;
        dec.raw_a      = 0x80006784u + (uint32_t)i;
        dec.raw_b      = 0x80001800u;
        dec.used_count = 20;
        dec.ready_a    = 20;
        dec.ready_b    = 20;

        t += 2560; /* ~2.56 s per chip */
        mm40t_die_sched_record(&s, chip, &dec, t);

        /* Must respect 500 ms inter-chip gap */
        CHECK(!mm40t_die_sched_next(&s, t + 499, &chip, &addr));
        t += 500;
    }

    CHECK(s.cycle_count == 1);
    CHECK(s.next_chip == 0);

    mm40t_die_summary_t sum;
    mm40t_die_sched_summary(&s, &sum);
    CHECK(sum.total_chips == 30);
    CHECK(sum.valid_count == 29);
    CHECK(sum.hottest_chip == 29);
    CHECK(fabsf(sum.hottest_c - 64.5f) < 0.01f);
    CHECK(sum.coolest_chip == 0);
    CHECK(fabsf(sum.coolest_c - 50.0f) < 0.01f);

    /* Disable -> clears valid flags, refuses next poll, safety_use stays false */
    mm40t_die_sched_set_enabled(&s, false);
    CHECK(!s.enabled && !s.safety_use);
    uint8_t c2 = 0, a2 = 0;
    CHECK(!mm40t_die_sched_next(&s, t + 10000, &c2, &a2));
    mm40t_die_sched_summary(&s, &sum);
    CHECK(sum.valid_count == 0 && sum.hottest_chip == -1);

    /* Re-enable -> polls again immediately, safety_use still false */
    mm40t_die_sched_set_enabled(&s, true);
    CHECK(s.enabled && !s.safety_use);
    CHECK(mm40t_die_sched_next(&s, t + 10000, &c2, &a2));
    CHECK(c2 == 0);
}


static void test_variants_40t8(void)
{
    mm40t_die_step_t a, b;
    /* legacy variant is byte-for-byte the 40t.7 sequence */
    CHECK(mm40t_die_seq_len_variant(21, MM40T_DIE_VAR_LEGACY) == 134);
    for (size_t i = 0; i < 134; i++) {
        CHECK(mm40t_die_seq_step(i, 21, &a));
        CHECK(mm40t_die_seq_step_variant(i, 21, MM40T_DIE_VAR_LEGACY, &b));
        CHECK(a.kind == b.kind && a.reg_addr == b.reg_addr && a.value == b.value && a.delay_ms == b.delay_ms);
    }
    /* broadcast uses the same steps as legacy */
    CHECK(mm40t_die_seq_len_variant(21, MM40T_DIE_VAR_BROADCAST) == 134);
    CHECK(mm40t_die_variant_broadcast(MM40T_DIE_VAR_BROADCAST));
    CHECK(!mm40t_die_variant_broadcast(MM40T_DIE_VAR_LEGACY));

    /* long_settle: phase-B setup settle 250 ms, phase-B conversion delay 150 ms, phase A unchanged */
    CHECK(mm40t_die_seq_len_variant(21, MM40T_DIE_VAR_LONG_SETTLE) == 134);
    CHECK(mm40t_die_seq_step_variant(4, 21, MM40T_DIE_VAR_LONG_SETTLE, &b) && b.delay_ms == 60);
    CHECK(mm40t_die_seq_step_variant(69, 21, MM40T_DIE_VAR_LONG_SETTLE, &b) && b.reg_addr == 0xBB && b.delay_ms == 250);
    CHECK(mm40t_die_seq_step_variant(71, 21, MM40T_DIE_VAR_LONG_SETTLE, &b) && b.reg_addr == 0xB9 && b.delay_ms == 150);

    /* rearm: one extra start-clear write before each of 21 phase-B conversions */
    CHECK(mm40t_die_seq_len_variant(21, MM40T_DIE_VAR_REARM) == 155);
    CHECK(mm40t_die_seq_step_variant(70, 21, MM40T_DIE_VAR_REARM, &b) && b.reg_addr == 0xB8 && b.value == 0x238CE00Du);
    CHECK(mm40t_die_seq_step_variant(71, 21, MM40T_DIE_VAR_REARM, &b) && b.reg_addr == 0xB8 && b.value == 0x23ACE00Du);
    CHECK(mm40t_die_seq_step_variant(154, 21, MM40T_DIE_VAR_REARM, &b) && b.reg_addr == 0xB9 && b.value == 0x00004480u);
    CHECK(!mm40t_die_seq_step_variant(155, 21, MM40T_DIE_VAR_REARM, &b));

    /* stock: 2 conversions per phase, 100 ms, restore at the end */
    CHECK(mm40t_die_seq_len_variant(21, MM40T_DIE_VAR_STOCK) == 20);
    CHECK(mm40t_die_variant_conversions(MM40T_DIE_VAR_STOCK, 21) == 2);
    CHECK(mm40t_die_variant_conversions(MM40T_DIE_VAR_LEGACY, 21) == 21);
    size_t reads = 0, writes_restore = 0;
    for (size_t i = 0; mm40t_die_seq_step_variant(i, 21, MM40T_DIE_VAR_STOCK, &b); i++) {
        if (b.kind == MM40T_DIE_STEP_READ) reads++;
        if (b.kind == MM40T_DIE_STEP_WRITE && b.reg_addr == 0xB9 && b.value == 0x3F4141AFu) CHECK(b.delay_ms == 100);
        if (b.kind == MM40T_DIE_STEP_WRITE && b.value == 0x00004480u && b.reg_addr == 0xB9) writes_restore++;
    }
    CHECK(reads == 4);
    CHECK(writes_restore == 1);

    /* checkpoints: legacy marks 6 readback points (40t.9 adds afterBFirst) */
    int ck = 0;
    for (size_t i = 0; mm40t_die_seq_step_variant(i, 21, MM40T_DIE_VAR_LEGACY, &b); i++) {
        if (b.checkpoint != MM40T_DIE_CKPT_NONE) ck++;
    }
    CHECK(ck == 6);

    /* parsing */
    mm40t_die_variant_t v; bool all = false;
    CHECK(mm40t_die_variant_parse("all", &v, &all) && all);
    CHECK(mm40t_die_variant_parse("stock", &v, &all) && !all && v == MM40T_DIE_VAR_STOCK);
    CHECK(mm40t_die_variant_parse("broadcast", &v, &all) && v == MM40T_DIE_VAR_BROADCAST);
    CHECK(!mm40t_die_variant_parse("bogus", &v, &all));
    CHECK((MM40T_DIE_ALL_MASK & (1u << MM40T_DIE_VAR_BROADCAST)) == 0);
    CHECK((MM40T_DIE_ALL_MASK & (1u << MM40T_DIE_VAR_STOCK)) == 0); /* 40t.9: stock no longer in all */

    /* stock decode keeps sample 0 */
    uint32_t ra[2] = { 0x80000000u | 27000u | (6000u << 16), 0x80000000u | 28000u | (6000u << 16) };
    uint32_t rb[2] = { 0x80000000u | 1000u | (5000u << 16), 0x80000000u | 1000u | (7000u << 16) };
    mm40t_die_decode_t d;
    mm40t_die_decode_ex(ra, rb, 2, false, false, &d);
    CHECK(d.used_count == 2 && d.dv0_mean == 27500 && d.dv1_mean == 6000);
    mm40t_die_decode_ex(ra, rb, 2, false, true, &d);
    CHECK(d.used_count == 1 && d.dv0_mean == 28000 && d.dv1_mean == 7000);
}


static void test_variants_40t9(void)
{
    mm40t_die_step_t b;
    /* b_keep_a: phase-B samples write B9 = 0x3F0141AF; phase A unchanged */
    CHECK(mm40t_die_seq_len_variant(21, MM40T_DIE_VAR_B_KEEP_A) == 134);
    CHECK(mm40t_die_seq_step_variant(4, 21, MM40T_DIE_VAR_B_KEEP_A, &b) && b.reg_addr == 0xB9 && b.value == 0x3F4141AFu);
    CHECK(mm40t_die_seq_step_variant(67, 21, MM40T_DIE_VAR_B_KEEP_A, &b) && b.reg_addr == 0xB9 && b.value == 0x3F0141AFu);
    CHECK(mm40t_die_seq_step_variant(71, 21, MM40T_DIE_VAR_B_KEEP_A, &b) && b.reg_addr == 0xB9 && b.value == 0x3F0141AFu);
    CHECK(mm40t_die_seq_step_variant(70, 21, MM40T_DIE_VAR_B_KEEP_A, &b) && b.reg_addr == 0xB8 && b.value == 0x23ACE00Du);
    CHECK(mm40t_die_seq_step_variant(133, 21, MM40T_DIE_VAR_B_KEEP_A, &b) && b.reg_addr == 0xB9 && b.value == 0x00004480u);

    /* b_keep_b: B8 = 0x238CE00D rewritten before each phase-B start, B9 = 0x3F4141AF */
    CHECK(mm40t_die_seq_len_variant(21, MM40T_DIE_VAR_B_KEEP_B) == 155);
    CHECK(mm40t_die_seq_step_variant(70, 21, MM40T_DIE_VAR_B_KEEP_B, &b) && b.reg_addr == 0xB8 && b.value == 0x238CE00Du);
    CHECK(mm40t_die_seq_step_variant(71, 21, MM40T_DIE_VAR_B_KEEP_B, &b) && b.reg_addr == 0xB8 && b.value == 0x23ACE00Du);
    CHECK(mm40t_die_seq_step_variant(72, 21, MM40T_DIE_VAR_B_KEEP_B, &b) && b.reg_addr == 0xB9 && b.value == 0x3F4141AFu);
    CHECK(mm40t_die_seq_step_variant(73, 21, MM40T_DIE_VAR_B_KEEP_B, &b) && b.kind == MM40T_DIE_STEP_READ && b.series == 1 && b.sample_idx == 0);
    CHECK(b.checkpoint == MM40T_DIE_CKPT_AFTER_B_FIRST);
    CHECK(mm40t_die_seq_step_variant(154, 21, MM40T_DIE_VAR_B_KEEP_B, &b) && b.value == 0x00004480u && b.checkpoint == MM40T_DIE_CKPT_AFTER_RESTORE);

    /* b_nob9: phase-B samples are B8 start (60 ms) then read, no B9 write */
    CHECK(mm40t_die_seq_len_variant(21, MM40T_DIE_VAR_B_NOB9) == 113);
    CHECK(mm40t_die_seq_step_variant(70, 21, MM40T_DIE_VAR_B_NOB9, &b) && b.reg_addr == 0xB8 && b.value == 0x23ACE00Du && b.delay_ms == 60);
    CHECK(mm40t_die_seq_step_variant(71, 21, MM40T_DIE_VAR_B_NOB9, &b) && b.kind == MM40T_DIE_STEP_READ && b.series == 1 && b.checkpoint == MM40T_DIE_CKPT_AFTER_B_FIRST);
    CHECK(mm40t_die_seq_step_variant(72, 21, MM40T_DIE_VAR_B_NOB9, &b) && b.reg_addr == 0xB8 && b.value == 0x23ACE00Du);
    size_t b9_writes = 0;
    for (size_t i = 70; mm40t_die_seq_step_variant(i, 21, MM40T_DIE_VAR_B_NOB9, &b); i++) {
        if (b.kind == MM40T_DIE_STEP_WRITE && b.reg_addr == 0xB9 && b.value != 0x00004480u) b9_writes++;
    }
    CHECK(b9_writes == 0);
    CHECK(mm40t_die_seq_step_variant(112, 21, MM40T_DIE_VAR_B_NOB9, &b) && b.value == 0x00004480u);

    /* stock_d: 3 conversions per phase, 100 ms, first discarded */
    CHECK(mm40t_die_seq_len_variant(21, MM40T_DIE_VAR_STOCK_D) == 26);
    CHECK(mm40t_die_variant_conversions(MM40T_DIE_VAR_STOCK_D, 21) == 3);
    CHECK(mm40t_die_variant_discard_first(MM40T_DIE_VAR_STOCK_D));
    CHECK(!mm40t_die_variant_discard_first(MM40T_DIE_VAR_STOCK));
    CHECK(mm40t_die_seq_step_variant(4, 21, MM40T_DIE_VAR_STOCK_D, &b) && b.delay_ms == 100);

    /* legacy still marks afterBFirst on the first phase-B read */
    CHECK(mm40t_die_seq_step_variant(72, 21, MM40T_DIE_VAR_LEGACY, &b) && b.kind == MM40T_DIE_STEP_READ && b.series == 1 && b.sample_idx == 0);
    CHECK(b.checkpoint == MM40T_DIE_CKPT_AFTER_B_FIRST);

    /* "all" = legacy + new variants only */
    CHECK(MM40T_DIE_ALL_MASK == ((1u << MM40T_DIE_VAR_LEGACY) | (1u << MM40T_DIE_VAR_B_KEEP_A) | (1u << MM40T_DIE_VAR_B_KEEP_B) | (1u << MM40T_DIE_VAR_B_NOB9) | (1u << MM40T_DIE_VAR_STOCK_D)));
    mm40t_die_variant_t v; bool all = false;
    CHECK(mm40t_die_variant_parse("b_keep_a", &v, &all) && v == MM40T_DIE_VAR_B_KEEP_A);
    CHECK(mm40t_die_variant_parse("b_keep_b", &v, &all) && v == MM40T_DIE_VAR_B_KEEP_B);
    CHECK(mm40t_die_variant_parse("b_nob9", &v, &all) && v == MM40T_DIE_VAR_B_NOB9);
    CHECK(mm40t_die_variant_parse("stock_d", &v, &all) && v == MM40T_DIE_VAR_STOCK_D);
    CHECK(mm40t_die_variant_parse("rearm", &v, &all) && v == MM40T_DIE_VAR_REARM);
    CHECK(strcmp(mm40t_die_ckpt_str(MM40T_DIE_CKPT_AFTER_B_FIRST), "afterBFirst") == 0);
}

int main(void)
{
    test_sequence_steps();
    test_decode_valid_and_discard_first();
    test_decode_bit_validation_and_errors();
    test_scheduler_round_robin();
    test_variants_40t8();
    test_variants_40t9();
    printf("mm40t_die_temp: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
