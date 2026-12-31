// Costean OS - Magic Miner 40T (board HQ01) pure logic: profiles, hard clamps, YeeGo PSU frames, safety state machine.
// No ESP-IDF here: everything is unit tested on the host (test/costean/test_mm40t.c).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Hard limits. Do not raise any of these (see SAFETY.md). ---- */
#ifndef MM40T_VOLT_MIN_MV
#define MM40T_VOLT_MIN_MV 10500      /* PSU output, whole hashboard string */
#endif
#ifndef MM40T_VOLT_MAX_MV
#define MM40T_VOLT_MAX_MV 11700      /* Custom ceiling (40t.16, added in this build); was 11500 = stock Balanced/Performance, which stay 11500. Stock's own check was broken (allowed 140 V) */
#endif
#ifndef MM40T_FREQ_MAX_MHZ
#define MM40T_FREQ_MAX_MHZ 850.0f    /* Custom ceiling (40t.15, added in this build); = stock HQ01 web UI max. Stock Performance preset stays 675 */
#endif
#define MM40T_FREQ_MIN_MHZ 400.0f    /* lowest mining frequency (also the overheat floor) */
#define MM40T_FREQ_GRID_MHZ 6.25f    /* BM1370 PLL steps / stock ramp grid */
#define MM40T_RAMP_STEP_MS 300       /* stock ramp: 6.25 MHz every 300 ms */
#define MM40T_STOP_FREQ_MHZ 50.0f    /* ramp down to this before PSU off */
#define MM40T_ASIC_COUNT 30
#define MM40T_SMALL_CORES 2040

#define MM40T_DEFAULT_TEMP_TARGET 65   /* default for every profile; a user-set value persists */
#define MM40T_TEMP_TARGET_MIN 35
#define MM40T_TEMP_TARGET_MAX 72
#define MM40T_FAN_MANUAL_MIN 25
#define MM40T_FAN_MANUAL_MAX 100

/* Trips (copied from stock) */
#define MM40T_TRIP_ASIC_C 80.0f
#define MM40T_TRIP_BOARD_C 105.0f
#define MM40T_RESUME_ASIC_C 45.0f
#define MM40T_RESUME_BOARD_C 95.0f
#define MM40T_COOL_CHECKS 6
#define MM40T_COOL_CHECK_MS 5000
#define MM40T_OVERHEAT_STEP_MHZ 25.0f
#define MM40T_VREADBACK_TOL_PCT 3.0f
#define MM40T_PSU_ERR_LIMIT 3        /* consecutive PSU read errors before a trip */
#define MM40T_VREADBACK_BAD_LIMIT 3  /* consecutive out-of-tolerance readbacks before a trip */
#define MM40T_SENSOR_BAD_LIMIT 3     /* consecutive unreadable ASIC or board readings before a SENSOR trip */
#define MM40T_IOUT_TRIP_MA 140000    /* stock: "PSU IOUT HIGH ERROR" above 140 A turns the PSU off */
#define MM40T_IOUT_BAD_LIMIT 3       /* consecutive readings above it before a trip */
#define MM40T_FAN_FAIL_LIMIT 5       /* consecutive 0 rpm readings while fan duty >= 25 % */

/* 40t.17: start-up settle window, opened by every hashboard power-up (cold boot and the restart after cooling).
 * Right after the PSU is switched on and the chain enumerates, three readings are not trustworthy yet: the EMC2103 keeps a
 * 4-conversion running average (datasheet 5.11.2, 4 conversions/s by default) that still holds values measured while the
 * BM1370 diode was unpowered, the PSU rail may still be rising, and the fan tach updates only every 2 s. During the window:
 *   - an ASIC reading above 80 C must repeat on MM40T_SETTLE_HOT_CONFIRM samples in a row before it trips
 *   - an unreadable ASIC reading, a PSU read error, a LOW voltage readback and a 0 rpm fan are not counted
 * Never relaxed, not even in the window: the board sensor (105 C and unreadable), a HIGH voltage readback (> +3 %) and
 * the 140 A over-current check. Thresholds are unchanged, and after the window every check is exactly as before. */
