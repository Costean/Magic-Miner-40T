// Host tests: Magic Miner 40T clamps, profiles, YeeGo PSU frames, safety supervisor, ramp.
#include "check.h"
#include <cmath>
#include <cstring>
extern "C" {
#include "mm40t_core.h"
#include "mm40t_lcd_text.h"
#include "mm40t_lcd_blockstate.h"
#include "mm40t_lcd_guard.h"
}

TEST(profiles_match_stock) {
    auto *p = mm40t_profile_info(MM40T_PROFILE_POWER_SAVING);
    CHECK(p && p->freq_mhz == 500.0f && p->volt_mv == 11000 && p->temp_target == 65);
    p = mm40t_profile_info(MM40T_PROFILE_BALANCED);
    CHECK(p && p->freq_mhz == 600.0f && p->volt_mv == 11500 && p->temp_target == 65);
    p = mm40t_profile_info(MM40T_PROFILE_PERFORMANCE);
    CHECK(p && p->freq_mhz == 675.0f && p->volt_mv == 11500 && p->temp_target == 65);
    CHECK(mm40t_profile_info(MM40T_PROFILE_CUSTOM) == nullptr);
    CHECK_EQ(mm40t_profile_match(500, 11000), MM40T_PROFILE_POWER_SAVING);
    CHECK_EQ(mm40t_profile_match(675, 11500), MM40T_PROFILE_PERFORMANCE);
    CHECK_EQ(mm40t_profile_match(512.5f, 11000), MM40T_PROFILE_CUSTOM);
    CHECK_EQ(mm40t_profile_from_key("balanced"), 1);
    CHECK_EQ(mm40t_profile_from_key("custom"), 3);
    CHECK_EQ(mm40t_profile_from_key("turbo"), -1);
    // every profile is inside the hard clamp
    for (int i = 0; i < 3; i++) {
        auto *q = mm40t_profile_info((mm40t_profile_t)i);
        CHECK_EQ(mm40t_validate_freq(q->freq_mhz), MM40T_OK);
        CHECK_EQ(mm40t_validate_volt(q->volt_mv), MM40T_OK);
        CHECK_EQ(mm40t_validate_temp_target(q->temp_target), MM40T_OK);
    }
}

TEST(validation_rejects_outside_clamp) {
    CHECK_EQ(mm40t_validate_freq(675.0f), MM40T_OK);
    CHECK_EQ(mm40t_validate_freq(681.25f), MM40T_OK);          // 40t.15: Custom may go above the 675 MHz Performance preset
    CHECK_EQ(mm40t_validate_freq(700.0f), MM40T_OK);
    CHECK_EQ(mm40t_validate_freq(850.0f), MM40T_OK);           // new Custom ceiling
    CHECK_EQ(mm40t_validate_freq(851.0f), MM40T_ERR_FREQ_HIGH);
    CHECK_EQ(mm40t_validate_freq(856.25f), MM40T_ERR_FREQ_HIGH);
    CHECK(strstr(mm40t_err_string(MM40T_ERR_FREQ_HIGH), "850") != NULL);
    CHECK_EQ(mm40t_validate_freq(393.75f), MM40T_ERR_FREQ_LOW);
    CHECK_EQ(mm40t_validate_freq(506.25f), MM40T_OK);
    CHECK_EQ(mm40t_validate_freq(510.0f), MM40T_ERR_FREQ_GRID);
    CHECK_EQ(mm40t_validate_freq(NAN), MM40T_ERR_FREQ_GRID);
    CHECK_EQ(mm40t_validate_volt(11500), MM40T_OK);
    CHECK_EQ(mm40t_validate_volt(11501), MM40T_OK);             // 40t.16: Custom may go above the 11,500 mV stock presets
    CHECK_EQ(mm40t_validate_volt(11700), MM40T_OK);             // new Custom ceiling
    CHECK_EQ(mm40t_validate_volt(11701), MM40T_ERR_VOLT_HIGH);
    CHECK_EQ(mm40t_validate_volt(11710), MM40T_ERR_VOLT_HIGH);
    CHECK(strstr(mm40t_err_string(MM40T_ERR_VOLT_HIGH), "11700") != NULL);
    CHECK_EQ(mm40t_validate_volt(14000), MM40T_ERR_VOLT_HIGH);   // stock UI max: refused here
    CHECK_EQ(mm40t_validate_volt(10499), MM40T_ERR_VOLT_LOW);
    CHECK_EQ(mm40t_validate_volt(1150), MM40T_ERR_VOLT_LOW);     // a Bitaxe per-chip value must not slip through
    CHECK_EQ(mm40t_validate_temp_target(35), MM40T_OK);
    CHECK_EQ(mm40t_validate_temp_target(73), MM40T_ERR_TEMP_RANGE);
    CHECK_EQ(mm40t_validate_fan_manual(24), MM40T_ERR_FAN_RANGE);
    CHECK_EQ(mm40t_validate_fan_manual(25), MM40T_OK);
    CHECK_EQ(mm40t_validate_hostname("MagicMiner40T"), MM40T_OK);
    CHECK_EQ(mm40t_validate_hostname("-bad"), MM40T_ERR_HOSTNAME);
    CHECK_EQ(mm40t_validate_hostname("has space"), MM40T_ERR_HOSTNAME);
    CHECK_EQ(mm40t_validate_hostname(""), MM40T_ERR_HOSTNAME);
    CHECK_EQ(mm40t_validate_hostname("abcdefghijabcdefghijabcdefghijabc"), MM40T_ERR_HOSTNAME);
}

TEST(clamps_are_defence_in_depth) {
    CHECK_EQ(mm40t_clamp_volt_mv(14000), 11700);
    CHECK_EQ(mm40t_clamp_volt_mv(65535), 11700);
    CHECK_EQ(mm40t_clamp_volt_mv(11701), 11700);
    CHECK_EQ(mm40t_clamp_volt_mv(11700), 11700);
    CHECK_EQ(mm40t_clamp_volt_mv(11600), 11600);
    CHECK_EQ(mm40t_clamp_volt_mv(0), 10500);
    CHECK(mm40t_clamp_freq(1100.0f) == 850.0f);
    CHECK(mm40t_clamp_freq(856.25f) == 850.0f);
    CHECK(mm40t_clamp_freq(850.0f) == 850.0f);
    CHECK(mm40t_clamp_freq(10.0f) == 400.0f);
    CHECK(mm40t_clamp_freq(510.0f) == 506.25f);
    CHECK(mm40t_clamp_freq(NAN) == 400.0f);
    CHECK_EQ(mm40t_clamp_fan_manual(5), 25);
    CHECK_EQ(mm40t_clamp_temp_target(90), 72);
    CHECK(std::fabs(mm40t_expected_ghs(500) - 30600.0f) < 0.5f);
}

TEST(psu_frames) {
    uint8_t f[16];
    // 11.00 V -> raw 1100 = 0x044C -> 00 AB 00 83 00 04 01 00 4C 04 CHK CD
    size_t n = psuyg_build_set_vout(11000, f, sizeof f);
    CHECK_EQ(n, 12);
    const uint8_t exp[] = {0x00, 0xAB, 0x00, 0x83, 0x00, 0x04, 0x01, 0x00, 0x4C, 0x04, 0, 0xCD};
    for (int i = 0; i < 10; i++) CHECK_EQ(f[i], exp[i]);
    CHECK_EQ(f[10], (0x83 + 4 + 1 + 0 + 0x4C + 0x04) & 0xFF);
    CHECK_EQ(f[11], 0xCD);
    // out of clamp: no frame at all
    CHECK_EQ(psuyg_build_set_vout(14000, f, sizeof f), 0);
    CHECK_EQ(psuyg_build_set_vout(11701, f, sizeof f), 0);
    // 40t.16: 11.70 V -> raw 1170 = 0x0492 -> 00 AB 00 83 00 04 01 00 92 04 CHK CD (no overflow, not refused)
    n = psuyg_build_set_vout(11700, f, sizeof f);
    CHECK_EQ(n, 12);
    const uint8_t exp117[] = {0x00, 0xAB, 0x00, 0x83, 0x00, 0x04, 0x01, 0x00, 0x92, 0x04, 0, 0xCD};
    for (int i = 0; i < 10; i++) CHECK_EQ(f[i], exp117[i]);
    CHECK_EQ(f[10], (0x83 + 4 + 1 + 0 + 0x92 + 0x04) & 0xFF);
    CHECK_EQ(f[11], 0xCD);
    n = psuyg_build_set_vout(11500, f, sizeof f);   // stock preset 11.50 V: raw 1150 = 0x047E, unchanged
    CHECK_EQ(n, 12); CHECK_EQ(f[8], 0x7E); CHECK_EQ(f[9], 0x04);
    n = psuyg_build_set_vout(11600, f, sizeof f);
    CHECK_EQ(n, 12); CHECK_EQ(f[8], 0x88); CHECK_EQ(f[9], 0x04);
    CHECK_EQ(psuyg_build_set_vout(10000, f, sizeof f), 0);
    // power on / off
    n = psuyg_build_power(true, f, sizeof f);
    CHECK_EQ(n, 10);
    CHECK_EQ(f[3], 0x85); CHECK_EQ(f[6], 0x01); CHECK_EQ(f[7], 0x01); CHECK_EQ(f[8], (0x85 + 2 + 1 + 1) & 0xFF);
    psuyg_build_power(false, f, sizeof f);
    CHECK_EQ(f[7], 0x02); CHECK_EQ(f[8], (0x85 + 2 + 1 + 2) & 0xFF);
    CHECK_EQ(psuyg_build_read_vout(f, sizeof f), 12);
    CHECK_EQ(f[3], 0x02);
    CHECK_EQ(psuyg_build_frame(0x02, f, 9, f, sizeof f), 0);     // payload too long
    CHECK_EQ(psuyg_build_frame(0x02, f, 4, f, 11), 0);           // buffer too small
    // reply parsing
    uint8_t rx[12] = {0x00, 0xAB, 0x00, 0x02, 0x00, 0x04, 0x01, 0x00, 0x4C, 0x04, 0x00, 0xCD};
    uint16_t mv = 0;
    CHECK(psuyg_parse_vout_reply(rx, sizeof rx, &mv));
    CHECK_EQ(mv, 11000);
    rx[1] = 0x00; CHECK(!psuyg_parse_vout_reply(rx, sizeof rx, &mv)); rx[1] = 0xAB;
    rx[8] = 0x61; rx[9] = 0x09;   // 24.01 V
    CHECK(!psuyg_parse_vout_reply(rx, sizeof rx, &mv));
    CHECK(!psuyg_parse_vout_reply(rx, 8, &mv));
}

/* 40t.17: the existing checks describe the steady state, after the start-up settle window */
static void start_settled(mm40t_safety_t *s) { mm40t_safety_on_started(s, 30); s->settle_left = 0; }

static mm40t_sample_t good() {
    mm40t_sample_t x{};
    x.asic_max_c = 60; x.board_c = 50; x.psu_read_ok = true; x.vout_mv = 11000; x.fan_rpm = 3000; x.fan2_rpm = 3100; x.fan_duty_pct = 40;
    return x;
}

