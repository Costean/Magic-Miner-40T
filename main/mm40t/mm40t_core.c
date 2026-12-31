#include "mm40t_core.h"

#include <math.h>
#include <string.h>

static const mm40t_profile_info_t s_profiles[] = {
    { MM40T_PROFILE_POWER_SAVING, "power_saving", "Power Saving", 500.0f, 11000, MM40T_DEFAULT_TEMP_TARGET },
    { MM40T_PROFILE_BALANCED,     "balanced",     "Balanced",     600.0f, 11500, MM40T_DEFAULT_TEMP_TARGET },
    { MM40T_PROFILE_PERFORMANCE,  "performance",  "Performance",  675.0f, 11500, MM40T_DEFAULT_TEMP_TARGET },
};

const mm40t_profile_info_t *mm40t_profile_info(mm40t_profile_t p)
{
    if ((int)p < 0 || (int)p >= (int)(sizeof(s_profiles) / sizeof(s_profiles[0]))) return NULL;
    return &s_profiles[p];
}

int mm40t_profile_from_key(const char *key)
{
    if (!key) return -1;
    for (int i = 0; i < 3; i++) if (strcmp(key, s_profiles[i].key) == 0) return i;
    if (strcmp(key, "custom") == 0) return MM40T_PROFILE_CUSTOM;
    return -1;
}

mm40t_profile_t mm40t_profile_match(float f, uint16_t mv)
{
    for (int i = 0; i < 3; i++)
        if (fabsf(f - s_profiles[i].freq_mhz) < 0.01f && mv == s_profiles[i].volt_mv) return (mm40t_profile_t)i;
    return MM40T_PROFILE_CUSTOM;
}

const char *mm40t_err_string(mm40t_err_t e)
{
    switch (e) {
    case MM40T_OK: return "ok";
    case MM40T_ERR_FREQ_HIGH: return "Frequency is above the 850 MHz safety limit.";
    case MM40T_ERR_FREQ_LOW: return "Frequency is below 400 MHz.";
    case MM40T_ERR_FREQ_GRID: return "Frequency must be a multiple of 6.25 MHz (e.g. 500, 506.25, 512.5).";
    case MM40T_ERR_VOLT_HIGH: return "Voltage is above the 11700 mV safety limit.";
    case MM40T_ERR_VOLT_LOW: return "Voltage is below 10500 mV.";
    case MM40T_ERR_TEMP_RANGE: return "Target temperature must be 35-72 \xC2\xB0""C.";
    case MM40T_ERR_FAN_RANGE: return "Manual fan speed must be 25-100 %.";
    case MM40T_ERR_HOSTNAME: return "Device name: 1-32 characters, letters, digits and '-', not starting or ending with '-'.";
    case MM40T_ERR_PROFILE: return "Unknown profile.";
    }
    return "invalid";
}

static bool on_grid(float mhz)
{
    float k = mhz / MM40T_FREQ_GRID_MHZ;
    return fabsf(k - roundf(k)) < 1e-3f;
}

mm40t_err_t mm40t_validate_freq(float mhz)
{
    if (!(mhz == mhz)) return MM40T_ERR_FREQ_GRID;
    if (mhz > MM40T_FREQ_MAX_MHZ + 1e-3f) return MM40T_ERR_FREQ_HIGH;
    if (mhz < MM40T_FREQ_MIN_MHZ - 1e-3f) return MM40T_ERR_FREQ_LOW;
    if (!on_grid(mhz)) return MM40T_ERR_FREQ_GRID;
    return MM40T_OK;
}

mm40t_err_t mm40t_validate_volt(int mv)
{
    if (mv > MM40T_VOLT_MAX_MV) return MM40T_ERR_VOLT_HIGH;
    if (mv < MM40T_VOLT_MIN_MV) return MM40T_ERR_VOLT_LOW;
    return MM40T_OK;
}

mm40t_err_t mm40t_validate_temp_target(int c)
{
    return (c < MM40T_TEMP_TARGET_MIN || c > MM40T_TEMP_TARGET_MAX) ? MM40T_ERR_TEMP_RANGE : MM40T_OK;
}