#define MM40T_SETTLE_SAMPLES 10      /* power-task samples (1 s each) */
#define MM40T_SETTLE_HOT_CONFIRM 3

/* 40t.17: safe shutdown ("Shut down" in the web UI) */
#define MM40T_SD_VSTEP_MV 100        /* voltage ramp-down step through the normal clamped set-VOUT path */
#define MM40T_SD_VSTEP_MS 300        /* time between steps (same pace as the frequency ramp) */
#define MM40T_SD_RAIL_OFF_MV 1500    /* rail counts as off below this readback (same as after a trip) */
#define MM40T_SD_OFF_CONFIRM_READS 3 /* 40t.18: consecutive "off" answers (a low reading or the output-off reply) needed */
#define MM40T_SD_COOL_C 45.0f        /* fans keep cooling until the board (and the ASIC, if readable) is at or below this */
#define MM40T_SD_COOL_MIN_MS 10000   /* fans run at least this long after the rail is off */
#define MM40T_SD_COOL_MAX_MS 180000  /* and at most this long (sensor unreadable or a hot room) */

typedef enum {
    MM40T_PROFILE_POWER_SAVING = 0,
    MM40T_PROFILE_BALANCED = 1,
    MM40T_PROFILE_PERFORMANCE = 2,
    MM40T_PROFILE_CUSTOM = 3,
} mm40t_profile_t;

typedef struct {
    mm40t_profile_t id;
    const char *key;     /* API key: "power_saving", "balanced", "performance", "custom" */
    const char *name;    /* UI label */
    float freq_mhz;
    uint16_t volt_mv;
    uint8_t temp_target;
} mm40t_profile_info_t;

const mm40t_profile_info_t *mm40t_profile_info(mm40t_profile_t p); /* NULL for custom/invalid */
int mm40t_profile_from_key(const char *key);                       /* -1 if unknown */
/* Which profile matches freq/volt exactly (CUSTOM if none) */
mm40t_profile_t mm40t_profile_match(float freq_mhz, uint16_t volt_mv);

typedef enum {
    MM40T_OK = 0,
    MM40T_ERR_FREQ_HIGH,
    MM40T_ERR_FREQ_LOW,
    MM40T_ERR_FREQ_GRID,
    MM40T_ERR_VOLT_HIGH,
    MM40T_ERR_VOLT_LOW,
    MM40T_ERR_TEMP_RANGE,
    MM40T_ERR_FAN_RANGE,
    MM40T_ERR_HOSTNAME,
    MM40T_ERR_PROFILE,
} mm40t_err_t;

const char *mm40t_err_string(mm40t_err_t e);

/* Validation used by the API (rejects, never silently changes a request) */
mm40t_err_t mm40t_validate_freq(float mhz);
mm40t_err_t mm40t_validate_volt(int mv);
mm40t_err_t mm40t_validate_temp_target(int c);
mm40t_err_t mm40t_validate_fan_manual(int pct);
mm40t_err_t mm40t_validate_hostname(const char *name);

/* Defence in depth for the hardware path: whatever is in NVS, the PSU/PLL only ever see clamped values */
uint16_t mm40t_clamp_volt_mv(int mv);
float mm40t_clamp_freq(float mhz);         /* clamps to [MIN,MAX] and floors onto the 6.25 MHz grid */
int mm40t_clamp_temp_target(int c);
int mm40t_clamp_fan_manual(int pct);

/* Expected hashrate, GH/s (stock formula) */
float mm40t_expected_ghs(float mhz);