TEST(psu_current_and_input_readout) {
    uint8_t f[16];
    CHECK_EQ(psuyg_build_read(0x87, f, sizeof f), 12); CHECK_EQ(f[3], 0x87); CHECK_EQ(f[5], 4);
    CHECK_EQ(f[10], (0x87 + 4 + 1) & 0xFF); CHECK_EQ(f[11], 0xCD);
    CHECK_EQ(psuyg_build_read(0x04, f, sizeof f), 12); CHECK_EQ(f[3], 0x04);
    uint8_t rx[12] = {0x00, 0xAB, 0x00, 0x87, 0x00, 0x04, 0x01, 0x00, 0x08, 0x11, 0x00, 0xCD};   // raw 4360 = 43.60 A
    uint32_t ma = 0;
    CHECK(psuyg_parse_iout_reply(rx, sizeof rx, &ma)); CHECK_EQ(ma, 43600);
    rx[3] = 0x02; CHECK(!psuyg_parse_iout_reply(rx, sizeof rx, &ma));   // a VOUT reply is not an IOUT reply
    rx[3] = 0x87; rx[8] = 0x30; rx[9] = 0x75;                           // 300 A is not a real reading
    CHECK(!psuyg_parse_iout_reply(rx, sizeof rx, &ma));
    uint8_t vin[12] = {0x00, 0xAB, 0x00, 0x04, 0x00, 0x04, 0x01, 0x00, 0x2A, 0x5A, 0x00, 0xCD};   // raw 23082 = 230.82 V
    uint16_t dv = 0;
    CHECK(psuyg_parse_vin_reply(vin, sizeof vin, &dv)); CHECK_EQ(dv, 2308);
    vin[8] = 0x60; vin[9] = 0x79;                                        // 311 V
    CHECK(!psuyg_parse_vin_reply(vin, sizeof vin, &dv));
}

TEST(power_calc_estimate_and_rounding) {
    CHECK(std::fabs(mm40t_psu_power_w(11000, 43600) - 479.6f) < 0.05f);   // VOUT x IOUT
    CHECK(mm40t_psu_power_w(11000, 0) == 0.0f);
    CHECK(std::fabs(mm40t_estimate_power_w(500, 11000, true) - 480.0f) < 0.01f);
    CHECK(mm40t_estimate_power_w(500, 11000, false) == 0.0f);          // board off: 0 W, not a guess
    CHECK(mm40t_estimate_power_w(675, 11500, true) > mm40t_estimate_power_w(600, 11500, true));
    CHECK(mm40t_estimate_power_w(675, 11500, true) < 900.0f);
    CHECK(mm40t_round_to(48.3729f, 0) == 48.0f);
    CHECK(std::fabs(mm40t_round_to(48.3729f, 1) - 48.4f) < 1e-4f);
    CHECK(mm40t_clamp_error_pct(100.13f) == 100.0f);
    CHECK(mm40t_clamp_error_pct(-1.0f) == 0.0f);
    CHECK(mm40t_clamp_error_pct(0.42f) == 0.42f);
}

TEST(pool_configured) {
    CHECK(!mm40t_pool_is_configured(NULL, "u"));
    CHECK(!mm40t_pool_is_configured("stratum+tcp://x:3333", ""));
    CHECK(!mm40t_pool_is_configured("", "u"));
    CHECK(!mm40t_pool_is_configured("stratum+tcp://x:3333", "replace-this-with-your-btc-address.worker"));
    CHECK(mm40t_pool_is_configured("stratum+tcp://x:3333", "bc1qexample.worker"));
}

TEST(overcurrent_trips_after_three_reads) {
    mm40t_safety_t s; mm40t_safety_init(&s, 500, 11000); s.set_mv = 11000; start_settled(&s);
    auto x = good(); x.iout_valid = true; x.iout_ma = 140000;
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);   // exactly 140 A is allowed
    x.iout_ma = 141000;
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_SHUTDOWN_FAULT);
    CHECK_EQ(s.last_trip, MM40T_TRIP_OVERCURRENT);
    mm40t_safety_init(&s, 500, 11000); s.set_mv = 11000; start_settled(&s);
    x.iout_valid = false;   // an unreadable current never trips by itself
    for (int i = 0; i < 10; i++) CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
}

static mm40t_lcd_view_t lcd_view() {
    mm40t_lcd_view_t v{};
    v.hashrate_ghs = 30560; v.expected_ghs = 30600; v.ip = "192.0.2.40"; v.iface = "ethernet"; v.hostname = "MagicMiner40T";
    v.profile = "Power Saving"; v.freq_mhz = 500; v.volt_mv = 11000; v.chip_c = 65.2f; v.board_c = 51.3f; v.target_c = 65;
    v.fan_pct = 33; v.fan_rpm = 1772; v.fan2_rpm = 1882; v.power_w = 487; v.psu_v = 10.98f; v.psu_a = 44.4f; v.ac_v = 117;
    v.pool_configured = v.net_up = v.pool_ready = true; v.shares_ok = 55; v.shares_rej = 0; v.uptime_s = 3600 + 12 * 60 + 5;
    v.npools = 2; v.split_on = true;
    v.pools[0] = {"stratum+tcp://canada.sample-pools.nl:9999", 50, true, false, 31, 0};
    v.pools[1] = {"stratum+tcp://second.example.com:3333", 50, true, false, 24, 0};
    v.safety_state = MM40T_STATE_RUNNING;
    return v;
}

TEST(lcd_pages_match_mockup) {
    char L[MM40T_LCD_LINES][MM40T_LCD_LINE_LEN];
    mm40t_lcd_gauges_t g;
    auto v = lcd_view();
    mm40t_lcd_format(&v, L, &g);
    CHECK(strcmp(L[E_M_HASH], "30.56") == 0); CHECK(strcmp(L[E_M_UNIT], "TH/s") == 0);
    CHECK(strcmp(L[E_M_PCT], "99.9% of 30.60") == 0);
    CHECK(strcmp(L[E_M_OK], "55 ok") == 0); CHECK(strcmp(L[E_M_REJ], "0 rej") == 0);
    CHECK(strcmp(L[E_M_POOL], "sample-pools +1") == 0); CHECK(strcmp(L[E_M_IP], "192.0.2.40") == 0);
    CHECK(strcmp(L[E_M_UP], "1h 12m") == 0);
    CHECK(g.gauge >= 998 && g.gauge <= 1000);
    CHECK(strcmp(L[E_T_CHIP], "65") == 0); CHECK(strcmp(L[E_T_BOARD], "51") == 0);
    CHECK(strcmp(L[E_T_TARGET], "target 65 \xC2\xB0" "C") == 0);
    CHECK_EQ(g.target_mark, 650); CHECK(g.chip_bar == 652); CHECK(g.board_bar >= 427 && g.board_bar <= 428); CHECK_EQ(g.fan_bar, 330);
    CHECK(strcmp(L[E_T_FAN1_PCT], "33%") == 0); CHECK(strcmp(L[E_T_FAN2_RPM], "1882 rpm") == 0);
    CHECK(strcmp(L[E_P_W], "487") == 0); CHECK(strcmp(L[E_P_UNIT], "W") == 0);
    CHECK(strcmp(L[E_P_PROFILE], "POWER SAVING") == 0);
    CHECK(strcmp(L[E_P_EFF], "15.9") == 0); CHECK(strcmp(L[E_P_VOUT], "10.98") == 0);
    CHECK(strcmp(L[E_P_IOUT], "44.4") == 0); CHECK(strcmp(L[E_P_VIN], "117") == 0);
    CHECK(strstr(L[E_P_FOOT], "500 MHz") && strstr(L[E_P_FOOT], "11000 mV") && strstr(L[E_P_FOOT], "real PSU reading"));
    CHECK(strcmp(L[E_PL_NAME0], "sample-pools") == 0); CHECK(strcmp(L[E_PL_NAME1], "example") == 0);
    CHECK(strcmp(L[E_PL_PCT1], "50%") == 0); CHECK(strcmp(L[E_PL_HEALTH0], "healthy") == 0);
    CHECK(strcmp(L[E_PL_OK1], "24 ok") == 0); CHECK(strcmp(L[E_PL_REJ1], "0 rej") == 0);
    CHECK(strcmp(L[E_PL_SPLIT], "SPLIT 50 / 50") == 0); CHECK(strcmp(L[E_PL_FAILOVER], "failover: none") == 0);
    CHECK(strstr(L[E_PL_TOTAL], "55 ok") && strstr(L[E_PL_TOTAL], "0 rej"));
    CHECK_EQ(g.npools, 2); CHECK_EQ(g.pool_w[0] + g.pool_w[1], 1000); CHECK_EQ(g.pool_w[0], 500);
    CHECK(strcmp(L[E_N_IF], "Ethernet") == 0); CHECK(strcmp(L[E_N_STATE], "CONNECTED") == 0);
    CHECK(strcmp(L[E_N_HOST], "MagicMiner40T.local") == 0); CHECK(strcmp(L[E_N_WIFI], "Wi-Fi: not used") == 0);
    CHECK(strcmp(L[E_N_URL], "http://192.0.2.40/") == 0);
    CHECK(!g.fault); CHECK(L[E_F_TITLE][0] == 0);
    CHECK(mm40t_lcd_lines_fit(L));
}

TEST(lcd_setup_hotspot_qr) {   // 40t.11: no Ethernet / Wi-Fi address yet, setup hotspot on
    char L[MM40T_LCD_LINES][MM40T_LCD_LINE_LEN];
    mm40t_lcd_gauges_t g;
    auto v = lcd_view();
    v.ip = ""; v.iface = "hotspot"; v.ap_ssid = "Costean_A1B2"; v.net_up = false;
    mm40t_lcd_format(&v, L, &g);
    CHECK(strcmp(L[E_N_IF], "Hotspot") == 0); CHECK(strcmp(L[E_N_STATE], "SETUP HOTSPOT") == 0);
    CHECK(strcmp(L[E_N_IP], "192.168.4.1") == 0); CHECK(strcmp(L[E_N_HOST], "Costean_A1B2") == 0);
    CHECK(strcmp(L[E_N_WIFI], "Scan QR to join the hotspot") == 0);
    CHECK(strcmp(L[E_N_URL], "WIFI:T:nopass;S:Costean_A1B2;;") == 0);
    CHECK(strcmp(L[E_M_IP], "192.168.4.1") == 0);
    CHECK(mm40t_lcd_lines_fit(L));
    // a hotspot whose name is not known yet: no QR, the old hint
    v.ap_ssid = ""; mm40t_lcd_format(&v, L, &g);
    CHECK(L[E_N_URL][0] == 0); CHECK(strcmp(L[E_N_WIFI], "Setup hotspot on") == 0);
    // no network at all: no QR
    v.iface = "none"; v.ap_ssid = "Costean_A1B2"; mm40t_lcd_format(&v, L, &g);
    CHECK(L[E_N_URL][0] == 0); CHECK(strcmp(L[E_N_STATE], "WAITING FOR LINK") == 0); CHECK(strcmp(L[E_M_IP], "--") == 0);
    // once Wi-Fi has an address the QR is the miner's page again
    v.iface = "wifi"; v.ip = "10.0.0.66"; v.net_up = true; mm40t_lcd_format(&v, L, &g);
    CHECK(strcmp(L[E_N_URL], "http://10.0.0.66/") == 0); CHECK(strcmp(L[E_N_HOST], "MagicMiner40T.local") == 0);
    // escaping, and a tiny buffer never overflows
    char q[64]; mm40t_lcd_wifi_qr("a;b,c:d\\e\"f", q, sizeof q);
    CHECK(strcmp(q, "WIFI:T:nopass;S:a\\;b\\,c\\:d\\\\e\\\"f;;") == 0);
    char tiny[20]; mm40t_lcd_wifi_qr("Costean_A1B2_long_name", tiny, sizeof tiny); CHECK(strlen(tiny) < sizeof tiny);
    char one[1]; mm40t_lcd_wifi_qr("x", one, sizeof one); CHECK(one[0] == 0);
}