mm40t_err_t mm40t_validate_fan_manual(int p)
{
    return (p < MM40T_FAN_MANUAL_MIN || p > MM40T_FAN_MANUAL_MAX) ? MM40T_ERR_FAN_RANGE : MM40T_OK;
}

mm40t_err_t mm40t_validate_hostname(const char *n)
{
    if (!n) return MM40T_ERR_HOSTNAME;
    size_t len = strlen(n);
    if (len < 1 || len > 32) return MM40T_ERR_HOSTNAME;
    if (n[0] == '-' || n[len - 1] == '-') return MM40T_ERR_HOSTNAME;
    for (size_t i = 0; i < len; i++) {
        char c = n[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-';
        if (!ok) return MM40T_ERR_HOSTNAME;
    }
    return MM40T_OK;
}

uint16_t mm40t_clamp_volt_mv(int mv)
{
    if (mv > MM40T_VOLT_MAX_MV) mv = MM40T_VOLT_MAX_MV;
    if (mv < MM40T_VOLT_MIN_MV) mv = MM40T_VOLT_MIN_MV;
    return (uint16_t)mv;
}

float mm40t_clamp_freq(float mhz)
{
    if (!(mhz == mhz)) return MM40T_FREQ_MIN_MHZ;
    if (mhz > MM40T_FREQ_MAX_MHZ) mhz = MM40T_FREQ_MAX_MHZ;
    if (mhz < MM40T_FREQ_MIN_MHZ) mhz = MM40T_FREQ_MIN_MHZ;
    float k = floorf(mhz / MM40T_FREQ_GRID_MHZ + 1e-4f);
    float g = k * MM40T_FREQ_GRID_MHZ;
    if (g < MM40T_FREQ_MIN_MHZ) g = MM40T_FREQ_MIN_MHZ;
    return g;
}

int mm40t_clamp_temp_target(int c)
{
    return c < MM40T_TEMP_TARGET_MIN ? MM40T_TEMP_TARGET_MIN : (c > MM40T_TEMP_TARGET_MAX ? MM40T_TEMP_TARGET_MAX : c);
}

int mm40t_clamp_fan_manual(int p)
{
    return p < MM40T_FAN_MANUAL_MIN ? MM40T_FAN_MANUAL_MIN : (p > MM40T_FAN_MANUAL_MAX ? MM40T_FAN_MANUAL_MAX : p);
}

float mm40t_expected_ghs(float mhz) { return (float)MM40T_SMALL_CORES * mhz * MM40T_ASIC_COUNT / 1000.0f; }

/* ---- PSU frames ---- */
uint8_t psuyg_checksum(uint8_t cmd, const uint8_t *payload, uint8_t len)
{
    unsigned s = (unsigned)cmd + len;
    for (uint8_t i = 0; i < len; i++) s += payload[i];
    return (uint8_t)(s & 0xFF);
}

size_t psuyg_build_frame(uint8_t cmd, const uint8_t *payload, uint8_t len, uint8_t *out, size_t out_size)
{
    if (!out || len > PSUYG_MAX_PAYLOAD || (len && !payload) || out_size < (size_t)len + PSUYG_FRAME_OVERHEAD) return 0;
    out[0] = 0x00; out[1] = 0xAB; out[2] = 0x00; out[3] = cmd; out[4] = 0x00; out[5] = len;
    if (len) memcpy(&out[6], payload, len);
    out[6 + len] = psuyg_checksum(cmd, payload, len);
    out[7 + len] = 0xCD;
    return (size_t)len + PSUYG_FRAME_OVERHEAD;
}

size_t psuyg_build_set_vout(uint16_t mv, uint8_t *out, size_t out_size)
{
    if (mv < MM40T_VOLT_MIN_MV || mv > MM40T_VOLT_MAX_MV) return 0;   /* hard clamp at the lowest layer */
    uint16_t raw = (uint16_t)(mv / 10);                                /* 10 mV units */
    uint8_t p[4] = { 0x01, 0x00, (uint8_t)(raw & 0xFF), (uint8_t)(raw >> 8) };
    return psuyg_build_frame(PSUYG_CMD_SET_VOUT, p, 4, out, out_size);
}

size_t psuyg_build_power(bool on, uint8_t *out, size_t out_size)
{
    uint8_t p[2] = { 0x01, on ? 0x01 : 0x02 };
    return psuyg_build_frame(PSUYG_CMD_POWER, p, 2, out, out_size);
}

size_t psuyg_build_read_vout(uint8_t *out, size_t out_size)
{
    uint8_t p[4] = { 0x01, 0x00, 0x00, 0x00 };
    return psuyg_build_frame(PSUYG_CMD_READ_VOUT, p, 4, out, out_size);
}

bool psuyg_parse_vout_reply(const uint8_t *rx, size_t rx_len, uint16_t *mv_out)
{
    if (!rx || rx_len < 6 + 4) return false;
    if (rx[1] != 0xAB || rx[3] != PSUYG_CMD_READ_VOUT) return false;
    uint16_t raw = (uint16_t)(rx[6 + 2] | (rx[6 + 3] << 8));
    if (raw > 2400) return false;      /* stock: anything above 24 V is an error */
    if (mv_out) *mv_out = (uint16_t)(raw * 10);
    return true;
}

/* 40t.18. Hardware log (40t.17): while the output was off the PSU answered every VOUT read with a reply starting
 * "00 ab 00 02" that psuyg_parse_vout_reply rejects, so the read failed although the PSU was answering. Stock logs show
 * a voltage reply carries the payload 01 00 Vlo Vhi (e.g. 01 00 4A 04 = 10.98 V) in a frame
 * 00 AB 00 02 00 04 01 00 Vlo Vhi CHK CD. A reply with that header and command that is not a voltage frame is the
 * PSU's output-off answer. Anything without the header is no usable answer. */
psuyg_vout_kind_t psuyg_classify_vout_reply(const uint8_t *rx, size_t rx_len, uint16_t *mv_out)
{
    if (mv_out) *mv_out = 0;
    if (!rx || rx_len < 6) return PSUYG_VOUT_BAD;
    if (rx[1] != 0xAB || rx[3] != PSUYG_CMD_READ_VOUT) return PSUYG_VOUT_BAD;
    if (rx_len >= 6 + 4) {
        uint16_t raw = (uint16_t)(rx[8] | (rx[9] << 8));
        if (raw <= 2400) {      /* exactly what psuyg_parse_vout_reply accepts */
            if (mv_out) *mv_out = (uint16_t)(raw * 10);
            return PSUYG_VOUT_VALUE;
        }
    }
    return PSUYG_VOUT_OFF;
}

size_t psuyg_build_read(uint8_t cmd, uint8_t *out, size_t out_size)
{
    uint8_t p[4] = { 0x01, 0x00, 0x00, 0x00 };
    return psuyg_build_frame(cmd, p, 4, out, out_size);
}

/* Stock reads VOUT (0x02), IOUT (0x87) and VIN (0x04) the same way: reply payload bytes 2..3 little endian,
 * value = raw / 100 (V or A). */
static bool psuyg_parse_u16(const uint8_t *rx, size_t rx_len, uint8_t cmd, uint16_t *raw)
{
    if (!rx || rx_len < 6 + 4) return false;
    if (rx[1] != 0xAB || rx[3] != cmd) return false;
    *raw = (uint16_t)(rx[6 + 2] | (rx[6 + 3] << 8));
    return true;
}

bool psuyg_parse_iout_reply(const uint8_t *rx, size_t rx_len, uint32_t *ma_out)
{
    uint16_t raw;
    if (!psuyg_parse_u16(rx, rx_len, PSUYG_CMD_READ_IOUT, &raw)) return false;
    if (raw > 20000) return false;               /* above 200 A is not a real reading (label: 120 A max, stock trips at 140 A) */
    if (ma_out) *ma_out = (uint32_t)raw * 10u;   /* 0.01 A units -> mA */
    return true;
}

bool psuyg_parse_vin_reply(const uint8_t *rx, size_t rx_len, uint16_t *dv_out)
{
    uint16_t raw;
    if (!psuyg_parse_u16(rx, rx_len, PSUYG_CMD_READ_VIN, &raw)) return false;
    if (raw > 30000) return false;               /* above 300 V (stock: error above 280 V) */
    if (dv_out) *dv_out = (uint16_t)(raw / 10);  /* 0.01 V units -> 0.1 V */
    return true;
}

float mm40t_psu_power_w(uint16_t vout_mv, uint32_t iout_ma)
{
    return (float)((double)vout_mv * (double)iout_ma / 1.0e6);
}

float mm40t_estimate_power_w(float freq_mhz, uint16_t volt_mv, bool board_running)
{
    if (!board_running || freq_mhz <= 0.0f || volt_mv == 0) return 0.0f;
    /* Stock Power Saving measured 480 W at 500 MHz / 11.00 V. Dynamic power scales with f and V squared. */
    float v = (float)volt_mv / 11000.0f;
    return 480.0f * (freq_mhz / 500.0f) * v * v;
}

bool mm40t_pool_is_configured(const char *url, const char *user)
{
    if (!url || !url[0] || !user || !user[0]) return false;
    if (strstr(user, "replace-this-with-your-btc-address") != NULL) return false;   /* the built-in placeholder */
    return true;
}

static bool stockpool_prefix(const char *s, const char *pre)
{
    for (; *pre; s++, pre++) {
        char c = *s;
        if (c >= 'A' && c <= 'Z') c = (char) (c + 32);
        if (c != *pre) return false;
    }
    return true;
}

mm40t_stockpool_result_t mm40t_stock_pool_check(const char *url, uint16_t port, const char *user, const char *pass,
                                                uint16_t tls, const char *cert, char *url_out, size_t url_out_size)
{
    if (!url_out || url_out_size < MM40T_STOCKPOOL_HOST_MAX + 1) return MM40T_STOCKPOOL_BAD_URL;
    url_out[0] = 0;
    /* Nothing to carry over: a missing/blank url or user, or our own placeholder user. Not an error. */
    const char *u = url;
    while (u && (*u == ' ' || *u == '	')) u++;
    if (!u || !*u || !user || !user[0] || !mm40t_pool_is_configured("x", user)) return MM40T_STOCKPOOL_NONE;

    static const char *const schemes[] = {"stratum+tcp://", "stratum+ssl://", "stratum+tls://", "stratum://", "tcp://", "ssl://", "tls://"};
    for (size_t i = 0; i < sizeof schemes / sizeof schemes[0]; i++) {
        if (stockpool_prefix(u, schemes[i])) { u += strlen(schemes[i]); break; }
    }
    size_t n = strlen(u);
    while (n && (u[n - 1] == ' ' || u[n - 1] == '	')) n--;
    if (n == 0 || n > MM40T_STOCKPOOL_HOST_MAX) return MM40T_STOCKPOOL_BAD_URL;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char) u[i];
        if (c <= 0x20 || c >= 0x7f || c == '/' || c == ':' || c == '"' || c == '\\' || c == '@' || c == '?' || c == '#') return MM40T_STOCKPOOL_BAD_URL;
    }
    if (port == 0) return MM40T_STOCKPOOL_BAD_PORT;
    size_t ul = strlen(user);
    if (ul > MM40T_STOCKPOOL_USER_MAX) return MM40T_STOCKPOOL_BAD_USER;
    if (pass && strlen(pass) > MM40T_STOCKPOOL_PASS_MAX) return MM40T_STOCKPOOL_BAD_PASS;
    if (tls > 2) return MM40T_STOCKPOOL_BAD_TLS;
    if (tls == 2 && (!cert || !cert[0] || strlen(cert) > MM40T_STOCKPOOL_CERT_MAX)) return MM40T_STOCKPOOL_BAD_CERT;
    memcpy(url_out, u, n);
    url_out[n] = 0;
    return MM40T_STOCKPOOL_OK;
}