/* ---- YeeGo PSU ("PSUYG") frames: 00 AB 00 CMD 00 LEN payload.. CHK CD, CHK = (CMD+LEN+sum(payload)) & 0xFF ---- */
#define PSUYG_I2C_ADDR 0x01
#define PSUYG_CMD_READ_VOUT 0x02
#define PSUYG_CMD_READ_VIN 0x04    /* AC input volts (stock "VIN", errors above 280 V / below 90 V) */
#define PSUYG_CMD_SET_VOUT 0x83
#define PSUYG_CMD_POWER 0x85
#define PSUYG_CMD_READ_IOUT 0x87   /* output current, 0.01 A units */
#define PSUYG_MAX_PAYLOAD 8
#define PSUYG_FRAME_OVERHEAD 8

uint8_t psuyg_checksum(uint8_t cmd, const uint8_t *payload, uint8_t len);
/* returns frame length (len + 8) or 0 on bad args */
size_t psuyg_build_frame(uint8_t cmd, const uint8_t *payload, uint8_t len, uint8_t *out, size_t out_size);
/* Set-voltage frame; refuses (returns 0) outside the hard clamp */
size_t psuyg_build_set_vout(uint16_t mv, uint8_t *out, size_t out_size);
size_t psuyg_build_power(bool on, uint8_t *out, size_t out_size);
size_t psuyg_build_read_vout(uint8_t *out, size_t out_size);
/* Parse a reply to READ_VOUT (same layout, payload at offset 6; volts*100 in payload bytes 2..3, little endian).
 * Returns true and the value in mV when the header matches; false for a malformed reply or > 24 V. */
bool psuyg_parse_vout_reply(const uint8_t *rx, size_t rx_len, uint16_t *mv_out);

/* 40t.18: what a VOUT read (cmd 0x02) returned. */
typedef enum {
    PSUYG_VOUT_VALUE = 0,   /* a voltage frame (payload 01 00 Vlo Vhi), *mv = the reading */
    PSUYG_VOUT_OFF,         /* the PSU answered, but not with a voltage: seen on hardware whenever the output is OFF
                             * (after the OFF command, and at boot before the PSU is switched on). The output is off. */
    PSUYG_VOUT_BAD,         /* not a PSUYG frame at all (all 00 / all FF / wrong header or command): no usable answer */
} psuyg_vout_kind_t;
psuyg_vout_kind_t psuyg_classify_vout_reply(const uint8_t *rx, size_t rx_len, uint16_t *mv_out);
/* Generic read request for VOUT/IOUT/VIN: payload 01 00 00 00 */
size_t psuyg_build_read(uint8_t cmd, uint8_t *out, size_t out_size);
bool psuyg_parse_iout_reply(const uint8_t *rx, size_t rx_len, uint32_t *ma_out);   /* raw/100 A, in mA */
bool psuyg_parse_vin_reply(const uint8_t *rx, size_t rx_len, uint16_t *dv_out);    /* raw/100 V, in 0.1 V */
/* Output power as stock computes it: VOUT x IOUT (calibration gain 1.0, offset 0, no board offset on the HQ01) */
float mm40t_psu_power_w(uint16_t vout_mv, uint32_t iout_ma);
/* Estimate used only when IOUT cannot be read (labelled "estimated" in the API). 0 W when the board is off. */
float mm40t_estimate_power_w(float freq_mhz, uint16_t volt_mv, bool board_running);
/* A pool counts as configured when it has a URL and a user that is not the built-in placeholder */
bool mm40t_pool_is_configured(const char *url, const char *user);
/* ---- Stock Magic Miner pool carry-over (pure checks; the NVS work is in mm40t_power.c) ----
 * Stock keeps its pools in NVS namespace "main": stratum_url/_user/_pass/_cert (string), stratum_port/_diff/_tls/
 * _xnsub/_dcd (u16; stock stores its booleans as u16), and the same set as fb_* for the second pool. */