TEST(lcd_states) {
    char L[MM40T_LCD_LINES][MM40T_LCD_LINE_LEN];
    mm40t_lcd_gauges_t g;
    auto v = lcd_view();
    v.power_estimated = true; mm40t_lcd_format(&v, L, &g); CHECK(strcmp(L[E_P_UNIT], "W est") == 0); CHECK(strstr(L[E_P_FOOT], "estimated"));
    v.pool_ready = false; mm40t_lcd_format(&v, L, &g); CHECK(strcmp(L[E_M_POOL], "connecting...") == 0);
    v.net_up = false; mm40t_lcd_format(&v, L, &g); CHECK(strcmp(L[E_M_POOL], "no network") == 0); CHECK(strcmp(L[E_N_STATE], "LINK DOWN") == 0);
    v.pool_configured = false; mm40t_lcd_format(&v, L, &g); CHECK(strcmp(L[E_M_POOL], "no pool set") == 0);
    v.npools = 0; mm40t_lcd_format(&v, L, &g); CHECK(strcmp(L[E_PL_SPLIT], "NO POOL SET") == 0);
    v = lcd_view(); v.failover = true; v.pools[1].healthy = false; v.pools[0].effective_pct = 100; v.pools[1].effective_pct = 0;
    mm40t_lcd_format(&v, L, &g);
    CHECK(strcmp(L[E_PL_FAILOVER], "failover: ACTIVE") == 0); CHECK(strcmp(L[E_PL_HEALTH1], "down") == 0);
    CHECK_EQ(g.pool_w[0], 1000); CHECK_EQ(g.pool_w[1], 0);
    v = lcd_view(); v.split_on = false; v.npools = 1; mm40t_lcd_format(&v, L, &g); CHECK(strcmp(L[E_PL_SPLIT], "SINGLE POOL") == 0);
    CHECK(strcmp(L[E_M_POOL], "sample-pools") == 0);
    // FAULT override: only on FAULT / COOLING, with the trip in short words
    v = lcd_view(); v.safety_state = MM40T_STATE_FAULT; v.last_trip = MM40T_TRIP_ASIC_HOT; mm40t_lcd_format(&v, L, &g);
    CHECK(g.fault); CHECK(strcmp(L[E_F_TITLE], "FAULT") == 0); CHECK(strcmp(L[E_F_REASON], "Chip over 80 \xC2\xB0" "C") == 0);
    CHECK(strstr(L[E_F_SUB], "PSU off")); CHECK(strstr(L[E_F_FOOT], "192.0.2.40"));
    v.safety_state = MM40T_STATE_COOLING; mm40t_lcd_format(&v, L, &g); CHECK(g.fault); CHECK(strcmp(L[E_F_TITLE], "COOLING") == 0);
    v.safety_state = MM40T_STATE_RUNNING; mm40t_lcd_format(&v, L, &g); CHECK(!g.fault);
    v.safety_state = MM40T_STATE_OFF; mm40t_lcd_format(&v, L, &g); CHECK(!g.fault);
    for (int t = 0; t <= MM40T_TRIP_OVERCURRENT; t++) CHECK(mm40t_lcd_text_px(mm40t_lcd_trip_short(t), MM40T_F16) <= 296);
    // no data yet
    v = lcd_view(); v.ip = ""; v.power_w = 0; v.chip_c = 0; v.psu_v = 0; v.psu_a = 0; v.ac_v = 0; v.hashrate_ghs = 0; v.iface = "none"; v.net_up = false;
    mm40t_lcd_format(&v, L, &g);
    CHECK(strcmp(L[E_M_HASH], "0") == 0); CHECK(strcmp(L[E_P_W], "--") == 0); CHECK(strcmp(L[E_T_CHIP], "--") == 0);
    CHECK(strcmp(L[E_N_IF], "No network") == 0); CHECK(strcmp(L[E_N_IP], "no IP yet") == 0); CHECK(L[E_N_URL][0] == 0);
    CHECK_EQ(g.chip_bar, 0); CHECK(mm40t_lcd_lines_fit(L));
    char o[24]; const char *u;
    mm40t_lcd_hashrate(850, o, sizeof o, &u); CHECK(strcmp(o, "850") == 0 && strcmp(u, "GH/s") == 0);
    mm40t_lcd_hashrate(30820, o, sizeof o, &u); CHECK(strcmp(o, "30.82") == 0 && strcmp(u, "TH/s") == 0);
    mm40t_lcd_uptime(2 * 86400 + 4 * 3600 + 5 * 60, o, sizeof o); CHECK(strcmp(o, "2d 4h") == 0);
    mm40t_lcd_uptime(42, o, sizeof o); CHECK(strcmp(o, "42s") == 0);
    mm40t_lcd_host("stratum+tcp://pool.example:3333", o, sizeof o); CHECK(strcmp(o, "pool.example") == 0);
    mm40t_lcd_host(NULL, o, sizeof o); CHECK(strcmp(o, "") == 0);
    mm40t_lcd_pool_name("stratum+tcp://public-pool.io:21496", o, sizeof o); CHECK(strcmp(o, "public-pool") == 0);
    mm40t_lcd_pool_name("solo.ckpool.org", o, sizeof o); CHECK(strcmp(o, "ckpool") == 0);
    mm40t_lcd_pool_name("stratum+tcp://192.168.1.20:3333", o, sizeof o); CHECK(strcmp(o, "192.168.1.20") == 0);
    mm40t_lcd_pool_name("localhost", o, sizeof o); CHECK(strcmp(o, "localhost") == 0);
}

TEST(lcd_pages_fit_320px_worst_case) {
    char L[MM40T_LCD_LINES][MM40T_LCD_LINE_LEN];
    mm40t_lcd_gauges_t g;
    auto v = lcd_view();
    v.hashrate_ghs = 99999; v.expected_ghs = 99999; v.ip = "255.255.255.255"; v.hostname = "costean-garage-left-rack-unit-07";
    v.profile = "Performance"; v.freq_mhz = 675; v.volt_mv = 11500; v.chip_c = 105; v.board_c = 125; v.fan_pct = 100;
    v.fan_rpm = 9999; v.fan2_rpm = 9999; v.power_w = 1888; v.psu_v = 12.34f; v.psu_a = 155.5f; v.ac_v = 264;
    v.shares_ok = 123456789; v.shares_rej = 9999999; v.uptime_s = 999ULL * 86400 + 23 * 3600;
    v.npools = 4; v.failover = true;
    for (int i = 0; i < 4; i++) v.pools[i] = {"stratum+tcp://a-really-long-subdomain.extremely-long-pool-name-example.com:3333", 25, i % 2 == 0, i == 3, 123456789, 9999999};
    mm40t_lcd_format(&v, L, &g);
    CHECK(mm40t_lcd_lines_fit(L));
    CHECK(strstr(L[E_PL_NAME0], "..."));   // cut, not overflowing
    CHECK(strcmp(L[E_PL_SPLIT], "SPLIT 25 / 25 / 25 / 25") == 0);
    CHECK(strcmp(L[E_PL_HEALTH3], "backup") == 0);
    CHECK(strcmp(L[E_PL_OK0], "123.5M ok") == 0);
    for (auto s : {MM40T_STATE_FAULT, MM40T_STATE_COOLING}) {
        v.safety_state = s;
        for (int t = 0; t <= MM40T_TRIP_OVERCURRENT; t++) { v.last_trip = t; mm40t_lcd_format(&v, L, &g); CHECK(mm40t_lcd_lines_fit(L)); }
    }
    for (auto p : {"Power Saving", "Balanced", "Performance", "Custom"}) { v.profile = p; mm40t_lcd_format(&v, L, &g); CHECK(mm40t_lcd_lines_fit(L)); }
    for (auto i : {"ethernet", "wifi", "hotspot", "none"}) { v.iface = i; mm40t_lcd_format(&v, L, &g); CHECK(mm40t_lcd_lines_fit(L)); }
    // the width table is the real LVGL Montserrat data: spot checks
    CHECK_EQ(mm40t_lcd_font_px(MM40T_F28), 28);
    CHECK(mm40t_lcd_text_px("30.56", MM40T_F28) > 60 && mm40t_lcd_text_px("30.56", MM40T_F28) <= 96);
    CHECK_EQ(mm40t_lcd_text_px("ab\nabcd", MM40T_F12), mm40t_lcd_text_px("abcd", MM40T_F12));
    CHECK(mm40t_lcd_text_px("\xC2\xB0", MM40T_F12) > 0);
}

static int g_unlocks, g_work;
static uint32_t g_last_ms;
static bool lock_never(uint32_t) { return false; }          // LVGL task stuck: lock times out
static bool lock_ok(uint32_t ms) { g_last_ms = ms; return true; }
static void unlock_fn() { g_unlocks++; }
static bool work_fn(void *a) { g_work++; return a != nullptr; }