float mm40t_round_to(float v, int decimals)
{
    float k = 1.0f;
    for (int i = 0; i < decimals; i++) k *= 10.0f;
    return roundf(v * k) / k;
}

float mm40t_clamp_error_pct(float v)
{
    if (!(v > 0.0f)) return 0.0f;
    return v > 100.0f ? 100.0f : v;
}

/* ---- Safety ---- */
const char *mm40t_trip_string(mm40t_trip_t t)
{
    switch (t) {
    case MM40T_TRIP_NONE: return "none";
    case MM40T_TRIP_ASIC_HOT: return "ASIC above 80 C";
    case MM40T_TRIP_BOARD_HOT: return "board sensor above 105 C";
    case MM40T_TRIP_PSU_READ: return "PSU not answering";
    case MM40T_TRIP_VREADBACK: return "PSU voltage readback more than 3 % off";
    case MM40T_TRIP_FAN: return "fan failure (0 rpm)";
    case MM40T_TRIP_CHIP_COUNT: return "fewer than 30 ASIC chips found";
    case MM40T_TRIP_INIT: return "hashboard init failed";
    case MM40T_TRIP_SENSOR: return "temperature sensor unavailable";
    case MM40T_TRIP_OVERCURRENT: return "PSU output current above 140 A";
    case MM40T_TRIP_PSU_OFF_FAIL: return "PSU did not switch the hashboard off";
    }
    return "?";
}