typedef enum {
    MM40T_STOCKPOOL_OK = 0,
    MM40T_STOCKPOOL_NONE,       /* url or user missing/empty, or the user is the placeholder: nothing to carry over */
    MM40T_STOCKPOOL_BAD_URL,    /* not a plain host name (path, spaces, host:port, quotes, too long) */
    MM40T_STOCKPOOL_BAD_PORT,
    MM40T_STOCKPOOL_BAD_USER,
    MM40T_STOCKPOOL_BAD_PASS,
    MM40T_STOCKPOOL_BAD_TLS,    /* stock mode we cannot map (only 0 off, 1 bundled CA, 2 custom CA exist here) */
    MM40T_STOCKPOOL_BAD_CERT    /* custom-CA mode without a usable certificate */
} mm40t_stockpool_result_t;
#define MM40T_STOCKPOOL_HOST_MAX 253
#define MM40T_STOCKPOOL_USER_MAX 255   /* limits of the Costean pool JSON validator */
#define MM40T_STOCKPOOL_PASS_MAX 255
#define MM40T_STOCKPOOL_CERT_MAX 3000
/* Checks one stock pool. NULL url/user/pass/cert mean "key not present". On MM40T_STOCKPOOL_OK, url_out holds the host
 * with any stratum+tcp:// / ssl:// style prefix and surrounding blanks removed (url_out_size >= 254). Nothing is logged. */
mm40t_stockpool_result_t mm40t_stock_pool_check(const char *url, uint16_t port, const char *user, const char *pass,
                                                uint16_t tls, const char *cert, char *url_out, size_t url_out_size);
/* Display/API rounding helpers */
float mm40t_round_to(float v, int decimals);
float mm40t_clamp_error_pct(float v);

/* ---- Safety supervisor ---- */
typedef enum {
    MM40T_STATE_OFF = 0,        /* PSU off, waiting for init */
    MM40T_STATE_RUNNING,
    MM40T_STATE_COOLING,        /* overheat trip: PSU off, fans 100 %, waiting */
    MM40T_STATE_FAULT,          /* latched: PSU off until reboot (or explicit clear) */
} mm40t_state_t;

typedef enum {
    MM40T_TRIP_NONE = 0,
    MM40T_TRIP_ASIC_HOT,
    MM40T_TRIP_BOARD_HOT,
    MM40T_TRIP_PSU_READ,
    MM40T_TRIP_VREADBACK,
    MM40T_TRIP_FAN,
    MM40T_TRIP_CHIP_COUNT,
    MM40T_TRIP_INIT,
    MM40T_TRIP_SENSOR,
    MM40T_TRIP_OVERCURRENT,
    MM40T_TRIP_PSU_OFF_FAIL,    /* 40t.17: shutdown could not confirm the hashboard rail is off */
} mm40t_trip_t;

const char *mm40t_trip_string(mm40t_trip_t t);
/* true for the two over-temperature trips (ASIC > 80 C, board > 105 C): the only ones that go to COOLING and restart */
bool mm40t_trip_is_thermal(mm40t_trip_t t);

typedef struct {
    float asic_max_c;      /* hottest ASIC reading; NAN/negative = unavailable */
    float board_c;         /* second sensor (TMP1075); NAN/negative = unavailable */
    bool psu_read_ok;
    uint16_t vout_mv;      /* PSU readback */
    bool iout_valid;       /* IOUT read worked this second */
    uint32_t iout_ma;      /* PSU output current */
    uint16_t fan_rpm;      /* tach 1 (GPIO2) */
    uint16_t fan2_rpm;     /* tach 2 (GPIO3) */
    uint8_t fan_duty_pct;
    bool clock_idle;       /* 40t.17: clock held at 50 MHz (idle, waiting for a pool): an overheat trip here takes no -25 MHz step */
} mm40t_sample_t;