TEST(lcd_block_found_screen) {
    char o[48];
    /* difficulty text */
    mm40t_lcd_diff(135.0e12, o, sizeof o); CHECK(strcmp(o, "135.0T") == 0);
    mm40t_lcd_diff(2.13e14, o, sizeof o); CHECK(strcmp(o, "213.0T") == 0);
    mm40t_lcd_diff(1.2345e9, o, sizeof o); CHECK(strcmp(o, "1.23G") == 0);
    mm40t_lcd_diff(999, o, sizeof o); CHECK(strcmp(o, "999") == 0);
    /* US Eastern clock, including both DST switches of 2026 and an unsynced clock */
    mm40t_lcd_et_clock(1796946900, o, sizeof o); CHECK(strcmp(o, "Dec 10, 6:55 PM EST") == 0);
    mm40t_lcd_et_clock(1772953199, o, sizeof o); CHECK(strcmp(o, "Mar 8, 1:59 AM EST") == 0);
    mm40t_lcd_et_clock(1772953200, o, sizeof o); CHECK(strcmp(o, "Mar 8, 3:00 AM EDT") == 0);
    mm40t_lcd_et_clock(1783180800, o, sizeof o); CHECK(strcmp(o, "Jul 4, 12:00 PM EDT") == 0);
    mm40t_lcd_et_clock(1793512799, o, sizeof o); CHECK(strcmp(o, "Nov 1, 1:59 AM EDT") == 0);
    mm40t_lcd_et_clock(1793512800, o, sizeof o); CHECK(strcmp(o, "Nov 1, 1:00 AM EST") == 0);
    mm40t_lcd_et_clock(1798779900, o, sizeof o); CHECK(strcmp(o, "Jan 1, 12:05 AM EST") == 0);
    mm40t_lcd_et_clock(12345, o, sizeof o); CHECK(o[0] == 0);
    /* text, priority and fit */
    char L[MM40T_LCD_LINES][MM40T_LCD_LINE_LEN];
    mm40t_lcd_gauges_t g;
    auto v = lcd_view();
    mm40t_lcd_format(&v, L, &g);
    CHECK(!g.block); CHECK(L[E_B_TITLE][0] == 0); CHECK(L[E_M_BLOCKS][0] == 0);          /* nothing until a block is found */
    v.block_show = true; v.block_count = 2; v.block_height = 989421; v.block_diff = 2.13e14; v.block_net_diff = 1.35e14;
    v.block_epoch_s = 1796946900; snprintf(v.block_pool, sizeof v.block_pool, "sample-pools");
    mm40t_lcd_format(&v, L, &g);
    CHECK(g.block && !g.fault);
    CHECK(strcmp(L[E_B_TITLE], "BLOCK FOUND!") == 0); CHECK(strcmp(L[E_B_HEIGHT], "Block 989421") == 0);
    CHECK(strstr(L[E_B_POOL], "sample-pools") && strstr(L[E_B_POOL], "Dec 10, 6:55 PM EST"));
    CHECK(strstr(L[E_B_DIFF], "213.0T") && strstr(L[E_B_DIFF], "135.0T"));
    CHECK(strstr(L[E_B_FOOT], "30.56 TH/s") && strstr(L[E_B_FOOT], "blocks found 2"));
    CHECK(strstr(L[E_M_BLOCKS], "BLOCKS FOUND  2"));
    CHECK(mm40t_lcd_lines_fit(L));
    v.block_test = true; mm40t_lcd_format(&v, L, &g); CHECK(strstr(L[E_B_FOOT], "TEST SCREEN"));
    /* a safety trip outranks the celebration */
    v.safety_state = MM40T_STATE_FAULT; v.last_trip = MM40T_TRIP_FAN;
    mm40t_lcd_format(&v, L, &g); CHECK(g.fault && !g.block); CHECK(strcmp(L[E_F_TITLE], "FAULT") == 0);
    v.safety_state = MM40T_STATE_COOLING; mm40t_lcd_format(&v, L, &g); CHECK(g.fault && !g.block);
    /* unknown height, clock and pool still read sensibly */
    v = lcd_view(); v.block_show = true; v.block_count = 1;
    mm40t_lcd_format(&v, L, &g);
    CHECK(strcmp(L[E_B_HEIGHT], "A block is solved") == 0); CHECK(strcmp(L[E_B_POOL], "pool unknown") == 0); CHECK(mm40t_lcd_lines_fit(L));
    /* worst case widths */
    v.block_height = 4294967295u; v.block_diff = 1.8e300; v.block_net_diff = 9.9e21; v.block_epoch_s = 1796946900;
    snprintf(v.block_pool, sizeof v.block_pool, "an-extremely-long-pool-hostname.example.com");
    v.block_count = 4000000000u; v.hashrate_ghs = 99999999;
    mm40t_lcd_format(&v, L, &g); CHECK(mm40t_lcd_lines_fit(L));
    /* firework spark offsets stay within a sensible radius and fall as they age */
    for (int d = 0; d < 10; d++) for (int age = 1; age <= 22; age++) {
        int dx, dy; mm40t_lcd_spark_pos(d, 10, age, 130, &dx, &dy);
        CHECK(dx > -80 && dx < 80 && dy > -80 && dy < 100);
    }
}

TEST(lcd_block_event_poll) {
    /* the exact code the LCD task runs once a second (mm40t_lcd_blockstate.h) */
    volatile mm40t_blk_evt_t e = {};
    mm40t_blk_state_t s = {};
    bool nw = false;
    const int64_t SEC = 1000000;
    CHECK(!mm40t_blk_poll(&s, &e, 10 * SEC, false, &nw)); CHECK(!nw);                 /* nothing posted: nothing due */
    mm40t_blk_post(&e, true, 60, 213e12, 135e12, 1796946900);                        /* test trigger */
    CHECK(mm40t_blk_poll(&s, &e, 11 * SEC, false, &nw)); CHECK(nw);                  /* due at the very next poll... */
    CHECK(s.test_on); CHECK_EQ(s.count, 0u);                                         /* ...and a test is not a found block */
    CHECK(mm40t_blk_poll(&s, &e, 11 * SEC + 59 * SEC, false, &nw)); CHECK(!nw);     /* test ignores the dismissed banner; 59 s in */
    CHECK(!mm40t_blk_poll(&s, &e, 11 * SEC + 60 * SEC, false, &nw));                /* countdown runs from pickup: over at 60 s */
    CHECK(!mm40t_blk_poll(&s, &e, 200 * SEC, true, &nw)); CHECK(!nw);               /* the same event never re-triggers */
    mm40t_blk_post(&e, false, 0, 2.1e14, 1.35e14, 1796947000);                                       /* a real block (40t.14: no time limit) */
    CHECK(mm40t_blk_poll(&s, &e, 300 * SEC, true, &nw)); CHECK(nw); CHECK_EQ(s.count, 1u); CHECK(!s.test_on);
    CHECK(mm40t_blk_poll(&s, &e, 300 * SEC + 599 * SEC, true, &nw));
    CHECK(mm40t_blk_poll(&s, &e, 300 * SEC + 601 * SEC, true, &nw));                                 /* past the old 10 minutes: still pinned */
    CHECK(mm40t_blk_poll(&s, &e, 300 * SEC + 3600 * SEC, true, &nw));                                /* an hour later */
    CHECK(mm40t_blk_poll(&s, &e, 300 * SEC + 86400 * SEC, true, &nw));                               /* 24 hours later: still pinned */
    CHECK(mm40t_blk_poll(&s, &e, 300 * SEC + 7 * 86400 * SEC, true, &nw));                           /* a week later: still pinned */
    CHECK(!mm40t_blk_poll(&s, &e, 300 * SEC + 7 * 86400 * SEC + SEC, false, &nw));                   /* banner dismissed in the web UI: clears at once */
    CHECK(!mm40t_blk_poll(&s, &e, 300 * SEC + 7 * 86400 * SEC + 2 * SEC, true, &nw)); CHECK(!nw);    /* ...and it stays ended */
    mm40t_blk_post(&e, false, 0, 3e14, 1.35e14, 1796948000);                                         /* a second real block */
    CHECK(mm40t_blk_poll(&s, &e, 900000 * SEC, true, &nw)); CHECK_EQ(s.count, 2u); CHECK(nw);
    CHECK(!mm40t_blk_poll(&s, &e, 900001 * SEC, false, &nw));                                        /* dismissed */
    CHECK(!mm40t_blk_poll(&s, &e, 900002 * SEC, true, &nw));                                         /* ...and it stays ended */
    /* a real block whose banner was already dismissed before the LCD picked it up is never shown */
    mm40t_blk_post(&e, false, 0, 3e14, 1.35e14, 1796948100);
    CHECK(!mm40t_blk_poll(&s, &e, 900010 * SEC, false, &nw));
    CHECK(!mm40t_blk_poll(&s, &e, 900011 * SEC, true, &nw));
    /* a TEST keeps its countdown and ignores the banner state */
    mm40t_blk_post(&e, true, 15, 213e12, 135e12, 1796948200);
    CHECK(mm40t_blk_poll(&s, &e, 900020 * SEC, true, &nw)); CHECK(nw); CHECK(s.test_on);
    CHECK(mm40t_blk_poll(&s, &e, 900020 * SEC + 14 * SEC, true, &nw));
    CHECK(!mm40t_blk_poll(&s, &e, 900020 * SEC + 15 * SEC, true, &nw));                              /* test auto-clears after 15 s */
    /* a TEST started over a pinned real block ends after its seconds */
    mm40t_blk_post(&e, false, 0, 3e14, 1.35e14, 1796948300);
    CHECK(mm40t_blk_poll(&s, &e, 900100 * SEC, true, &nw));
    mm40t_blk_post(&e, true, 30, 213e12, 135e12, 1796948400);
    CHECK(mm40t_blk_poll(&s, &e, 900101 * SEC, false, &nw)); CHECK(s.test_on);
    CHECK(!mm40t_blk_poll(&s, &e, 900131 * SEC, false, &nw));
    /* half-written record (odd seq) is skipped, not shown with garbage */
    e.seq |= 1; CHECK(!mm40t_blk_poll(&s, &e, 1000 * SEC, true, &nw)); CHECK(!nw);
    /* the poll result feeds the real selection: block_show + a fault -> fault wins, otherwise the BLOCK page */
    char L[MM40T_LCD_LINES][MM40T_LCD_LINE_LEN]; mm40t_lcd_gauges_t g;
    auto v = lcd_view(); v.block_show = true; v.block_test = true;
    mm40t_lcd_format(&v, L, &g); CHECK(g.block && !g.fault);
}

TEST(lcd_lock_timeout_fails_soft) {
    mm40t_lcd_guard_t g{};
    g_unlocks = g_work = 0;
    // timeout path: work is skipped, nothing is unlocked, the caller just carries on without the LCD
    CHECK(!mm40t_lcd_with_lock(&g, lock_never, unlock_fn, MM40T_LCD_LOCK_MS, work_fn, (void *) 1));
    CHECK_EQ(g.timeouts, 1u); CHECK_EQ(g_work, 0); CHECK_EQ(g_unlocks, 0);
    // repeated timeouts never run work and never unlock (no deadlock, no double unlock)
    for (int i = 0; i < 5; i++) CHECK(!mm40t_lcd_with_lock(&g, lock_never, unlock_fn, MM40T_LCD_LOCK_SHORT_MS, work_fn, (void *) 1));
    CHECK_EQ(g.timeouts, 6u); CHECK_EQ(g_work, 0); CHECK_EQ(g_unlocks, 0);
    // normal path: lock, work, unlock exactly once; work's result is returned
    CHECK(mm40t_lcd_with_lock(&g, lock_ok, unlock_fn, MM40T_LCD_LOCK_MS, work_fn, (void *) 1));
    CHECK_EQ(g_last_ms, (uint32_t) MM40T_LCD_LOCK_MS); CHECK_EQ(g_work, 1); CHECK_EQ(g_unlocks, 1); CHECK_EQ(g.runs, 1u);
    CHECK(!mm40t_lcd_with_lock(&g, lock_ok, unlock_fn, MM40T_LCD_LOCK_MS, work_fn, nullptr));   // work failed: still unlocked
    CHECK_EQ(g_unlocks, 2);
    CHECK(mm40t_lcd_with_lock(nullptr, lock_ok, unlock_fn, 1, work_fn, (void *) 1));              // guard stats are optional
    // a timeout is bounded: never "wait forever" (0)
    CHECK(MM40T_LCD_LOCK_MS > 0 && MM40T_LCD_LOCK_MS <= 5000 && MM40T_LCD_LOCK_SHORT_MS > 0 && MM40T_LCD_LOCK_SHORT_MS < MM40T_LCD_LOCK_MS);
    // breadcrumbs name every init step, in order
    CHECK(strcmp(mm40t_lcd_step_name(MM40T_LCD_STEP_START), "start") == 0);
    CHECK(strcmp(mm40t_lcd_step_name(MM40T_LCD_STEP_PAGES), "build pages") == 0);
    CHECK(strcmp(mm40t_lcd_step_name(MM40T_LCD_STEP_LIGHT), "backlight on") == 0);
    for (int i = 0; i < MM40T_LCD_STEPS; i++) CHECK(strlen(mm40t_lcd_step_name(i)) > 3);
    CHECK(strcmp(mm40t_lcd_step_name(99), "?") == 0);
}