bool mm40t_trip_is_thermal(mm40t_trip_t t) { return t == MM40T_TRIP_ASIC_HOT || t == MM40T_TRIP_BOARD_HOT; }

void mm40t_safety_init(mm40t_safety_t *s, float f, uint16_t mv)
{
    memset(s, 0, sizeof(*s));
    s->state = MM40T_STATE_OFF;
    s->run_freq = mm40t_clamp_freq(f);
    s->run_mv = mm40t_clamp_volt_mv(mv);
}

static mm40t_action_t fault(mm40t_safety_t *s, mm40t_trip_t t)
{
    s->state = MM40T_STATE_FAULT;
    s->last_trip = t;
    s->trips++;
    return MM40T_ACT_SHUTDOWN_FAULT;
}

mm40t_action_t mm40t_safety_on_started(mm40t_safety_t *s, int chips)
{
    if (s->state == MM40T_STATE_FAULT) return MM40T_ACT_SHUTDOWN_FAULT;
    if (chips < MM40T_ASIC_COUNT) return fault(s, chips <= 0 ? MM40T_TRIP_INIT : MM40T_TRIP_CHIP_COUNT);
    s->state = MM40T_STATE_RUNNING;
    s->psu_err_count = s->vbad_count = s->fan_bad_count = 0;
    s->asic_bad_count = s->board_bad_count = s->iout_bad_count = 0;
    s->settle_left = MM40T_SETTLE_SAMPLES;   /* 40t.17: every power-up opens the settle window */
    s->asic_hot_count = 0;
    return MM40T_ACT_NONE;
}