typedef struct {
    mm40t_state_t state;
    mm40t_trip_t last_trip;
    float run_freq;        /* frequency we run (or restart) at */
    uint16_t run_mv;
    uint16_t set_mv;       /* what the PSU was told (for readback check) */
    int cool_ok_checks;
    int psu_err_count;
    int vbad_count;
    int fan_bad_count;
    int asic_bad_count;
    int board_bad_count;
    int iout_bad_count;
    uint32_t trips;
    int settle_left;       /* 40t.17: samples left in the start-up settle window (set by on_started) */
    int asic_hot_count;    /* 40t.17: consecutive ASIC > 80 C samples inside the window */
    bool freq_stepped;     /* 40t.17: the last overheat trip lowered run_freq (only then is it saved) */
} mm40t_safety_t;

typedef enum {
    MM40T_ACT_NONE = 0,
    MM40T_ACT_SHUTDOWN_COOL,   /* ramp down, PSU off, fans 100 %, start cooling checks every 5 s */
    MM40T_ACT_SHUTDOWN_FAULT,  /* ramp down, PSU off, fans 100 %, latch */
    MM40T_ACT_RESTART,         /* cooled down: restart at run_freq/run_mv */
} mm40t_action_t;

void mm40t_safety_init(mm40t_safety_t *s, float freq, uint16_t mv);
/* Called after PSU on + chip enumeration. Refuses to run with fewer than 30 chips. */
mm40t_action_t mm40t_safety_on_started(mm40t_safety_t *s, int chips_found);
/* One running sample (every ~1-2 s). */
mm40t_action_t mm40t_safety_running_sample(mm40t_safety_t *s, const mm40t_sample_t *x);
/* One cooling check (every 5 s while COOLING). */
mm40t_action_t mm40t_safety_cooling_check(mm40t_safety_t *s, float asic_max_c, float board_c);
/* Overheat restart frequency: old - 25 MHz, never below 400, on the grid */
float mm40t_overheat_restart_freq(float old_mhz);
/* True when the readback is within +-3 % of the set point */
bool mm40t_vreadback_ok(uint16_t set_mv, uint16_t read_mv);

/* ---- 40t.17: safe shutdown (pure parts; the power task does the hardware steps) ----
 * REQUESTED -> RAMPING (clock to 50 MHz, voltage down in 100 mV steps to the 10500 mV floor) -> RAIL_OFF (chips in reset,
 * PSU OFF, readback must fall below 1.5 V) -> COOLING (fans 100 % until <= 45 C, 10 s..180 s) -> SAFE (fans at the 25 %
 * minimum, "SAFE TO UNPLUG", clean-off marker in NVS). FAILED = the rail could not be confirmed off (latched FAULT).
 * While any phase other than NONE is set the hashboard never restarts by itself; a normal restart brings it back. */
typedef enum {
    MM40T_SD_NONE = 0,
    MM40T_SD_REQUESTED,
    MM40T_SD_RAMPING,
    MM40T_SD_RAIL_OFF,
    MM40T_SD_COOLING,
    MM40T_SD_SAFE,
    MM40T_SD_FAILED,
} mm40t_sd_phase_t;
const char *mm40t_sd_phase_key(mm40t_sd_phase_t p);     /* "none" "requested" "ramping" "rail_off" "cooling" "safe" "failed" */
/* Next voltage on the way down (MM40T_SD_VSTEP_MV steps, never below MM40T_VOLT_MIN_MV); returns cur when no step is left.
 * A value above the clamp comes back as the clamp, a value at or below the floor (or 0 = off) comes back unchanged: the
 * ramp never steps up and never asks the PSU for anything outside the limits. */