TEST(lcd_sparkline_ring) {
    mm40t_spark_t s{};
    int out[MM40T_LCD_SPARK];
    CHECK_EQ(mm40t_spark_scaled(&s, out), 0);
    for (int i = 0; i < 10; i++) mm40t_spark_push(&s, 30000 + i * 100);
    CHECK_EQ(mm40t_spark_scaled(&s, out), 10);
    CHECK(out[0] < out[9]); CHECK(out[0] > 0 && out[9] < 1000);
    for (int i = 0; i < 200; i++) mm40t_spark_push(&s, (float) i);
    CHECK_EQ(mm40t_spark_scaled(&s, out), MM40T_LCD_SPARK);
    for (int i = 1; i < MM40T_LCD_SPARK; i++) CHECK(out[i] >= out[i - 1]);   // oldest first: 140..199 rising
    mm40t_spark_t f{};
    for (int i = 0; i < 5; i++) mm40t_spark_push(&f, 30500);
    mm40t_spark_scaled(&f, out);
    CHECK(out[0] > 400 && out[0] < 600);   // flat line sits mid-height
}

TEST(safety_chip_count) {
    mm40t_safety_t s; mm40t_safety_init(&s, 500, 11000);
    CHECK_EQ(s.state, MM40T_STATE_OFF);
    CHECK_EQ(mm40t_safety_on_started(&s, 29), MM40T_ACT_SHUTDOWN_FAULT);
    CHECK_EQ(s.state, MM40T_STATE_FAULT);
    CHECK_EQ(s.last_trip, MM40T_TRIP_CHIP_COUNT);
    // latched: a later "30" does not unlatch
    CHECK_EQ(mm40t_safety_on_started(&s, 30), MM40T_ACT_SHUTDOWN_FAULT);
    mm40t_safety_init(&s, 500, 11000);
    CHECK_EQ(mm40t_safety_on_started(&s, 0), MM40T_ACT_SHUTDOWN_FAULT);
    CHECK_EQ(s.last_trip, MM40T_TRIP_INIT);
    mm40t_safety_init(&s, 500, 11000);
    CHECK_EQ(mm40t_safety_on_started(&s, 30), MM40T_ACT_NONE);
    CHECK_EQ(s.state, MM40T_STATE_RUNNING);
}

TEST(safety_overheat_cycle) {
    mm40t_safety_t s; mm40t_safety_init(&s, 500, 11000); s.set_mv = 11000;
    start_settled(&s);
    auto x = good();
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    x.asic_max_c = 80.0f; CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);  // > 80 trips, = 80 does not
    x.asic_max_c = 80.5f; CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_SHUTDOWN_COOL);
    CHECK_EQ(s.state, MM40T_STATE_COOLING);
    CHECK(s.run_freq == 475.0f);
    CHECK_EQ(s.run_mv, 11000);   // same voltage
    for (int i = 0; i < 5; i++) CHECK_EQ(mm40t_safety_cooling_check(&s, 44, 60), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_cooling_check(&s, 46, 60), MM40T_ACT_NONE);   // too warm: count restarts
    for (int i = 0; i < 5; i++) CHECK_EQ(mm40t_safety_cooling_check(&s, 45, 95), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_cooling_check(&s, 45, 95), MM40T_ACT_RESTART);
    CHECK_EQ(s.state, MM40T_STATE_OFF);
    // board sensor trip
    start_settled(&s);
    x = good(); x.board_c = 106; CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_SHUTDOWN_COOL);
    CHECK_EQ(s.last_trip, MM40T_TRIP_BOARD_HOT);
    CHECK_EQ(mm40t_safety_cooling_check(&s, 40, 96), MM40T_ACT_NONE);   // board must be <= 95
    // floor at 400
    CHECK(mm40t_overheat_restart_freq(410) == 400.0f);
    CHECK(mm40t_overheat_restart_freq(400) == 400.0f);
    CHECK(mm40t_overheat_restart_freq(675) == 650.0f);
}

TEST(safety_faults) {
    mm40t_safety_t s; mm40t_safety_init(&s, 500, 11000); s.set_mv = 11000;
    start_settled(&s);
    auto x = good(); x.psu_read_ok = false;
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_SHUTDOWN_FAULT);
    CHECK_EQ(s.last_trip, MM40T_TRIP_PSU_READ);
    // readback
    mm40t_safety_init(&s, 500, 11000); s.set_mv = 11000; start_settled(&s);
    x = good(); x.vout_mv = 11330;   // +3.0 % ok
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    x.vout_mv = 11340;               // +3.09 %
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_SHUTDOWN_FAULT);
    CHECK_EQ(s.last_trip, MM40T_TRIP_VREADBACK);
    // fan
    mm40t_safety_init(&s, 500, 11000); s.set_mv = 11000; start_settled(&s);
    x = good(); x.fan_rpm = 0;
    for (int i = 0; i < 4; i++) CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_SHUTDOWN_FAULT);
    CHECK_EQ(s.last_trip, MM40T_TRIP_FAN);
    // the second fan alone stalling trips too; a stalled fan at 0 % duty does not
    mm40t_safety_init(&s, 500, 11000); s.set_mv = 11000; start_settled(&s);
    x = good(); x.fan2_rpm = 0;
    for (int i = 0; i < 4; i++) CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_SHUTDOWN_FAULT);
    CHECK_EQ(s.last_trip, MM40T_TRIP_FAN);
    mm40t_safety_init(&s, 500, 11000); s.set_mv = 11000; start_settled(&s);
    x = good(); x.fan2_rpm = 0; x.fan_duty_pct = 20;
    for (int i = 0; i < 8; i++) CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    // a sensor unreadable 3 samples in a row -> fault (each sensor on its own, and both)
    for (int which = 0; which < 3; which++) {
        mm40t_safety_init(&s, 500, 11000); s.set_mv = 11000; start_settled(&s);
        x = good();
        if (which != 1) x.asic_max_c = NAN;
        if (which != 0) x.board_c = NAN;
        CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
        CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
        CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_SHUTDOWN_FAULT);
        CHECK_EQ(s.last_trip, MM40T_TRIP_SENSOR);
    }
    // one bad read in between good ones never trips
    mm40t_safety_init(&s, 500, 11000); s.set_mv = 11000; start_settled(&s);
    for (int i = 0; i < 10; i++) {
        x = good(); if (i % 3 == 0) x.board_c = NAN;
        CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    }
    // NVS garbage never reaches the run point
    mm40t_safety_init(&s, 1100, 14000);
    CHECK(s.run_freq == 850.0f);
    CHECK_EQ(s.run_mv, 11700);
}

TEST(ramp) {
    // 50 -> 500 MHz on the 6.25 grid: 72 steps (stock: ~21.6 s at 300 ms)
    float f = 50; int steps = 0;
    while (f != 500.0f && steps < 1000) { float n = mm40t_ramp_next(f, 500); CHECK(n > f && n - f <= 6.25f + 1e-3f); f = n; steps++; }
    CHECK_EQ(steps, 72);
    f = 675; steps = 0;
    while (f != 50.0f && steps < 1000) { float n = mm40t_ramp_next(f, 50); CHECK(n < f); f = n; steps++; }
    CHECK_EQ(steps, 100);
    // 40t.15: 50 -> 850 MHz (new Custom ceiling) is 128 steps of 6.25 MHz, each step <= 6.25, lands exactly on 850
    f = 50; steps = 0;
    while (f != 850.0f && steps < 1000) { float n = mm40t_ramp_next(f, 850); CHECK(n > f && n - f <= 6.25f + 1e-3f); f = n; steps++; }
    CHECK_EQ(steps, 128); CHECK(f == 850.0f);
    CHECK(mm40t_ramp_next(500, 503) == 503.0f);
    CHECK(mm40t_ramp_next(503, 600) == 506.25f);
}

static mm40t_perf_t cur() {
    mm40t_perf_t c{}; c.freq_mhz = 500; c.volt_mv = 11000; c.temp_target = 65; c.fan_auto = true; c.fan_manual_pct = 100;
    strcpy(c.hostname, "MagicMiner40T"); return c;
}

TEST(perf_profile_select) {
    mm40t_perf_t c = cur(), o{};
    mm40t_perf_req_t r{}; r.has_profile = true; r.profile = MM40T_PROFILE_PERFORMANCE;
    CHECK_EQ(mm40t_perf_apply(&c, &r, &o), MM40T_OK);
    CHECK(o.freq_mhz == 675.0f); CHECK_EQ(o.volt_mv, 11500); CHECK_EQ(o.temp_target, 65);   // a profile never changes the target temperature
    r.has_temp = true; r.temp_target = 68;
    CHECK_EQ(mm40t_perf_apply(&c, &r, &o), MM40T_OK); CHECK_EQ(o.temp_target, 68);         // explicit temp wins
    mm40t_perf_req_t bad{}; bad.has_profile = true; bad.profile = MM40T_PROFILE_BALANCED; bad.has_freq = true; bad.freq_mhz = 650;
    CHECK_EQ(mm40t_perf_apply(&c, &bad, &o), MM40T_ERR_PROFILE);
    bad = {}; bad.has_profile = true; bad.profile = 7;
    CHECK_EQ(mm40t_perf_apply(&c, &bad, &o), MM40T_ERR_PROFILE);
}

TEST(perf_custom_within_clamp) {
    mm40t_perf_t c = cur(), o = cur();
    mm40t_perf_req_t r{}; r.has_profile = true; r.profile = MM40T_PROFILE_CUSTOM; r.has_freq = true; r.freq_mhz = 625; r.has_volt = true; r.volt_mv = 11300;
    CHECK_EQ(mm40t_perf_apply(&c, &r, &o), MM40T_OK);
    CHECK(o.freq_mhz == 625.0f); CHECK_EQ(o.volt_mv, 11300); CHECK_EQ(o.temp_target, 65);
    CHECK_EQ(mm40t_profile_match(o.freq_mhz, o.volt_mv), MM40T_PROFILE_CUSTOM);
    mm40t_perf_t before = o;
    r.freq_mhz = 850;                                  // 40t.15: Custom up to 850 MHz
    CHECK_EQ(mm40t_perf_apply(&c, &r, &o), MM40T_OK);
    CHECK(o.freq_mhz == 850.0f); CHECK_EQ(o.volt_mv, 11300);
    CHECK_EQ(mm40t_profile_match(o.freq_mhz, o.volt_mv), MM40T_PROFILE_CUSTOM);
    before = o;
    r.freq_mhz = 851;                                  // all-or-nothing
    CHECK_EQ(mm40t_perf_apply(&c, &r, &o), MM40T_ERR_FREQ_HIGH);
    CHECK(o.freq_mhz == before.freq_mhz);
    r.freq_mhz = 856.25;
    CHECK_EQ(mm40t_perf_apply(&c, &r, &o), MM40T_ERR_FREQ_HIGH);
    CHECK(o.freq_mhz == before.freq_mhz);
    CHECK(o.freq_mhz == before.freq_mhz);
    r.freq_mhz = 600; r.volt_mv = 11700;               // 40t.16: Custom up to 11,700 mV
    CHECK_EQ(mm40t_perf_apply(&c, &r, &o), MM40T_OK);
    CHECK_EQ(o.volt_mv, 11700); CHECK(o.freq_mhz == 600.0f);
    CHECK_EQ(mm40t_profile_match(o.freq_mhz, o.volt_mv), MM40T_PROFILE_CUSTOM);
    r.volt_mv = 11701;                                  // all-or-nothing
    CHECK_EQ(mm40t_perf_apply(&c, &r, &o), MM40T_ERR_VOLT_HIGH);
    CHECK_EQ(o.volt_mv, 11700);
    r.volt_mv = 12000;
    CHECK_EQ(mm40t_perf_apply(&c, &r, &o), MM40T_ERR_VOLT_HIGH);
    CHECK_EQ(o.volt_mv, 11700);
    r.volt_mv = 11500; r.freq_mhz = 601;
    CHECK_EQ(mm40t_perf_apply(&c, &r, &o), MM40T_ERR_FREQ_GRID);
}