bool mm40t_vreadback_ok(uint16_t set_mv, uint16_t read_mv)
{
    if (set_mv == 0) return true;
    float d = fabsf((float)read_mv - (float)set_mv) * 100.0f / (float)set_mv;
    return d <= MM40T_VREADBACK_TOL_PCT;
}

float mm40t_overheat_restart_freq(float old)
{
    float f = old - MM40T_OVERHEAT_STEP_MHZ;
    if (f < MM40T_FREQ_MIN_MHZ) f = MM40T_FREQ_MIN_MHZ;
    return mm40t_clamp_freq(f);
}

static bool valid_temp(float t) { return t == t && t > -40.0f && t < 200.0f; }

mm40t_action_t mm40t_safety_running_sample(mm40t_safety_t *s, const mm40t_sample_t *x)
{
    if (s->state != MM40T_STATE_RUNNING) return MM40T_ACT_NONE;
    /* 40t.17: inside the start-up settle window (see MM40T_SETTLE_SAMPLES) a few readings are not counted yet */
    const bool settling = s->settle_left > 0;
    if (settling) s->settle_left--;
    /* temperature: an unreadable ASIC (EMC2103 diode 1) or board (TMP1075) sensor for 3 samples in a row is a fault;
     * the drivers report failures as NAN, never as a plausible number. The board sensor is never relaxed. */
    if (valid_temp(x->asic_max_c)) s->asic_bad_count = 0;
    else if (!settling) s->asic_bad_count++;
    s->board_bad_count = valid_temp(x->board_c) ? 0 : s->board_bad_count + 1;
    if (s->asic_bad_count >= MM40T_SENSOR_BAD_LIMIT || s->board_bad_count >= MM40T_SENSOR_BAD_LIMIT) return fault(s, MM40T_TRIP_SENSOR);
    bool hot_asic = valid_temp(x->asic_max_c) && x->asic_max_c > MM40T_TRIP_ASIC_C;
    s->asic_hot_count = hot_asic ? s->asic_hot_count + 1 : 0;
    if (settling && hot_asic && s->asic_hot_count < MM40T_SETTLE_HOT_CONFIRM) hot_asic = false;   /* must repeat first */
    bool hot_board = valid_temp(x->board_c) && x->board_c > MM40T_TRIP_BOARD_C;
    if (hot_asic || hot_board) {
        s->state = MM40T_STATE_COOLING;
        s->last_trip = hot_asic ? MM40T_TRIP_ASIC_HOT : MM40T_TRIP_BOARD_HOT;
        s->trips++;
        s->cool_ok_checks = 0;
        /* stock: restart 25 MHz lower, same voltage. 40t.17: only when the chips were really running at run_freq; a trip in
         * the settle window or while the clock is held at 50 MHz says nothing about run_freq, so it is kept. */
        s->freq_stepped = !settling && !x->clock_idle;
        if (s->freq_stepped) s->run_freq = mm40t_overheat_restart_freq(s->run_freq);
        return MM40T_ACT_SHUTDOWN_COOL;
    }
    if (!x->psu_read_ok) {
        if (!settling && ++s->psu_err_count >= MM40T_PSU_ERR_LIMIT) return fault(s, MM40T_TRIP_PSU_READ);
    } else {
        s->psu_err_count = 0;
        bool low_while_rising = settling && x->vout_mv < s->set_mv;   /* rail still coming up: only a LOW reading is forgiven */
        if (!mm40t_vreadback_ok(s->set_mv, x->vout_mv) && !low_while_rising) {
            if (++s->vbad_count >= MM40T_VREADBACK_BAD_LIMIT) return fault(s, MM40T_TRIP_VREADBACK);
        } else {
            s->vbad_count = 0;
        }
    }
    if (x->iout_valid && x->iout_ma > MM40T_IOUT_TRIP_MA) {
        if (++s->iout_bad_count >= MM40T_IOUT_BAD_LIMIT) return fault(s, MM40T_TRIP_OVERCURRENT);
    } else {
        s->iout_bad_count = 0;
    }
    if (x->fan_duty_pct >= MM40T_FAN_MANUAL_MIN && (x->fan_rpm == 0 || x->fan2_rpm == 0))   /* either fan stalled */ {
        if (!settling && ++s->fan_bad_count >= MM40T_FAN_FAIL_LIMIT) return fault(s, MM40T_TRIP_FAN);
    } else {
        s->fan_bad_count = 0;
    }
    return MM40T_ACT_NONE;
}