uint16_t mm40t_sd_next_mv(uint16_t cur_mv);
int mm40t_sd_ramp_steps(uint16_t from_mv);               /* how many steps mm40t_sd_next_mv takes from from_mv */
bool mm40t_sd_rail_is_off(bool psu_read_ok, uint16_t vout_mv);   /* readable AND below MM40T_SD_RAIL_OFF_MV */
/* 40t.18: what one VOUT read says about the rail after the OFF command */
typedef enum { MM40T_RAIL_OFF = 0, MM40T_RAIL_ON, MM40T_RAIL_NO_ANSWER } mm40t_rail_t;
mm40t_rail_t mm40t_rail_check(bool xfer_ok, psuyg_vout_kind_t kind, uint16_t vout_mv);
/* Polls the rail after OFF: the last MM40T_SD_OFF_CONFIRM_READS answers must all be "off"; any "on" means on. */
typedef struct { uint8_t off_run; bool saw_on; } mm40t_off_poll_t;
void mm40t_off_poll_init(mm40t_off_poll_t *p);
mm40t_rail_t mm40t_off_poll_add(mm40t_off_poll_t *p, mm40t_rail_t r);   /* verdict so far */
/* One cooling check after the rail is off: SAFE once cooled_ms >= MIN and the board is valid and <= 45 C and the ASIC is
 * unreadable (normal with the rail off) or <= 45 C; SAFE anyway at MAX; otherwise COOLING. */
mm40t_sd_phase_t mm40t_sd_cool_step(float asic_c, float board_c, uint32_t cooled_ms);
int mm40t_sd_fan_pct(mm40t_sd_phase_t p);                /* fan override: -1 none, 100 while shutting down/failed, 25 when safe */
/* 40t.1 (restarted numbering): rail watch while cooling / safe after a shutdown. 40t.18 latched the FAULT on the first
 * RAIL_ON, and the power task fed it the VOUT read taken at the top of the loop, BEFORE the ~10 s sd_begin ran (hardware test,
 * Dec 17: 10980 mV from before the shutdown -> false "Shutdown: PSU did not switch off"). Rules now:
 *   - a reading taken before the cooling phase began (read_us < cool_start_us) is stale: ignored, never latches
 *   - a fresh RAIL_ON (>= 1.5 V) counts; MM40T_SD_COOL_ON_CONFIRM fresh ON readings in a row latch the FAULT
 *   - a fresh OFF answer resets the count; a missing answer neither counts nor resets, and never latches */
#define MM40T_SD_COOL_ON_CONFIRM 2
typedef struct { uint8_t on_run; } mm40t_sd_cool_watch_t;
void mm40t_sd_cool_watch_init(mm40t_sd_cool_watch_t *w);
bool mm40t_sd_cool_watch_add(mm40t_sd_cool_watch_t *w, mm40t_rail_t rail, int64_t read_us, int64_t cool_start_us);   /* true = latch FAULT */

/* Ramp planning: next frequency step from cur toward target on the 6.25 MHz grid (returns target when close) */
float mm40t_ramp_next(float cur, float target);

#ifdef __cplusplus
}
#endif

/* ---- Performance Configuration (Power & Tuning tab) ---- */
typedef struct {
    float freq_mhz;
    uint16_t volt_mv;
    uint8_t temp_target;
    bool fan_auto;
    uint8_t fan_manual_pct;
    char hostname[33];
} mm40t_perf_t;

typedef struct {
    bool has_profile; int profile;          /* mm40t_profile_t */
    bool has_freq; float freq_mhz;          /* Custom only (or implies Custom) */
    bool has_volt; int volt_mv;
    bool has_temp; int temp_target;
    bool has_fan_auto; bool fan_auto;
    bool has_fan_manual; int fan_manual_pct;
    bool has_hostname; const char *hostname;
} mm40t_perf_req_t;

/* Applies a request to the current settings. All-or-nothing: on error *out is untouched and the message says why.
 * Selecting a stock profile sets its frequency, voltage AND target temperature (an explicit temp in the same request
 * wins). Custom keeps the current values unless frequency/voltage are given, and they must be inside the clamp. */
mm40t_err_t mm40t_perf_apply(const mm40t_perf_t *cur, const mm40t_perf_req_t *req, mm40t_perf_t *out);