TEST(perf_fan_temp_hostname) {
    mm40t_perf_t c = cur(), o{};
    mm40t_perf_req_t r{}; r.has_fan_auto = true; r.fan_auto = false; r.has_fan_manual = true; r.fan_manual_pct = 25;
    r.has_hostname = true; r.hostname = "Garage-40T"; r.has_temp = true; r.temp_target = 72;
    CHECK_EQ(mm40t_perf_apply(&c, &r, &o), MM40T_OK);
    CHECK(!o.fan_auto); CHECK_EQ(o.fan_manual_pct, 25); CHECK(strcmp(o.hostname, "Garage-40T") == 0); CHECK_EQ(o.temp_target, 72);
    r.fan_manual_pct = 20; CHECK_EQ(mm40t_perf_apply(&c, &r, &o), MM40T_ERR_FAN_RANGE);
    r.fan_manual_pct = 50; r.temp_target = 34; CHECK_EQ(mm40t_perf_apply(&c, &r, &o), MM40T_ERR_TEMP_RANGE);
    r.temp_target = 60; r.hostname = "bad_name"; CHECK_EQ(mm40t_perf_apply(&c, &r, &o), MM40T_ERR_HOSTNAME);
}

/* ---------------- 40t.17: start-up settle window (false trip at power-up) ---------------- */
static void fresh(mm40t_safety_t *s, float f = 500, uint16_t mv = 11000) {
    mm40t_safety_init(s, f, mv); s->set_mv = mv; CHECK_EQ(mm40t_safety_on_started(s, 30), MM40T_ACT_NONE);
}

TEST(boot_window_opens_on_every_power_up) {
    mm40t_safety_t s; fresh(&s);
    CHECK_EQ(s.settle_left, MM40T_SETTLE_SAMPLES);
    auto x = good();
    for (int i = 0; i < MM40T_SETTLE_SAMPLES; i++) CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(s.settle_left, 0);
    // a restart after cooling opens it again
    x.asic_max_c = 81; CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_SHUTDOWN_COOL);
    for (int i = 0; i < MM40T_COOL_CHECKS; i++) mm40t_safety_cooling_check(&s, 40, 50);
    CHECK_EQ(s.state, MM40T_STATE_OFF);
    CHECK_EQ(mm40t_safety_on_started(&s, 30), MM40T_ACT_NONE);
    CHECK_EQ(s.settle_left, MM40T_SETTLE_SAMPLES);
}

TEST(boot_stale_hot_asic_reading_does_not_trip) {
    // EMC2103 running average still holding pre-power data: 127.875 C (7F E0h, top of range) for 2 samples, then real
    mm40t_safety_t s; fresh(&s);
    auto x = good(); x.asic_max_c = 127.875f;
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    x.asic_max_c = 31.5f;
    for (int i = 0; i < 20; i++) CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(s.state, MM40T_STATE_RUNNING); CHECK_EQ(s.trips, 0u); CHECK(s.run_freq == 500.0f);
}

TEST(boot_real_overheat_still_trips_in_window) {
    mm40t_safety_t s; fresh(&s);
    auto x = good(); x.asic_max_c = 85;
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_SHUTDOWN_COOL);   // 3 in a row: real
    CHECK_EQ(s.last_trip, MM40T_TRIP_ASIC_HOT);
    CHECK(!s.freq_stepped); CHECK(s.run_freq == 500.0f);                     // chips were not at run_freq yet: no step
    // the board sensor is never relaxed: one reading above 105 C trips at once, even on the first sample
    fresh(&s); x = good(); x.board_c = 106;
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_SHUTDOWN_COOL);
    CHECK_EQ(s.last_trip, MM40T_TRIP_BOARD_HOT);
    // a hot - cool - hot pattern in the window needs 3 in a row
    fresh(&s); x = good();
    for (int i = 0; i < 6; i++) { x.asic_max_c = (i % 2) ? 60 : 90; CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE); }
    // after the window a single reading above 80 C trips, as before, and steps 25 MHz down
    fresh(&s); s.settle_left = 0; x = good(); x.asic_max_c = 80.5f;
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_SHUTDOWN_COOL);
    CHECK(s.freq_stepped); CHECK(s.run_freq == 475.0f);
}

TEST(boot_trip_no_longer_ratchets_frequency) {
    // before 40t.17 each power cycle with a false first-sample trip saved run_freq - 25 (500 -> 475 -> 450 -> ... 400)
    float saved = 500;
    for (int cycle = 0; cycle < 6; cycle++) {
        mm40t_safety_t s; fresh(&s, saved);
        auto x = good(); x.asic_max_c = 127.875f;
        for (int i = 0; i < 3; i++) mm40t_safety_running_sample(&s, &x);   // even a 3-sample stale spell
        if (s.state == MM40T_STATE_COOLING && s.freq_stepped) saved = s.run_freq;   // what the power task would save
    }
    CHECK(saved == 500.0f);
    // idle clock (50 MHz, waiting for a pool): a real trip after the window does not step either
    mm40t_safety_t s; fresh(&s); s.settle_left = 0;
    auto x = good(); x.asic_max_c = 82; x.clock_idle = true;
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_SHUTDOWN_COOL);
    CHECK(!s.freq_stepped); CHECK(s.run_freq == 500.0f);
}

TEST(boot_window_sensor_psu_fan_readback) {
    mm40t_safety_t s; auto x = good();
    // unreadable ASIC diode: not counted in the window, a fault 3 samples after it
    fresh(&s); x = good(); x.asic_max_c = NAN;
    for (int i = 0; i < MM40T_SETTLE_SAMPLES; i++) CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_SHUTDOWN_FAULT);
    CHECK_EQ(s.last_trip, MM40T_TRIP_SENSOR);
    // unreadable board sensor: never relaxed
    fresh(&s); x = good(); x.board_c = NAN;
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_SHUTDOWN_FAULT);
    CHECK_EQ(s.last_trip, MM40T_TRIP_SENSOR);
    // rail still rising (LOW readback): forgiven in the window, a fault 3 samples after it
    fresh(&s); x = good(); x.vout_mv = 6000;
    for (int i = 0; i < MM40T_SETTLE_SAMPLES; i++) CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_SHUTDOWN_FAULT);
    CHECK_EQ(s.last_trip, MM40T_TRIP_VREADBACK);
    // rail that settles inside the window: no trip
    fresh(&s); x = good();
    for (int mv = 2000; mv <= 11000; mv += 1500) { x.vout_mv = (uint16_t) mv; CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE); }
    x.vout_mv = 10980; for (int i = 0; i < 20; i++) CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    // HIGH readback (overvoltage): never relaxed
    fresh(&s); x = good(); x.vout_mv = 11400;
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_SHUTDOWN_FAULT);
    CHECK_EQ(s.last_trip, MM40T_TRIP_VREADBACK);
    // PSU not answering yet: forgiven in the window, a fault 3 samples after it
    fresh(&s); x = good(); x.psu_read_ok = false;
    for (int i = 0; i < MM40T_SETTLE_SAMPLES + 2; i++) CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_SHUTDOWN_FAULT);
    CHECK_EQ(s.last_trip, MM40T_TRIP_PSU_READ);
    // fan tach still 0 while spinning up: forgiven in the window, a fault 5 samples after it
    fresh(&s); x = good(); x.fan_rpm = 0;
    for (int i = 0; i < MM40T_SETTLE_SAMPLES + 4; i++) CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_SHUTDOWN_FAULT);
    CHECK_EQ(s.last_trip, MM40T_TRIP_FAN);
    // over-current: never relaxed (3 readings, from the first sample)
    fresh(&s); x = good(); x.iout_valid = true; x.iout_ma = 150000;
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_NONE);
    CHECK_EQ(mm40t_safety_running_sample(&s, &x), MM40T_ACT_SHUTDOWN_FAULT);
    CHECK_EQ(s.last_trip, MM40T_TRIP_OVERCURRENT);
    // thermal vs other trips
    CHECK(mm40t_trip_is_thermal(MM40T_TRIP_ASIC_HOT) && mm40t_trip_is_thermal(MM40T_TRIP_BOARD_HOT));
    for (int t : {MM40T_TRIP_NONE, MM40T_TRIP_PSU_READ, MM40T_TRIP_VREADBACK, MM40T_TRIP_FAN, MM40T_TRIP_SENSOR, MM40T_TRIP_OVERCURRENT, MM40T_TRIP_PSU_OFF_FAIL})
        CHECK(!mm40t_trip_is_thermal((mm40t_trip_t) t));
}

/* ---------------- 40t.17: safe shutdown ---------------- */
TEST(shutdown_voltage_ramp) {
    CHECK_EQ(mm40t_sd_next_mv(11000), 10900);
    CHECK_EQ(mm40t_sd_ramp_steps(11000), 5);           // 11000 -> 10500 in 5 x 100 mV, 1.5 s at 300 ms
    CHECK_EQ(mm40t_sd_ramp_steps(11500), 10);
    CHECK_EQ(mm40t_sd_ramp_steps(11700), 12);          // Custom ceiling: 3.6 s
    CHECK_EQ(mm40t_sd_next_mv(10550), 10500);          // never below the floor
    CHECK_EQ(mm40t_sd_next_mv(10500), 10500);          // done
    CHECK_EQ(mm40t_sd_next_mv(0), 0);                  // off stays off: never a step UP
    CHECK_EQ(mm40t_sd_next_mv(9000), 9000);
    CHECK_EQ(mm40t_sd_next_mv(12000), MM40T_VOLT_MAX_MV);   // garbage above the clamp comes back inside it
    for (int v = 10500; v <= 11700; v += 50) {         // every step is down and inside the limits
        uint16_t cur = (uint16_t) v;
        for (uint16_t n; (n = mm40t_sd_next_mv(cur)) != cur; cur = n) {
            CHECK(n < cur); CHECK(n >= MM40T_VOLT_MIN_MV && n <= MM40T_VOLT_MAX_MV); CHECK(cur - n <= MM40T_SD_VSTEP_MV);
        }
        CHECK_EQ(cur, MM40T_VOLT_MIN_MV);
    }
}