mm40t_action_t mm40t_safety_cooling_check(mm40t_safety_t *s, float asic, float board)
{
    if (s->state != MM40T_STATE_COOLING) return MM40T_ACT_NONE;
    /* ASIC diodes may read invalid with the board unpowered: then only the board sensor + check count decide */
    bool asic_ok = !valid_temp(asic) || asic <= MM40T_RESUME_ASIC_C;
    bool board_ok = !valid_temp(board) || board <= MM40T_RESUME_BOARD_C;
    if (!valid_temp(asic) && !valid_temp(board)) { s->cool_ok_checks = 0; return MM40T_ACT_NONE; }
    if (asic_ok && board_ok) {
        if (++s->cool_ok_checks >= MM40T_COOL_CHECKS) {
            s->state = MM40T_STATE_OFF;   /* caller powers up, then calls on_started() */
            s->cool_ok_checks = 0;
            return MM40T_ACT_RESTART;
        }
    } else {
        s->cool_ok_checks = 0;
    }
    return MM40T_ACT_NONE;
}

/* ---- 40t.17: safe shutdown ---- */
const char *mm40t_sd_phase_key(mm40t_sd_phase_t p)
{
    switch (p) {
    case MM40T_SD_NONE: return "none";
    case MM40T_SD_REQUESTED: return "requested";
    case MM40T_SD_RAMPING: return "ramping";
    case MM40T_SD_RAIL_OFF: return "rail_off";
    case MM40T_SD_COOLING: return "cooling";
    case MM40T_SD_SAFE: return "safe";
    case MM40T_SD_FAILED: return "failed";
    }
    return "?";
}

uint16_t mm40t_sd_next_mv(uint16_t cur_mv)
{
    if (cur_mv <= MM40T_VOLT_MIN_MV) return cur_mv;          /* at the floor (or already off): never a step UP */
    if (cur_mv > MM40T_VOLT_MAX_MV) return MM40T_VOLT_MAX_MV; /* above the clamp: first step is back inside it */
    int n = (int) cur_mv - MM40T_SD_VSTEP_MV;
    return (uint16_t) (n < MM40T_VOLT_MIN_MV ? MM40T_VOLT_MIN_MV : n);
}

int mm40t_sd_ramp_steps(uint16_t from_mv)
{
    int n = 0;
    for (uint16_t v = from_mv, w; (w = mm40t_sd_next_mv(v)) != v && n < 1000; v = w) n++;
    return n;
}

bool mm40t_sd_rail_is_off(bool psu_read_ok, uint16_t vout_mv) { return psu_read_ok && vout_mv < MM40T_SD_RAIL_OFF_MV; }

mm40t_rail_t mm40t_rail_check(bool xfer_ok, psuyg_vout_kind_t kind, uint16_t vout_mv)
{
    if (!xfer_ok || kind == PSUYG_VOUT_BAD) return MM40T_RAIL_NO_ANSWER;
    if (kind == PSUYG_VOUT_OFF) return MM40T_RAIL_OFF;
    return vout_mv < MM40T_SD_RAIL_OFF_MV ? MM40T_RAIL_OFF : MM40T_RAIL_ON;
}

void mm40t_off_poll_init(mm40t_off_poll_t *p) { p->off_run = 0; p->saw_on = false; }

mm40t_rail_t mm40t_off_poll_add(mm40t_off_poll_t *p, mm40t_rail_t r)
{
    if (r == MM40T_RAIL_ON) { p->saw_on = true; p->off_run = 0; }
    else if (r == MM40T_RAIL_OFF) { if (p->off_run < 255) p->off_run++; }
    else p->off_run = 0;                                   /* no answer breaks the run */
    if (p->off_run >= MM40T_SD_OFF_CONFIRM_READS) return MM40T_RAIL_OFF;
    return p->saw_on ? MM40T_RAIL_ON : MM40T_RAIL_NO_ANSWER;
}

/* 40t.1: see mm40t_core.h */
void mm40t_sd_cool_watch_init(mm40t_sd_cool_watch_t *w) { w->on_run = 0; }

bool mm40t_sd_cool_watch_add(mm40t_sd_cool_watch_t *w, mm40t_rail_t rail, int64_t read_us, int64_t cool_start_us)
{
    if (read_us < cool_start_us) return false;              /* stale: read before cooling began */
    if (rail == MM40T_RAIL_ON) {
        if (w->on_run < 255) w->on_run++;
        return w->on_run >= MM40T_SD_COOL_ON_CONFIRM;
    }
    if (rail == MM40T_RAIL_OFF) w->on_run = 0;
    return false;                                           /* no answer: never latches */
}