TEST(shutdown_rail_cooling_fans) {
    CHECK(mm40t_sd_rail_is_off(true, 0)); CHECK(mm40t_sd_rail_is_off(true, 1499));
    CHECK(!mm40t_sd_rail_is_off(true, 1500)); CHECK(!mm40t_sd_rail_is_off(true, 10500));
    CHECK(!mm40t_sd_rail_is_off(false, 0));            // an unreadable PSU is never "confirmed off"
    // cooling: at least 10 s, then board <= 45 C (ASIC unreadable with the rail off is normal)
    CHECK_EQ(mm40t_sd_cool_step(NAN, 30, 0), MM40T_SD_COOLING);
    CHECK_EQ(mm40t_sd_cool_step(NAN, 30, 9999), MM40T_SD_COOLING);
    CHECK_EQ(mm40t_sd_cool_step(NAN, 30, 10000), MM40T_SD_SAFE);
    CHECK_EQ(mm40t_sd_cool_step(NAN, 45, 20000), MM40T_SD_SAFE);
    CHECK_EQ(mm40t_sd_cool_step(NAN, 45.5f, 20000), MM40T_SD_COOLING);
    CHECK_EQ(mm40t_sd_cool_step(50, 40, 20000), MM40T_SD_COOLING);      // a readable hot ASIC keeps the fans going
    CHECK_EQ(mm40t_sd_cool_step(44, 40, 20000), MM40T_SD_SAFE);
    CHECK_EQ(mm40t_sd_cool_step(NAN, NAN, 179999), MM40T_SD_COOLING);  // no board reading: wait for the timeout
    CHECK_EQ(mm40t_sd_cool_step(NAN, NAN, 180000), MM40T_SD_SAFE);
    CHECK_EQ(mm40t_sd_cool_step(NAN, 70, 180000), MM40T_SD_SAFE);      // hot room: fans stop forcing after 3 min
    CHECK_EQ(mm40t_sd_fan_pct(MM40T_SD_NONE), -1);
    for (int p = MM40T_SD_REQUESTED; p <= MM40T_SD_COOLING; p++) CHECK_EQ(mm40t_sd_fan_pct((mm40t_sd_phase_t) p), 100);
    CHECK_EQ(mm40t_sd_fan_pct(MM40T_SD_SAFE), MM40T_FAN_MANUAL_MIN);
    CHECK_EQ(mm40t_sd_fan_pct(MM40T_SD_FAILED), 100);
    CHECK(strcmp(mm40t_sd_phase_key(MM40T_SD_SAFE), "safe") == 0);
    CHECK(strcmp(mm40t_sd_phase_key(MM40T_SD_RAIL_OFF), "rail_off") == 0);
    CHECK(strcmp(mm40t_trip_string(MM40T_TRIP_PSU_OFF_FAIL), "PSU did not switch the hashboard off") == 0);
    CHECK(strcmp(mm40t_lcd_trip_short(MM40T_TRIP_PSU_OFF_FAIL), "PSU did not switch off") == 0);
}

TEST(lcd_shutdown_screen_and_priority) {
    char L[MM40T_LCD_LINES][MM40T_LCD_LINE_LEN];
    mm40t_lcd_gauges_t g;
    auto v = lcd_view();
    mm40t_lcd_format(&v, L, &g);
    CHECK(!g.shutdown);
    v.safety_state = MM40T_STATE_OFF; v.board_c = 52.4f;
    v.sd_phase = MM40T_SD_RAMPING; mm40t_lcd_format(&v, L, &g);
    CHECK(g.shutdown && !g.sd_safe && !g.fault);
    CHECK(strcmp(L[E_S_TITLE], "SHUTTING DOWN") == 0);
    CHECK(strstr(L[E_S_DETAIL], "Do not unplug") != nullptr);
    CHECK(mm40t_lcd_lines_fit(L));
    v.sd_phase = MM40T_SD_COOLING; v.sd_cool_s = 17; mm40t_lcd_format(&v, L, &g);
    CHECK(strstr(L[E_S_DETAIL], "52") && strstr(L[E_S_DETAIL], "45") && strstr(L[E_S_DETAIL], "17s"));
    CHECK(mm40t_lcd_lines_fit(L));
    v.sd_phase = MM40T_SD_SAFE; v.sd_rail_mv = 120; v.board_c = 41; mm40t_lcd_format(&v, L, &g);
    CHECK(g.shutdown && g.sd_safe);
    CHECK(strcmp(L[E_S_TITLE], "SAFE TO UNPLUG") == 0);
    CHECK(strstr(L[E_S_SUB], "0.1 V") != nullptr);
    CHECK(strstr(L[E_S_FOOT], "192.0.2.40") != nullptr);
    CHECK(mm40t_lcd_lines_fit(L));
    // SAFE TO UNPLUG outranks a pinned BLOCK FOUND; FAULT outranks both; a failed shutdown is a FAULT screen
    v.block_show = true; v.block_count = 1; mm40t_lcd_format(&v, L, &g);
    CHECK(g.shutdown && !g.block);
    v.safety_state = MM40T_STATE_FAULT; v.last_trip = MM40T_TRIP_PSU_OFF_FAIL; v.sd_phase = MM40T_SD_FAILED;
    mm40t_lcd_format(&v, L, &g);
    CHECK(g.fault && !g.shutdown && !g.block);
    CHECK(strcmp(L[E_F_REASON], "PSU did not switch off") == 0);
    v.sd_phase = MM40T_SD_SAFE; mm40t_lcd_format(&v, L, &g);   // safe phase but a fault latched: FAULT wins
    CHECK(g.fault && !g.shutdown);
    // no shutdown: block screen exactly as before
    v.safety_state = MM40T_STATE_RUNNING; v.sd_phase = MM40T_SD_NONE; mm40t_lcd_format(&v, L, &g);
    CHECK(!g.shutdown && g.block && strcmp(L[E_B_TITLE], "BLOCK FOUND!") == 0);
    // worst case widths: long IP, long cool time
    v.sd_phase = MM40T_SD_COOLING; v.ip = "192.168.100.200"; v.sd_cool_s = 179; v.board_c = 104.9f; mm40t_lcd_format(&v, L, &g);
    CHECK(mm40t_lcd_lines_fit(L));
}


/* ---------------- 40t.18: PSU output-off reply and the shutdown rail check ---------------- */
/* Model of one VOUT read as the driver sees it: xfer_ok = the I2C transfer succeeded, rx = the 12 bytes read. */
static mm40t_rail_t rail_of(bool xfer_ok, const uint8_t *rx)
{
    uint16_t mv = 0;
    if (!xfer_ok) return mm40t_rail_check(false, PSUYG_VOUT_BAD, 0);
    psuyg_vout_kind_t k = psuyg_classify_vout_reply(rx, 12, &mv);
    return mm40t_rail_check(true, k, mv);
}

/* Replay the rail polls after OFF (every 250 ms for 3 s, 13 reads), then the extra check in sd_begin, then 1 Hz
 * checks while cooling. Returns the shutdown phase reached. */
static mm40t_sd_phase_t replay_shutdown(const uint8_t *const *reads, const bool *xfer, int n, bool *cooled_to_safe)
{
    mm40t_off_poll_t p; mm40t_off_poll_init(&p);
    bool confirmed = false;
    int i = 0;
    for (int pass = 0; pass < 2 && !confirmed; pass++) {          // hashboard_off polls, and retries OFF once
        mm40t_off_poll_init(&p);
        for (int w = 0; w <= 3000; w += 250, i++) {
            int j = i < n ? i : n - 1;                    // after the sequence, the last answer repeats
            if (mm40t_off_poll_add(&p, rail_of(xfer[j], reads[j])) == MM40T_RAIL_OFF) { confirmed = true; break; }
        }
    }
    int jf = i < n ? i : n - 1;
    mm40t_rail_t fin = rail_of(xfer[jf], reads[jf]); i++;
    if (!confirmed || fin != MM40T_RAIL_OFF) return MM40T_SD_FAILED;
    mm40t_sd_phase_t ph = MM40T_SD_COOLING;
    for (uint32_t ms = 0; ms <= 60000 && ph == MM40T_SD_COOLING; ms += 1000, i++) {
        int j = i < n ? i : n - 1;
        if (rail_of(xfer[j], reads[j]) == MM40T_RAIL_ON) return MM40T_SD_FAILED;   // output came back
        ph = mm40t_sd_cool_step(NAN, 30.0f, ms);
    }
    if (cooled_to_safe) *cooled_to_safe = ph == MM40T_SD_SAFE;
    return ph;
}

TEST(psu_output_off_reply) {
    uint16_t mv = 1234;
    // normal voltage reply, stock log: payload 01 00 4A 04 = 10.98 V
    uint8_t v1098[12] = {0x00, 0xAB, 0x00, 0x02, 0x00, 0x04, 0x01, 0x00, 0x4A, 0x04, 0x55, 0xCD};
    CHECK_EQ(psuyg_classify_vout_reply(v1098, 12, &mv), PSUYG_VOUT_VALUE); CHECK_EQ(mv, 10980);
    // valid 0 mV
    uint8_t v0[12] = {0x00, 0xAB, 0x00, 0x02, 0x00, 0x04, 0x01, 0x00, 0x00, 0x00, 0x07, 0xCD};
    CHECK_EQ(psuyg_classify_vout_reply(v0, 12, &mv), PSUYG_VOUT_VALUE); CHECK_EQ(mv, 0);
    // the reply logged on hardware while the output was off: starts 00 ab 00 02, rejected by the voltage parser.
    // The remaining bytes were not logged; a value field above 24 V is what the old parser rejects.
    uint8_t off[12] = {0x00, 0xAB, 0x00, 0x02, 0x00, 0x00, 0x02, 0xCD, 0xFF, 0xFF, 0xFF, 0xFF};
    CHECK(!psuyg_parse_vout_reply(off, 12, &mv));
    CHECK_EQ(psuyg_classify_vout_reply(off, 12, &mv), PSUYG_VOUT_OFF); CHECK_EQ(mv, 0);
    uint8_t off2[12] = {0x00, 0xAB, 0x00, 0x02, 0x00, 0x04, 0x01, 0x00, 0xFF, 0xFF, 0x00, 0xCD};
    CHECK_EQ(psuyg_classify_vout_reply(off2, 12, &mv), PSUYG_VOUT_OFF);
    // not a PSUYG frame: no answer
    uint8_t ff[12], zz[12] = {0};
    memset(ff, 0xFF, sizeof ff);
    CHECK_EQ(psuyg_classify_vout_reply(ff, 12, &mv), PSUYG_VOUT_BAD);
    CHECK_EQ(psuyg_classify_vout_reply(zz, 12, &mv), PSUYG_VOUT_BAD);
    uint8_t other[12] = {0x00, 0xAB, 0x00, 0x87, 0x00, 0x04, 0x01, 0x00, 0x00, 0x00, 0x00, 0xCD};
    CHECK_EQ(psuyg_classify_vout_reply(other, 12, &mv), PSUYG_VOUT_BAD);
    CHECK_EQ(psuyg_classify_vout_reply(v1098, 4, &mv), PSUYG_VOUT_BAD);
    // rail meaning
    CHECK_EQ(rail_of(true, off), MM40T_RAIL_OFF);
    CHECK_EQ(rail_of(true, v0), MM40T_RAIL_OFF);
    CHECK_EQ(rail_of(true, v1098), MM40T_RAIL_ON);
    CHECK_EQ(rail_of(true, ff), MM40T_RAIL_NO_ANSWER);
    CHECK_EQ(rail_of(false, v0), MM40T_RAIL_NO_ANSWER);
    uint8_t v1050[12] = {0x00, 0xAB, 0x00, 0x02, 0x00, 0x04, 0x01, 0x00, 0x1A, 0x04, 0x25, 0xCD};
    CHECK_EQ(rail_of(true, v1050), MM40T_RAIL_ON);
}