mm40t_sd_phase_t mm40t_sd_cool_step(float asic_c, float board_c, uint32_t cooled_ms)
{
    if (cooled_ms >= MM40T_SD_COOL_MAX_MS) return MM40T_SD_SAFE;
    if (cooled_ms < MM40T_SD_COOL_MIN_MS) return MM40T_SD_COOLING;
    bool board_ok = valid_temp(board_c) && board_c <= MM40T_SD_COOL_C;
    bool asic_ok = !valid_temp(asic_c) || asic_c <= MM40T_SD_COOL_C;
    return board_ok && asic_ok ? MM40T_SD_SAFE : MM40T_SD_COOLING;
}

int mm40t_sd_fan_pct(mm40t_sd_phase_t p)
{
    switch (p) {
    case MM40T_SD_NONE: return -1;
    case MM40T_SD_SAFE: return MM40T_FAN_MANUAL_MIN;
    default: return 100;
    }
}

float mm40t_ramp_next(float cur, float target)
{
    float d = target - cur;
    if (fabsf(d) < 1e-4f) return target;
    if (fabsf(d) < MM40T_FREQ_GRID_MHZ) return target;
    float g = MM40T_FREQ_GRID_MHZ;
    if (d > 0) {
        float n = floorf(cur / g + 1e-4f) * g + g;  /* next grid point above */
        return n > target ? target : n;
    } else {
        float n = ceilf(cur / g - 1e-4f) * g - g;   /* next grid point below */
        return n < target ? target : n;
    }
}

mm40t_err_t mm40t_perf_apply(const mm40t_perf_t *cur, const mm40t_perf_req_t *req, mm40t_perf_t *out)
{
    if (!cur || !req || !out) return MM40T_ERR_PROFILE;
    mm40t_perf_t n = *cur;
    if (req->has_profile) {
        if (req->profile < 0 || req->profile > MM40T_PROFILE_CUSTOM) return MM40T_ERR_PROFILE;
        const mm40t_profile_info_t *p = mm40t_profile_info((mm40t_profile_t)req->profile);
        if (p) {
            if (req->has_freq || req->has_volt) return MM40T_ERR_PROFILE;   /* stock profiles are fixed */
            n.freq_mhz = p->freq_mhz;
            n.volt_mv = p->volt_mv;
            /* The target temperature is NOT touched by a profile: every profile's default is 65 C, and a value the
             * owner set with the slider stays until they change it themselves. */
        }
    }
    if (req->has_freq) {
        mm40t_err_t e = mm40t_validate_freq(req->freq_mhz);
        if (e) return e;
        n.freq_mhz = req->freq_mhz;
    }
    if (req->has_volt) {
        mm40t_err_t e = mm40t_validate_volt(req->volt_mv);
        if (e) return e;
        n.volt_mv = (uint16_t)req->volt_mv;
    }
    if (req->has_temp) {
        mm40t_err_t e = mm40t_validate_temp_target(req->temp_target);
        if (e) return e;
        n.temp_target = (uint8_t)req->temp_target;
    }
    if (req->has_fan_auto) n.fan_auto = req->fan_auto;
    if (req->has_fan_manual) {
        mm40t_err_t e = mm40t_validate_fan_manual(req->fan_manual_pct);
        if (e) return e;
        n.fan_manual_pct = (uint8_t)req->fan_manual_pct;
    }
    if (req->has_hostname) {
        mm40t_err_t e = mm40t_validate_hostname(req->hostname);
        if (e) return e;
        strncpy(n.hostname, req->hostname, sizeof(n.hostname) - 1);
        n.hostname[sizeof(n.hostname) - 1] = '\0';
    }
    /* final belt and braces: the result is always inside the clamp */
    if (mm40t_validate_freq(n.freq_mhz) || mm40t_validate_volt(n.volt_mv)) return MM40T_ERR_PROFILE;
    *out = n;
    return MM40T_OK;
}