TEST(shutdown_replays_unit1_log) {
    uint8_t off[12]  = {0x00, 0xAB, 0x00, 0x02, 0x00, 0x00, 0x02, 0xCD, 0xFF, 0xFF, 0xFF, 0xFF};
    uint8_t v0[12]   = {0x00, 0xAB, 0x00, 0x02, 0x00, 0x04, 0x01, 0x00, 0x00, 0x00, 0x07, 0xCD};
    uint8_t v1050[12]= {0x00, 0xAB, 0x00, 0x02, 0x00, 0x04, 0x01, 0x00, 0x1A, 0x04, 0x25, 0xCD};
    uint8_t ff[12]; memset(ff, 0xFF, sizeof ff);
    bool safe = false;
    // 1) hardware, Dec 17: output-off replies (00 ab 00 02) after OFF, continuing -> SAFE TO UNPLUG
    { const uint8_t *r[] = {off}; bool x[] = {true};
      CHECK_EQ(replay_shutdown(r, x, 1, &safe), MM40T_SD_SAFE); CHECK(safe); }
    // 2) output-off replies, then valid 0 mV readings -> safe
    { const uint8_t *r[] = {off, off, off, off, v0}; bool x[] = {true, true, true, true, true};
      CHECK_EQ(replay_shutdown(r, x, 5, &safe), MM40T_SD_SAFE); CHECK(safe); }
    // 3) one stale 10500 reading right after OFF (rail still falling), then output-off replies -> safe
    { const uint8_t *r[] = {v1050, off}; bool x[] = {true, true};
      CHECK_EQ(replay_shutdown(r, x, 2, &safe), MM40T_SD_SAFE); CHECK(safe); }
    // 4) stuck at 10.5 V -> FAULT
    { const uint8_t *r[] = {v1050}; bool x[] = {true};
      CHECK_EQ(replay_shutdown(r, x, 1, &safe), MM40T_SD_FAILED); }
    // 5) stuck at 10.5 V mixed with output-off replies -> never 3 off in a row -> FAULT
    { const uint8_t *r[] = {off, off, v1050}; bool x[] = {true, true, true};
      CHECK_EQ(replay_shutdown(r, x, 3, &safe), MM40T_SD_FAILED); }
    // 6) no reply at all (I2C failures) -> FAULT
    { const uint8_t *r[] = {v0}; bool x[] = {false};
      CHECK_EQ(replay_shutdown(r, x, 1, &safe), MM40T_SD_FAILED); }
    // 7) answers that are not PSUYG frames -> FAULT
    { const uint8_t *r[] = {ff}; bool x[] = {true};
      CHECK_EQ(replay_shutdown(r, x, 1, &safe), MM40T_SD_FAILED); }
    // 8) off replies after OFF, but the output comes back (10.5 V) while cooling -> FAULT
    { mm40t_off_poll_t p; mm40t_off_poll_init(&p);
      for (int i = 0; i < 3; i++) mm40t_off_poll_add(&p, rail_of(true, off));
      CHECK_EQ(mm40t_off_poll_add(&p, rail_of(true, off)), MM40T_RAIL_OFF);
      CHECK_EQ(rail_of(true, v1050), MM40T_RAIL_ON); }
    // poll rules
    { mm40t_off_poll_t p; mm40t_off_poll_init(&p);
      CHECK_EQ(mm40t_off_poll_add(&p, MM40T_RAIL_OFF), MM40T_RAIL_NO_ANSWER);
      CHECK_EQ(mm40t_off_poll_add(&p, MM40T_RAIL_NO_ANSWER), MM40T_RAIL_NO_ANSWER);
      CHECK_EQ(mm40t_off_poll_add(&p, MM40T_RAIL_OFF), MM40T_RAIL_NO_ANSWER);
      CHECK_EQ(mm40t_off_poll_add(&p, MM40T_RAIL_OFF), MM40T_RAIL_NO_ANSWER);
      CHECK_EQ(mm40t_off_poll_add(&p, MM40T_RAIL_OFF), MM40T_RAIL_OFF);
      mm40t_off_poll_init(&p);
      CHECK_EQ(mm40t_off_poll_add(&p, MM40T_RAIL_ON), MM40T_RAIL_ON); }
}

/* ---------------- 40t.1: stale VOUT reading after sd_begin (false shutdown FAULT on 40t.18) ---------------- */
/* Model of one MM40T_POWER_task iteration around the shutdown, with the same order as the firmware:
 * read VOUT (time t) -> [shutdown requested: sd_begin blocks, confirms off, cooling begins at t_end] -> sd_tick.
 * legacy = the 40t.18 behaviour (sd_tick in the same iteration on the reading from the top, first ON latches). */
struct sd_sim_t {
    mm40t_sd_phase_t phase = MM40T_SD_NONE;
    int64_t cool_start = 0;
    mm40t_sd_cool_watch_t watch{};
    bool legacy = false;
    bool fault() const { return phase == MM40T_SD_FAILED; }
    void tick(mm40t_rail_t rail, int64_t read_us) {
        if (phase != MM40T_SD_COOLING && phase != MM40T_SD_SAFE) return;
        if (legacy) { if (rail == MM40T_RAIL_ON) phase = MM40T_SD_FAILED; return; }
        if (read_us < cool_start) return;
        if (mm40t_sd_cool_watch_add(&watch, rail, read_us, cool_start)) phase = MM40T_SD_FAILED;
    }
    // returns true if the iteration ended early (continue) after sd_begin
    bool iteration(mm40t_rail_t top_rail, int64_t t_read, bool request, mm40t_sd_phase_t begin_result, int64_t t_end) {
        if (request) {
            phase = begin_result;
            if (begin_result == MM40T_SD_COOLING) { cool_start = t_end; mm40t_sd_cool_watch_init(&watch); }
            if (!legacy) return true;                  // 40t.1: skip sd_tick and the rest of the iteration
        }
        tick(top_rail, t_read);
        return false;
    }
};

TEST(shutdown_stale_reading_after_sd_begin) {
    const int64_t S = 1000000;
    // hardware, Dec 17, 40t.18: top-of-loop read 10980 mV (ON), shutdown requested, sd_begin confirms off
    // ("PSU output off (0 mV) 750 ms after the OFF command", "hashboard rail off (0 mV)"), cooling begins.
    { sd_sim_t m; m.legacy = true;
      m.iteration(MM40T_RAIL_ON, 250 * S, true, MM40T_SD_COOLING, 269 * S);
      CHECK(m.fault()); }                               // reproduces the 40t.18 false FAULT
    { sd_sim_t m;
      CHECK(m.iteration(MM40T_RAIL_ON, 250 * S, true, MM40T_SD_COOLING, 269 * S));
      CHECK(!m.fault()); CHECK_EQ(m.phase, MM40T_SD_COOLING);
      // next iterations: fresh output-off answers while cooling -> SAFE, never FAULT
      for (int i = 1; i <= 12; i++) m.tick(MM40T_RAIL_OFF, (269 + i) * S);
      CHECK(!m.fault());
      m.phase = mm40t_sd_cool_step(NAN, 30.0f, 12000) == MM40T_SD_SAFE ? MM40T_SD_SAFE : m.phase;
      CHECK_EQ(m.phase, MM40T_SD_SAFE); }
    // defence in depth: even if a stale pre-shutdown ON reading reached sd_tick, it is ignored
    { sd_sim_t m; m.iteration(MM40T_RAIL_OFF, 0, true, MM40T_SD_COOLING, 269 * S);
      m.tick(MM40T_RAIL_ON, 250 * S); m.tick(MM40T_RAIL_ON, 251 * S);
      CHECK(!m.fault()); }
    // sd_begin itself failed (rail not confirmed off): phase FAILED stays, nothing else to check
    { sd_sim_t m; m.iteration(MM40T_RAIL_ON, 250 * S, true, MM40T_SD_FAILED, 269 * S);
      CHECK(m.fault()); }
}

TEST(shutdown_cooling_fresh_on_faults) {
    const int64_t S = 1000000;
    // genuine fresh ON readings during cooling: 2 in a row -> FAULT
    { sd_sim_t m; m.iteration(MM40T_RAIL_ON, 250 * S, true, MM40T_SD_COOLING, 269 * S);
      m.tick(MM40T_RAIL_ON, 270 * S); CHECK(!m.fault());        // one fresh ON: not yet
      m.tick(MM40T_RAIL_ON, 271 * S); CHECK(m.fault()); }       // second in a row: FAULT
    // the output comes back while SAFE: same rule
    { sd_sim_t m; m.iteration(MM40T_RAIL_ON, 250 * S, true, MM40T_SD_COOLING, 269 * S);
      m.phase = MM40T_SD_SAFE;
      m.tick(MM40T_RAIL_ON, 400 * S); m.tick(MM40T_RAIL_ON, 401 * S); CHECK(m.fault()); }
    // a single no-answer never latches, and does not hide a real ON run
    { sd_sim_t m; m.iteration(MM40T_RAIL_ON, 250 * S, true, MM40T_SD_COOLING, 269 * S);
      for (int i = 0; i < 20; i++) m.tick(MM40T_RAIL_NO_ANSWER, (270 + i) * S);
      CHECK(!m.fault());
      m.tick(MM40T_RAIL_ON, 290 * S); m.tick(MM40T_RAIL_NO_ANSWER, 291 * S); CHECK(!m.fault());
      m.tick(MM40T_RAIL_ON, 292 * S); CHECK(m.fault()); }
    // one fresh ON followed by OFF: the run resets, no FAULT
    { sd_sim_t m; m.iteration(MM40T_RAIL_ON, 250 * S, true, MM40T_SD_COOLING, 269 * S);
      m.tick(MM40T_RAIL_ON, 270 * S); m.tick(MM40T_RAIL_OFF, 271 * S); m.tick(MM40T_RAIL_ON, 272 * S);
      CHECK(!m.fault()); }
    // watch function directly
    { mm40t_sd_cool_watch_t w; mm40t_sd_cool_watch_init(&w);
      CHECK(!mm40t_sd_cool_watch_add(&w, MM40T_RAIL_ON, 99, 100));
      CHECK(!mm40t_sd_cool_watch_add(&w, MM40T_RAIL_ON, 100, 100));
      CHECK(mm40t_sd_cool_watch_add(&w, MM40T_RAIL_ON, 101, 100)); }
}

int main() { return run_all("mm40t"); }
