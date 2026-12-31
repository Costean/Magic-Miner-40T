#include "mm40t_power.h"
#include "mm40t_chips.h"

#include <math.h>
#include <string.h>
#include <stdlib.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "nvs.h"
#include "cJSON.h"
#include "system.h"
#include "sv2_protocol.h"

#include "global_state.h"
#include "nvs_config.h"
#include "vcore.h"
#include "thermal.h"
#include "TMP1075.h"
#include "EMC2103.h"
#include "PSUYG.h"
#include "asic.h"
#include "asic_init.h"
#include "asic_reset.h"
#include "i2c_bitaxe.h"
#include "power_management_task.h"
#include <errno.h>
#include <fcntl.h>
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "connect.h"
#include "pool_split.h"
#include "mm40t_standby.h"
#include "mm40t_failover.h"
#include "costean/costean_core.h"
#include "costean/boot_guard.h"
#include "costean/event_log.h"

static const char *TAG = "mm40t_power";

/* 40t.18: the overheat_mode flag drives the fans (NVS) and is reported by /api/system/info (RAM copy). On the 40T the
 * stock power task that copies NVS into RAM does not run, so keep both in step here. */
static GlobalState *s_gs;
static void set_overheat_flag(bool on)
{
    nvs_config_set_bool(NVS_CONFIG_OVERHEAT_MODE, on);
    if (s_gs) s_gs->SYSTEM_MODULE.overheat_mode = on;
}


#define MM40T_POLL_MS 1000
#define MM40T_NVS_FLAG_INIT "mm40t_init"   /* u8 in namespace "main": our first boot done */
#define MM40T_NVS_CLEAN_OFF "mm40t_clean"   /* 40t.17, u8 in "main": 1 = the last power-off came after a finished shutdown */

static mm40t_safety_t s_safety;
static mm40t_probe_t s_probe;
static volatile bool s_task_owns_power;
static volatile bool s_idle_hold;        /* board powered and enumerated, clock held at 50 MHz until a pool is ready */
static volatile bool s_held_no_pool;     /* boot found no configured pool: PSU stays OFF until one is saved */
static volatile bool s_psu_off_confirmed = true;
/* 40t.17 safe shutdown */
static volatile bool s_sd_request;
static volatile mm40t_sd_phase_t s_sd_phase = MM40T_SD_NONE;
static int64_t s_sd_cool_start_us;
static mm40t_sd_cool_watch_t s_sd_watch;  /* 40t.1: fresh ON readings seen while cooling / safe */
static volatile uint16_t s_sd_rail_mv;
static volatile uint32_t s_sd_cool_s;
static int s_last_off = -1;              /* -1 unknown (no marker yet), 0 not clean, 1 clean */
/* 40t.3 scheduled standby (mm40t_standby.h) */
#define MM40T_NVS_SB_MARK "mm40t_stby"     /* u8 in "main": 1 = the schedule's last decision was standby (boot held) */
#define MM40T_NVS_SB_OVR  "mm40t_sbov"     /* u8 in "main": 1 = one-shot "Start mining" inside a standby window */
_Static_assert((int) MM40T_SD_SAFE == (int) MM40T_SB_SD_SAFE && (int) MM40T_SD_FAILED == (int) MM40T_SB_SD_FAILED, "standby phase numbers");
static mm40t_sb_t s_sb;
static bool s_sb_marker_nvs;             /* what NVS holds now */
static volatile bool s_sb_manual_req;    /* HTTP task: a shutdown by hand was asked for */
static costean_power_sched_t s_sb_ps;    /* last schedule snapshot (API / LCD) */
/* 40t.4 failover auto-reboot (mm40t_failover.h) */
#define MM40T_NVS_FO_MIN "mm40t_foreb"   /* u16 in "main": 0 = Off, 5..1440 min (default 30) */
static mm40t_fo_t s_fo;
static volatile uint16_t s_fo_reboot_min = MM40T_FO_DEFAULT_MIN;
static volatile bool s_fo_probe_running;
static volatile bool s_fo_probe_done;
static volatile bool s_fo_probe_ok;
static volatile uint32_t s_fo_probe_gen;
static volatile uint32_t s_fo_probe_done_gen;
/* 40t.5 scheduled performance profiles + saved Custom profile (mm40t_sched_profile.h) */
#define MM40T_NVS_CUST_SET  "mm40t_cset"  /* u8 in "main": 1 = saved Custom profile present */
#define MM40T_NVS_CUST_FREQ "mm40t_cfrq"  /* u16 in "main": freq_mhz * 4 (exact for 6.25 MHz grid) */
#define MM40T_NVS_CUST_VOLT "mm40t_cmv"   /* u16 in "main": voltage in mV */
static portMUX_TYPE s_sp_mux = portMUX_INITIALIZER_UNLOCKED;
static mm40t_custom_profile_t s_custom;
static mm40t_sp_state_t s_sp;
static volatile bool s_sp_manual_req;     /* HTTP task: user saved a manual profile/freq/volt change */
static char s_sp_win_name[20];
static int64_t s_sp_next_change_local;

const mm40t_safety_t *mm40t_safety_state(void) { return &s_safety; }
const mm40t_probe_t *mm40t_probe_result(void) { return &s_probe; }

const char *mm40t_state_string(void)
{
    switch (s_safety.state) {
    case MM40T_STATE_OFF: return "off";
    case MM40T_STATE_RUNNING: return "running";
    case MM40T_STATE_COOLING: return "cooling";
    case MM40T_STATE_FAULT: return "fault";
    }
    return "?";
}

/* What the hashboard is doing, for the API/UI/LCD ("running" only when the clock is at the profile frequency). */
const char *mm40t_hashboard_string(void)
{
    if (s_safety.state == MM40T_STATE_FAULT) return "fault";
    if (s_sb.mode == MM40T_SB_HOLD && s_sd_phase == MM40T_SD_NONE) return "off: scheduled standby (waiting for the clock)";
    if (s_sb.mode == MM40T_SB_STANDBY && s_sd_phase == MM40T_SD_SAFE) return "off: scheduled standby";
    if (s_sd_phase == MM40T_SD_SAFE) return "off: safe to unplug";
    if (s_sd_phase != MM40T_SD_NONE) return "shutting down";
    if (s_safety.state == MM40T_STATE_COOLING) return "cooling";
    if (s_held_no_pool) return "off: no pool configured";
    if (s_safety.state == MM40T_STATE_RUNNING) return s_idle_hold ? "idle: waiting for a pool" : "running";
    return "off";
}

/* One start-up line with the real 40T profile and trips (the Bitaxe tuner's 68 C / 90 C / 27 W do not apply here). */
void mm40t_log_started(void)
{
    static const char *names[] = {"Power Saving", "Balanced", "Performance", "Custom"};
    float f = nvs_config_get_float(NVS_CONFIG_ASIC_FREQUENCY);
    uint16_t mv = nvs_config_get_u16(NVS_CONFIG_ASIC_VOLTAGE);
    ESP_LOGI(TAG, "Profile %s: %.0f MHz / %u mV, target %u C, auto-tune off; trips %.0f C chip / %.0f C board; Bitaxe governor power limit disabled (40T safety layer)",
             names[mm40t_profile_match(f, mv)], f, mv, nvs_config_get_u16(NVS_CONFIG_TEMP_TARGET),
             (double) MM40T_TRIP_ASIC_C, (double) MM40T_TRIP_BOARD_C);
}

/* ---------------- settings ---------------- */

static void apply_profile_defaults(void)
{
    const mm40t_profile_info_t *p = mm40t_profile_info(MM40T_PROFILE_POWER_SAVING);
    nvs_config_set_float(NVS_CONFIG_ASIC_FREQUENCY, p->freq_mhz);
    nvs_config_set_u16(NVS_CONFIG_ASIC_VOLTAGE, p->volt_mv);
    nvs_config_set_u16(NVS_CONFIG_TEMP_TARGET, p->temp_target);
    nvs_config_set_bool(NVS_CONFIG_AUTO_FAN_SPEED, true);
    set_overheat_flag(false);
}

/* Copy one stock string key to ours, only when ours is unset. The value is never logged. */
static void migrate_str(nvs_handle_t h, const char *stock_key, NvsConfigKey ours)
{
    size_t len = 0;
    if (nvs_get_str(h, stock_key, NULL, &len) != ESP_OK || len <= 1 || len > 128) return;
    char *mine = nvs_config_get_string(ours);
    bool unset = !mine || !mine[0];
    free(mine);
    if (!unset) return;
    char *v = calloc(1, len);
    if (!v) return;
    if (nvs_get_str(h, stock_key, v, &len) == ESP_OK) {
        nvs_config_set_string(ours, v);
        ESP_LOGI(TAG, "Kept stock setting '%s'", stock_key);
    }
    memset(v, 0, len);
    free(v);
}

/* ---------------- stock pool carry-over ---------------- */

/* Stock NVS key names of one pool (namespace "main"). Strings and u16 only; stock stores its booleans as u16. */
typedef struct {
    const char *url, *port, *user, *pass, *diff, *xnsub, *tls, *cert, *dcd;
} stock_pool_keys_t;
static const stock_pool_keys_t STOCK_PRIMARY = {"stratum_url", "stratum_port", "stratum_user", "stratum_pass", "stratum_diff", "stratum_xnsub", "stratum_tls", "stratum_cert", "stratum_dcd"};
static const stock_pool_keys_t STOCK_FALLBACK = {"fb_url", "fb_port", "fb_user", "fb_pass", "fb_diff", "fb_xnsub", "fb_tls", "fb_cert", "fb_dcd"};

/* malloc'd copy of a stock string, or NULL when missing, empty or longer than max. Read only; never logged. */
static char *stock_get_str(nvs_handle_t h, const char *key, size_t max)
{
    size_t len = 0;
    if (nvs_get_str(h, key, NULL, &len) != ESP_OK || len <= 1 || len > max + 1) return NULL;
    char *v = calloc(1, len);
    if (!v) return NULL;
    if (nvs_get_str(h, key, v, &len) != ESP_OK) { free(v); return NULL; }
    return v;
}

static uint16_t stock_get_u16(nvs_handle_t h, const char *key, uint16_t def)
{
    uint16_t v;
    return nvs_get_u16(h, key, &v) == ESP_OK ? v : def;
}

static bool stock_get_bool(nvs_handle_t h, const char *key, bool def)
{
    uint16_t v16; uint8_t v8;
    if (nvs_get_u16(h, key, &v16) == ESP_OK) return v16 != 0;
    if (nvs_get_u8(h, key, &v8) == ESP_OK) return v8 != 0;
    return def;
}

static void wipe_free(char *p)
{
    if (!p) return;
    memset(p, 0, strlen(p));
    free(p);
}

/* True when pool slot idx already holds a usable pool (URL + non-placeholder user) in our own settings. */
static bool our_slot_configured(int idx)
{
    char *js = nvs_config_get_string_indexed(NVS_CONFIG_POOL, idx);
    bool configured = false;
    if (js && js[0]) {
        cJSON *j = cJSON_Parse(js);
        if (j) {
            const cJSON *u = cJSON_GetObjectItem(j, "stratumURL");
            const cJSON *w = cJSON_GetObjectItem(j, "stratumUser");
            configured = cJSON_IsString(u) && cJSON_IsString(w) && mm40t_pool_is_configured(u->valuestring, w->valuestring);
            cJSON_Delete(j);
        }
    }
    wipe_free(js);
    return configured;
}

/* Copy one stock pool into our pool slot idx. Reads stock keys only (never writes or erases them). Logs no value. */
static bool carry_stock_pool(nvs_handle_t h, const stock_pool_keys_t *k, int idx, const char *what)
{
    char *url = stock_get_str(h, k->url, 3999), *user = stock_get_str(h, k->user, 3999);
    char *pass = stock_get_str(h, k->pass, 3999), *cert = stock_get_str(h, k->cert, 3999);
    uint16_t port = stock_get_u16(h, k->port, 3333);   /* stock default when the key was never written */
    uint16_t tls = stock_get_u16(h, k->tls, 0);
    char host[MM40T_STOCKPOOL_HOST_MAX + 1];
    mm40t_stockpool_result_t r = mm40t_stock_pool_check(url, port, user, pass, tls, cert, host, sizeof host);
    bool ok = false;
    if (r == MM40T_STOCKPOOL_OK) {
        cJSON *j = cJSON_CreateObject();
        if (j) {
            cJSON_AddStringToObject(j, "stratumProtocol", STRATUM_V1);
            cJSON_AddStringToObject(j, "stratumURL", host);
            cJSON_AddNumberToObject(j, "stratumPort", port);
            cJSON_AddStringToObject(j, "stratumUser", user);
            cJSON_AddStringToObject(j, "stratumPassword", pass ? pass : "");
            cJSON_AddNumberToObject(j, "stratumSuggestedDifficulty", stock_get_u16(h, k->diff, CONFIG_STRATUM_DIFFICULTY));
            cJSON_AddBoolToObject(j, "stratumExtranonceSubscribe", stock_get_bool(h, k->xnsub, false));
            cJSON_AddNumberToObject(j, "stratumTLS", tls);
            cJSON_AddStringToObject(j, "stratumCert", tls == 2 ? cert : "");
            cJSON_AddStringToObject(j, "stratumV2ChannelType", SV2_CHANNEL_TYPE_EXTENDED);
            cJSON_AddStringToObject(j, "stratumV2AuthorityPubkey", "");
            cJSON_AddBoolToObject(j, "stratumDecodeCoinbase", stock_get_bool(h, k->dcd, true));
            char *js = cJSON_PrintUnformatted(j);
            if (js) {
                nvs_config_set_string_indexed(NVS_CONFIG_POOL, idx, js);   /* updates the in-memory copy at once, flash write is queued */
                wipe_free(js);
                ok = true;
            }
            cJSON_Delete(j);
        }
    }
    if (ok) ESP_LOGI(TAG, "First boot over stock: carried the stock %s pool into pool slot %d (stock keys left untouched)", what, idx + 1);
    else if (r != MM40T_STOCKPOOL_NONE) ESP_LOGW(TAG, "First boot over stock: the stock %s pool was not carried over (check code %d); set it in the web UI", what, (int) r);
    wipe_free(url); wipe_free(user); wipe_free(pass); wipe_free(cert);
    memset(host, 0, sizeof host);
    return ok;
}

/* First Costean OS boot over stock only (mm40t_init not yet set): copy stock's primary pool into pool slot 1 and its
 * fallback pool into slot 2, but only into slots that still hold the built-in placeholder, so a pool someone already
 * saved is never replaced. Must run after nvs_config_init() (which creates the placeholder pool_1/pool_2 and fills the
 * settings cache) and BEFORE SYSTEM_init_system(), which loads the pools into GlobalState. Stock's own keys are only read. */
void mm40t_stock_pool_migrate(void)
{
    nvs_handle_t h;
    if (nvs_open("main", NVS_READONLY, &h) != ESP_OK) return;
    uint8_t done = 0;
    nvs_get_u8(h, MM40T_NVS_FLAG_INIT, &done);
    if (!done && !our_slot_configured(0)) {
        if (carry_stock_pool(h, &STOCK_PRIMARY, 0, "primary") && !our_slot_configured(1)) {
            carry_stock_pool(h, &STOCK_FALLBACK, 1, "fallback");
        }
    }
    nvs_close(h);
}

void mm40t_settings_boot(GlobalState *gs)
{
        nvs_handle_t h;
    uint8_t done = 0;
    if (nvs_open("main", NVS_READWRITE, &h) == ESP_OK) {
        nvs_get_u8(h, MM40T_NVS_FLAG_INIT, &done);
        if (!done) {
            ESP_LOGW(TAG, "First Costean OS boot on this 40T: Power Saving 500 MHz / 11000 mV, 65 C, auto fan");
            migrate_str(h, "wifi_ssid", NVS_CONFIG_WIFI_SSID);
            migrate_str(h, "wifi_pass", NVS_CONFIG_WIFI_PASS);
            migrate_str(h, "hostname", NVS_CONFIG_HOSTNAME);
            apply_profile_defaults();
            nvs_set_u8(h, MM40T_NVS_FLAG_INIT, 1);
            nvs_commit(h);
        }
        nvs_close(h);
    }
    /* Re-validate on every boot: a bad or foreign value never reaches the hardware. */
    float f = nvs_config_get_float(NVS_CONFIG_ASIC_FREQUENCY);
    uint16_t mv = nvs_config_get_u16(NVS_CONFIG_ASIC_VOLTAGE);
    if (mm40t_validate_freq(f) != MM40T_OK || mm40t_validate_volt(mv) != MM40T_OK) {
        ESP_LOGW(TAG, "Saved operating point %.2f MHz / %u mV is outside the limits: back to Power Saving", f, mv);
        apply_profile_defaults();
    }
    int t = nvs_config_get_u16(NVS_CONFIG_TEMP_TARGET);
    if (mm40t_validate_temp_target(t) != MM40T_OK) nvs_config_set_u16(NVS_CONFIG_TEMP_TARGET, mm40t_clamp_temp_target(t));
    int fan = nvs_config_get_u16(NVS_CONFIG_MANUAL_FAN_SPEED);
    if (mm40t_validate_fan_manual(fan) != MM40T_OK) nvs_config_set_u16(NVS_CONFIG_MANUAL_FAN_SPEED, mm40t_clamp_fan_manual(fan));
    if (nvs_config_get_u16(NVS_CONFIG_MIN_FAN_SPEED) < MM40T_FAN_MANUAL_MIN) nvs_config_set_u16(NVS_CONFIG_MIN_FAN_SPEED, MM40T_FAN_MANUAL_MIN);
    /* A previous overheat/fault never carries over a reboot with the PSU on: we start OFF and re-check.
     * 40t.18: also the RAM copy. SYSTEM_init_system() read the persisted flag into SYSTEM_MODULE.overheat_mode before
     * this point ("Initial overheat_mode value: 1"), and on the 40T the stock power task that would refresh it does not
     * run, so the stale 1 stayed in /api/system/info and triggered the costean "stock overheat" handler. */
    s_gs = gs;
    set_overheat_flag(false);
    /* 40t.17: was the last power-off a finished shutdown? Read the marker, then arm it as "not clean" for this run. */
    if (nvs_open("main", NVS_READWRITE, &h) == ESP_OK) {
        uint8_t clean = 0;
        esp_err_t e = nvs_get_u8(h, MM40T_NVS_CLEAN_OFF, &clean);
        s_last_off = e == ESP_OK ? (clean == 1) : -1;
        if (e != ESP_OK || clean != 0) { nvs_set_u8(h, MM40T_NVS_CLEAN_OFF, 0); nvs_commit(h); }
        nvs_close(h);
    }
    /* 40t.3: scheduled standby marker and the one-shot "Start mining" flag (erased here: it never survives a 2nd boot) */
    uint8_t sb_mark = 0, sb_ovr = 0;
    if (nvs_open("main", NVS_READWRITE, &h) == ESP_OK) {
        nvs_get_u8(h, MM40T_NVS_SB_MARK, &sb_mark);
        if (nvs_get_u8(h, MM40T_NVS_SB_OVR, &sb_ovr) == ESP_OK) { nvs_erase_key(h, MM40T_NVS_SB_OVR); nvs_commit(h); }
        nvs_close(h);
    }
    s_sb_marker_nvs = sb_mark == 1;
    mm40t_sb_boot(&s_sb, sb_mark == 1, sb_ovr == 1, esp_timer_get_time() / 1000);
    /* 40t.4: failover auto-reboot setting (default 30 min, 0 = Off) */
    uint16_t fo_min = MM40T_FO_DEFAULT_MIN;
    if (nvs_open("main", NVS_READONLY, &h) == ESP_OK) {
        uint16_t saved = 0;
        if (nvs_get_u16(h, MM40T_NVS_FO_MIN, &saved) == ESP_OK && mm40t_fo_valid_min(saved)) fo_min = saved;
        nvs_close(h);
    }
    s_fo_reboot_min = fo_min;
    mm40t_fo_init(&s_fo);
    /* 40t.5: load saved Custom profile (stored separately from active baseline) */
    mm40t_custom_profile_t cust = { .saved = false, .freq_mhz = 0, .volt_mv = 0 };
    if (nvs_open("main", NVS_READONLY, &h) == ESP_OK) {
        uint8_t cset = 0;
        uint16_t cfrq4 = 0, cmv = 0;
        if (nvs_get_u8(h, MM40T_NVS_CUST_SET, &cset) == ESP_OK && cset == 1
            && nvs_get_u16(h, MM40T_NVS_CUST_FREQ, &cfrq4) == ESP_OK
            && nvs_get_u16(h, MM40T_NVS_CUST_VOLT, &cmv) == ESP_OK) {
            float cf = mm40t_clamp_freq((float) cfrq4 / 4.0f);
            uint16_t cv = mm40t_clamp_volt_mv((int) cmv);
            if (mm40t_validate_freq(cf) == MM40T_OK && mm40t_validate_volt(cv) == MM40T_OK) {
                cust.saved = true;
                cust.freq_mhz = cf;
                cust.volt_mv = cv;
            }
        }
        nvs_close(h);
    }
    taskENTER_CRITICAL(&s_sp_mux);
    s_custom = cust;
    mm40t_sp_init(&s_sp, nvs_config_get_float(NVS_CONFIG_ASIC_FREQUENCY), nvs_config_get_u16(NVS_CONFIG_ASIC_VOLTAGE));
    taskEXIT_CRITICAL(&s_sp_mux);
    if (cust.saved) ESP_LOGI(TAG, "Saved Custom profile: %.2f MHz / %u mV", cust.freq_mhz, (unsigned) cust.volt_mv);
    if (sb_ovr == 1) ESP_LOGW(TAG, "Start mining was pressed: a standby window active now is overridden until it ends");
    else if (sb_mark == 1) ESP_LOGW(TAG, "Booting inside scheduled standby: the hashboard stays OFF until the clock says the window has ended");
    if (s_last_off == 1) ESP_LOGI(TAG, "Last power-off came after a finished shutdown (clean)");
    else if (s_last_off == 0) ESP_LOGW(TAG, "Last power-off was not a finished shutdown (power cut, unplugged or reset while running)");
}

static void sd_mark_clean(void)
{
    nvs_handle_t h;
    if (nvs_open("main", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, MM40T_NVS_CLEAN_OFF, 1);
    nvs_commit(h);
    nvs_close(h);
}

/* ---------------- read-only bus probe ---------------- */

void mm40t_probe_buses(GlobalState *gs)
{
    memset(&s_probe, 0, sizeof(s_probe));
    i2c_master_bus_handle_t b0 = NULL;
    if (i2c_bitaxe_get_master_bus_handle(&b0) == ESP_OK && b0) {
        s_probe.bus0_emc2103 = i2c_master_probe(b0, EMC2103_I2CADDR_DEFAULT, 50) == ESP_OK;
        s_probe.bus0_tmp1075a = i2c_master_probe(b0, TMP1075_address(0), 50) == ESP_OK;   /* HQ01: 0x48 (stock board sensor) */
        s_probe.bus0_tmp1075b = i2c_master_probe(b0, TMP1075_address(1), 50) == ESP_OK;   /* HQ01: 0x49 (optional) */
    }
    if (PSUYG_bus()) {
        s_probe.bus1_emc2103 = PSUYG_probe_bus1(EMC2103_I2CADDR_DEFAULT) == ESP_OK;
        s_probe.bus1_tmp1075a = PSUYG_probe_bus1(TMP1075_address(0)) == ESP_OK;
        s_probe.bus1_tmp1075b = PSUYG_probe_bus1(TMP1075_address(1)) == ESP_OK;
        s_probe.bus1_psu = PSUYG_probe_bus1(PSUYG_I2C_ADDR) == ESP_OK;
    }
    s_probe.thermal_on_expected_bus = s_probe.bus0_emc2103 && (s_probe.bus0_tmp1075a || s_probe.bus0_tmp1075b);
    ESP_LOGI(TAG, "I2C probe bus0: EMC2103=%d TMP1075 0x%02X=%d 0x%02X=%d | bus1: EMC2103=%d TMP1075=%d/%d PSU(0x01)=%d",
             s_probe.bus0_emc2103, TMP1075_address(0), s_probe.bus0_tmp1075a, TMP1075_address(1), s_probe.bus0_tmp1075b,
             s_probe.bus1_emc2103, s_probe.bus1_tmp1075a, s_probe.bus1_tmp1075b, s_probe.bus1_psu);
    if (!s_probe.thermal_on_expected_bus) {
        ESP_LOGE(TAG, "EMC2103 or the board TMP1075 (0x%02X/0x%02X) not found on I2C bus 0: sensor layout differs from this build. Mining disabled.", TMP1075_address(0), TMP1075_address(1));
        s_safety.state = MM40T_STATE_FAULT;
        s_safety.last_trip = MM40T_TRIP_SENSOR;
        gs->SYSTEM_MODULE.hardware_fault = true;
        snprintf(gs->SYSTEM_MODULE.hardware_fault_msg, sizeof(gs->SYSTEM_MODULE.hardware_fault_msg),
                 "%s missing on I2C bus 0. No mining", s_probe.bus0_emc2103 ? "TMP1075" : "EMC2103");
    }
}

/* ---------------- power path ---------------- */

/* Board temperature for the 105 C trip: max of the TMP1075s that answered the boot probe (0x48 is the one stock
 * reads; 0x49 counts only if fitted). NAN when none of them can be read: never a made-up number. */
static float board_temp(void)
{
    float best = NAN, t;
    if (s_probe.bus0_tmp1075a && TMP1075_read_checked(0, &t) == ESP_OK && t > -40 && t < 200) best = t;
    if (s_probe.bus0_tmp1075b && TMP1075_read_checked(1, &t) == ESP_OK && t > -40 && t < 200 && !(t <= best)) best = t;
    return best;
}

/* ASIC temperature for the 80 C trip: EMC2103 diode 1 (the only diode wired on HQ01). NAN on any read failure. */
static float asic_max_temp(GlobalState *gs)
{
    float t;
    if (!gs->ASIC_initalized || EMC2103_read_temp1_checked(&t) != ESP_OK || !(t > -40 && t < 200)) return NAN;
    return t;
}

/* 40t.18: one classified rail read. *mv is 0 unless the PSU sent a voltage. */
static mm40t_rail_t rail_read(uint16_t *mv)
{
    uint16_t v = 0;
    psuyg_vout_kind_t k = PSUYG_VOUT_BAD;
    esp_err_t e = PSUYG_read_vout(&v, &k);
    if (mv) *mv = e == ESP_OK ? v : 0;
    return mm40t_rail_check(e == ESP_OK || e == ESP_ERR_INVALID_RESPONSE, e == ESP_OK ? k : PSUYG_VOUT_BAD, v);
}

/* After the OFF command the PSU output must fall. Poll the readback (up to 3 s) and say what happened: this is the
 * evidence for whether the stock OFF command (0x85, payload 01 02) really cuts the output on this PSU. */
static bool psu_wait_output_low(void)
{
    /* 40t.18: poll for 3 s. Off = a voltage below 1.5 V or the PSU's output-off reply, MM40T_SD_OFF_CONFIRM_READS in a
     * row. The old loop kept the last good reading in v, so failed reads were reported as the stale 10500 mV. */
    mm40t_off_poll_t p;
    mm40t_off_poll_init(&p);
    mm40t_rail_t verdict = MM40T_RAIL_NO_ANSWER, last = MM40T_RAIL_NO_ANSWER;
    uint16_t v = 0, last_on = 0;
    for (int waited = 0; waited <= 3000; waited += 250) {
        last = rail_read(&v);
        if (last == MM40T_RAIL_ON) last_on = v;
        verdict = mm40t_off_poll_add(&p, last);
        if (verdict == MM40T_RAIL_OFF) {
            ESP_LOGI(TAG, "PSU output off (%u mV) %d ms after the OFF command", v, waited);
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(250));
    }
    if (p.saw_on) ESP_LOGE(TAG, "PSU still reports %u mV 3 s after the OFF command", last_on);
    else ESP_LOGE(TAG, "PSU gave no usable VOUT answer in the 3 s after the OFF command");
    return false;
}

/* Ramp down to 50 MHz (300 ms steps), PSU off, chain held in reset. Two layers: the ASICs are stopped (clock to
 * 50 MHz, then the reset line held low) AND the PSU is told OFF; the readback is then checked. */
static void hashboard_off(GlobalState *gs, bool fans_full)
{
    ESP_LOGW(TAG, "Hashboard OFF (%s)", s_sd_phase != MM40T_SD_NONE ? "shutdown" : mm40t_trip_string(s_safety.last_trip));
    if (fans_full) set_overheat_flag(true);   /* fan task: 100 % */
    if (gs->ASIC_initalized) {
        gs->POWER_MANAGEMENT_MODULE.frequency_value = MM40T_STOP_FREQ_MHZ;
        gs->POWER_MANAGEMENT_MODULE.expected_hashrate = 0;
        ASIC_set_frequency(gs);
    }
    mm40t_chips_on_hashboard_off();
    asic_hold_reset_low();             /* layer 1: chips in reset, whatever the PSU does next */
    gs->ASIC_initalized = false;
    VCORE_set_voltage(gs, 0.0f);       /* layer 2: stock OFF command (0x85, payload 01 02) */
    if (PSUYG_output_on()) {           /* retry once; the fault latch keeps us off either way */
        vTaskDelay(pdMS_TO_TICKS(100));
        VCORE_set_voltage(gs, 0.0f);
    }
    s_psu_off_confirmed = psu_wait_output_low();
    if (!s_psu_off_confirmed) {
        VCORE_set_voltage(gs, 0.0f);   /* one more OFF, then check again */
        s_psu_off_confirmed = psu_wait_output_low();
    }
    gs->POWER_MANAGEMENT_MODULE.power = 0;
    gs->POWER_MANAGEMENT_MODULE.current = 0;
    s_idle_hold = false;
    vTaskDelay(pdMS_TO_TICKS(500));
    uart_flush(UART_NUM_1);
}

/* True when at least one saved pool has a URL and a real user (not the built-in placeholder). */
static bool any_pool_configured(GlobalState *gs)
{
    for (int i = 0; i < MAX_POOLS; i++) {
        PoolConfig *p = &gs->SYSTEM_MODULE.pools[i];
        if (mm40t_pool_is_configured(p->url, p->user)) return true;
    }
    return false;
}

static void sp_tick(void);

uint8_t mm40t_start_hashboard(GlobalState *gs, bool cold_boot)
{
    if (s_safety.state == MM40T_STATE_FAULT) {
        ESP_LOGE(TAG, "Not starting: fault latched (%s)", mm40t_trip_string(s_safety.last_trip));
        return 0;
    }
    sp_tick();
    float f = s_sp.effective_freq;
    uint16_t mv = s_sp.effective_mv;
    if (s_safety.trips == 0 || cold_boot) {
        mm40t_safety_init(&s_safety, f, mv);
    }
    /* The chips only answer with core power on: PSU on at the clamped profile voltage while the clock is at the
     * chips' reset default (~50 MHz). Enumerate first; ramp only after the full chain of 30 answered. */
    asic_hold_reset_low();
    if (VCORE_set_voltage(gs, (float) s_safety.run_mv / 1000.0f) != ESP_OK) {
        mm40t_safety_on_started(&s_safety, 0);
        hashboard_off(gs, true);
        return 0;
    }
    s_safety.set_mv = PSUYG_last_set_mv();
    vTaskDelay(pdMS_TO_TICKS(500));
    uart_flush(UART_NUM_1);

    /* Cold boot with no pool connected yet: enumerate the chain but keep the clock at 50 MHz (idle). The ramp to the
     * profile frequency happens in the power task once a pool is ready. A restart after a trip or pause already has a
     * working pool, so it ramps straight away. */
    s_idle_hold = cold_boot && !gs->SYSTEM_MODULE.pool_ready;
    float start_freq = s_idle_hold ? MM40T_STOP_FREQ_MHZ : s_safety.run_freq;
    gs->POWER_MANAGEMENT_MODULE.frequency_value = start_freq;
    gs->POWER_MANAGEMENT_MODULE.actual_frequency = MM40T_STOP_FREQ_MHZ;
    gs->POWER_MANAGEMENT_MODULE.expected_hashrate = s_idle_hold ? 0 : mm40t_expected_ghs(s_safety.run_freq);
    uint8_t chips = asic_initialize(gs, cold_boot ? ASIC_INIT_COLD_BOOT : ASIC_INIT_RECOVERY, cold_boot ? 0 : 2000);
    if (mm40t_safety_on_started(&s_safety, chips) != MM40T_ACT_NONE) {
        ESP_LOGE(TAG, "Only %u of %d ASIC chips answered: refusing to mine", chips, MM40T_ASIC_COUNT);
        hashboard_off(gs, false);
        gs->SYSTEM_MODULE.hardware_fault = true;
        snprintf(gs->SYSTEM_MODULE.hardware_fault_msg, sizeof(gs->SYSTEM_MODULE.hardware_fault_msg),
                 "Found %u/%d ASICs. Power off", chips, MM40T_ASIC_COUNT);
        return 0;
    }
    if (s_idle_hold) {
        ESP_LOGW(TAG, "Hashboard IDLE: %d chips answered, clock held at %.0f MHz, %u mV. It ramps to %.2f MHz when a pool is connected",
                 chips, (double) MM40T_STOP_FREQ_MHZ, s_safety.run_mv, s_safety.run_freq);
    } else {
        ESP_LOGI(TAG, "Hashboard running: %d chips, %.2f MHz, %u mV", chips, s_safety.run_freq, s_safety.run_mv);
    }
    return chips;
}

uint8_t mm40t_boot_hashboard(GlobalState *gs)
{
    if (mm40t_sb_holds_board(&s_sb)) {
        /* 40t.3 rule a: rebooted or powered up inside a standby window. PSUYG_init already commanded the output OFF;
         * nothing here powers the board. The power task decides once the clock is valid (mm40t_standby.h). */
        gs->SYSTEM_MODULE.asic_status = "Scheduled standby: hashboard held OFF";
        ESP_LOGW(TAG, "Scheduled standby: the hashboard stays OFF (PSU off, chips in reset, fans %d %%)", MM40T_FAN_MANUAL_MIN);
        return 1;   /* like the no-pool hold: the job tasks start, the board does not */
    }
    if (!any_pool_configured(gs)) {
        s_held_no_pool = true;
        gs->SYSTEM_MODULE.asic_status = "No pool configured: hashboard held OFF";
        ESP_LOGW(TAG, "No pool configured yet: the hashboard stays OFF (PSU off, chips in reset). Add a pool in Pools & Split");
        return 1;   /* not a failure: the job tasks still start, the power task starts the board when a pool is saved */
    }
    return mm40t_start_hashboard(gs, true);
}

bool mm40t_hashboard_held(void) { return s_held_no_pool; }
bool mm40t_hashboard_idle(void) { return s_idle_hold; }
bool mm40t_psu_off_confirmed(void) { return s_psu_off_confirmed; }

/* ---------------- 40t.17: safe shutdown ---------------- */

bool mm40t_request_shutdown(void)
{
    if (s_sd_phase != MM40T_SD_NONE) return false;   /* already shutting down or shut down: nothing new to do */
    s_sd_phase = MM40T_SD_REQUESTED;
    s_sd_request = true;
    return true;
}
mm40t_sd_phase_t mm40t_shutdown_phase(void) { return s_sd_phase; }
int mm40t_shutdown_fan_pct(void)
{
    /* 40t.3: held at boot for scheduled standby: fans at the 25 % minimum, as after SAFE */
    if (s_sd_phase == MM40T_SD_NONE && s_sb.mode == MM40T_SB_HOLD) return MM40T_FAN_MANUAL_MIN;
    return mm40t_sd_fan_pct(s_sd_phase);
}
uint16_t mm40t_shutdown_rail_mv(void) { return s_sd_rail_mv; }
uint32_t mm40t_shutdown_cool_s(void) { return s_sd_cool_s; }
int mm40t_last_poweroff_clean(void) { return s_last_off; }

/* ---------------- 40t.3: scheduled standby ---------------- */

void mm40t_standby_note_manual_shutdown(void) {
    s_sb_manual_req = true;
    costean_event_record(COSTEAN_EV_INFO, COSTEAN_EV_CAT_SYSTEM, "manual_shutdown", "Manual safe shutdown requested");
}

bool mm40t_standby_manual_start(void)
{
    /* Only when a standby window has the board off (or would): the next boot then mines until that window ends. */
    costean_power_sched_t ps;
    costean_power_schedule(&ps);
    bool in_window = s_sb.mode == MM40T_SB_STANDBY || s_sb.mode == MM40T_SB_HOLD || (ps.loaded && ps.standby);
    if (!in_window) return false;
    nvs_handle_t h;
    if (nvs_open("main", NVS_READWRITE, &h) != ESP_OK) return false;
    bool ok = nvs_set_u8(h, MM40T_NVS_SB_OVR, 1) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    ESP_LOGW(TAG, "Start mining inside a standby window: %s", ok ? "override until the window ends (one boot only)" : "could not save the override");
    return ok;
}

void mm40t_standby_status(mm40t_standby_status_t *o)
{
    if (!o) return;
    memset(o, 0, sizeof *o);
    costean_power_sched_t ps;
    costean_power_schedule(&ps);   /* own copy (non-blocking); s_sb_ps belongs to the power task */
    o->mode = s_sb.mode;
    o->sched_loaded = ps.loaded;
    o->clock_valid = ps.clock_valid;
    o->enabled = ps.enabled;
    o->standby_window_now = ps.standby;
    o->hold_timed_out = s_sb.hold_timed_out;
    snprintf(o->window, sizeof o->window, "%s", ps.window_name);
    o->next_change_local = ps.next_change_local;
    o->local_now = ps.local_now;
}

static void sb_write_marker(bool on)
{
    if (on == s_sb_marker_nvs) return;
    nvs_handle_t h;
    if (nvs_open("main", NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_set_u8(h, MM40T_NVS_SB_MARK, on ? 1 : 0) == ESP_OK && nvs_commit(h) == ESP_OK) s_sb_marker_nvs = on;
    nvs_close(h);
}

/* Once a second in the power task, before the shutdown request is handled. Returns true when it started the board. */
static bool sb_tick(GlobalState *gs)
{
    if (s_sb_manual_req) { s_sb_manual_req = false; mm40t_sb_manual_shutdown(&s_sb); }
    costean_power_schedule(&s_sb_ps);
    mm40t_sb_in_t in = {
        .sched_known = s_sb_ps.loaded && s_sb_ps.clock_valid,
        .want_standby = s_sb_ps.loaded && s_sb_ps.standby,
        .fault = s_safety.state == MM40T_STATE_FAULT || s_sd_phase == MM40T_SD_FAILED,
        .sd_phase = (int) s_sd_phase,
        .now_ms = esp_timer_get_time() / 1000,
        .adopt_shutdown = (s_fo.state == MM40T_FO_SHUTTING_DOWN),
    };
    mm40t_sb_mode_t before = s_sb.mode;
    mm40t_sb_act_t a = mm40t_sb_step(&s_sb, &in);
    sb_write_marker(s_sb.marker);
    if (s_sb.mode != before) ESP_LOGW(TAG, "Standby: %s -> %s", mm40t_sb_mode_key(before), mm40t_sb_mode_key(s_sb.mode));
    char hm[8];
    if (a == MM40T_SB_ACT_NONE && before == MM40T_SB_RUN && s_sb.mode == MM40T_SB_STANDBY) {
        mm40t_sb_hhmm(s_sb_ps.next_change_local, hm, sizeof hm);
        ESP_LOGW(TAG, "Scheduled standby (window '%s') until %s adopted in-progress failover shutdown",
                 s_sb_ps.window_name, hm[0] ? hm : "?");
        costean_event_record(COSTEAN_EV_INFO, COSTEAN_EV_CAT_SCHEDULE, "standby_adopt",
                             "Standby '%s' until %s adopted failover shutdown",
                             s_sb_ps.window_name[0] ? s_sb_ps.window_name : "window", hm[0] ? hm : "?");
    }
    switch (a) {
    case MM40T_SB_ACT_SHUTDOWN:
        mm40t_sb_hhmm(s_sb_ps.next_change_local, hm, sizeof hm);
        ESP_LOGW(TAG, "Scheduled standby (window '%s') until %s: safe shutdown, fans %d %% when done", s_sb_ps.window_name, hm[0] ? hm : "?", MM40T_FAN_MANUAL_MIN);
        costean_event_record(COSTEAN_EV_INFO, COSTEAN_EV_CAT_SCHEDULE, "standby_start",
                             "Standby started ('%s') until %s",
                             s_sb_ps.window_name[0] ? s_sb_ps.window_name : "window", hm[0] ? hm : "?");
        mm40t_request_shutdown();   /* the same entry as the dashboard Shut down button */
        return false;
    case MM40T_SB_ACT_RESTART:
        ESP_LOGW(TAG, "Scheduled standby over: restarting to mine (the same restart as Start mining)");
        costean_event_record(COSTEAN_EV_INFO, COSTEAN_EV_CAT_SCHEDULE, "standby_end",
                             "Standby ended — restarting to mine");
        costean_before_restart();   /* keep the 48 h history */
        nvs_config_flush(3000);
        boot_guard_restart_requested();
        esp_restart();
        return false;
    case MM40T_SB_ACT_RELEASE:
        ESP_LOGW(TAG, "%s: starting the hashboard like a normal boot", s_sb.hold_timed_out ? "No network time after 30 min of standby hold" : "Standby window is over");
        costean_event_record(COSTEAN_EV_INFO, COSTEAN_EV_CAT_SCHEDULE, "standby_release",
                             "%s", s_sb.hold_timed_out ? "Standby boot hold timed out (no clock) — starting" : "Standby boot hold released — starting");
        gs->SYSTEM_MODULE.asic_status = NULL;
        if (!any_pool_configured(gs)) {
            s_held_no_pool = true;
            gs->SYSTEM_MODULE.asic_status = "No pool configured: hashboard held OFF";
            return false;
        }
        return mm40t_start_hashboard(gs, true) > 0;
    default:
        return false;
    }
}

/* ---------------- 40t.4: failover auto-reboot ---------------- */

uint16_t mm40t_failover_reboot_min(void) { return s_fo_reboot_min; }

bool mm40t_set_failover_reboot_min(uint16_t min)
{
    if (!mm40t_fo_valid_min(min)) return false;
    nvs_handle_t h;
    if (nvs_open("main", NVS_READWRITE, &h) != ESP_OK) return false;
    bool ok = nvs_set_u16(h, MM40T_NVS_FO_MIN, min) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    if (ok) {
        s_fo_reboot_min = min;
        ESP_LOGI(TAG, "Failover auto-reboot: %s (%u min)", min ? "enabled" : "off", (unsigned) min);
    }
    return ok;
}

void mm40t_failover_status(mm40t_failover_status_t *o)
{
    memset(o, 0, sizeof *o);
    o->reboot_min = s_fo_reboot_min;
    o->state = s_fo.state;
    o->on_fallback_s = s_fo.on_fallback_s;
    o->next_probe_s = mm40t_fo_next_probe_s(&s_fo, esp_timer_get_time() / 1000000);
    o->probe_failed_count = s_fo.probe_failed_count;
    o->last_probe_ok = s_fo.last_probe_ok;
}

/* ---- 40t.5: saved Custom profile + scheduled performance profiles ---- */
void mm40t_custom_profile_get(mm40t_custom_profile_t *out)
{
    if (!out) return;
    taskENTER_CRITICAL(&s_sp_mux);
    *out = s_custom;
    taskEXIT_CRITICAL(&s_sp_mux);
}

bool mm40t_custom_profile_is_saved(void)
{
    taskENTER_CRITICAL(&s_sp_mux);
    bool ok = s_custom.saved;
    taskEXIT_CRITICAL(&s_sp_mux);
    return ok;
}

mm40t_err_t mm40t_custom_profile_save(float freq_mhz, int volt_mv)
{
    mm40t_err_t e = mm40t_validate_freq(freq_mhz);
    if (e != MM40T_OK) return e;
    e = mm40t_validate_volt(volt_mv);
    if (e != MM40T_OK) return e;
    uint16_t frq4 = (uint16_t) lroundf(freq_mhz * 4.0f);
    uint16_t mv = (uint16_t) volt_mv;
    nvs_handle_t h;
    if (nvs_open("main", NVS_READWRITE, &h) != ESP_OK) return MM40T_ERR_PROFILE;
    bool ok = nvs_set_u8(h, MM40T_NVS_CUST_SET, 1) == ESP_OK
           && nvs_set_u16(h, MM40T_NVS_CUST_FREQ, frq4) == ESP_OK
           && nvs_set_u16(h, MM40T_NVS_CUST_VOLT, mv) == ESP_OK
           && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    if (!ok) return MM40T_ERR_PROFILE;
    taskENTER_CRITICAL(&s_sp_mux);
    s_custom.saved = true;
    s_custom.freq_mhz = freq_mhz;
    s_custom.volt_mv = mv;
    taskEXIT_CRITICAL(&s_sp_mux);
    ESP_LOGI(TAG, "Saved Custom profile: %.2f MHz / %u mV", freq_mhz, (unsigned) mv);
    return MM40T_OK;
}

void mm40t_sched_profile_note_manual_change(void)
{
    s_sp_manual_req = true;
}

void mm40t_sched_profile_status(mm40t_sched_profile_status_t *o)
{
    if (!o) return;
    memset(o, 0, sizeof *o);
    taskENTER_CRITICAL(&s_sp_mux);
    o->mode = s_sp.mode;
    o->active = s_sp.mode == MM40T_SP_SCHEDULED;
    o->scheduled_profile = s_sp.scheduled_profile;
    o->effective_profile = s_sp.effective_profile;
    o->effective_freq = s_sp.effective_freq;
    o->effective_mv = s_sp.effective_mv;
    memcpy(o->window, s_sp_win_name, sizeof(o->window) - 1); o->window[sizeof(o->window) - 1] = '\0';
    o->next_change_local = s_sp_next_change_local;
    taskEXIT_CRITICAL(&s_sp_mux);
}

static void sp_tick(void)
{
    costean_power_sched_t ps;
    costean_power_schedule(&ps);
    mm40t_custom_profile_t cust;
    mm40t_custom_profile_get(&cust);

    mm40t_sp_in_t in = {
        .sched_loaded = ps.loaded,
        .clock_valid = ps.clock_valid,
        .sched_enabled = ps.enabled,
        .standby_active = s_sb.mode == MM40T_SB_STANDBY || s_sb.mode == MM40T_SB_HOLD || (ps.loaded && ps.standby),
        .sched_profile = ps.profile,
        .sched_window = ps.profile_window,
        .sched_gen = ps.schedule_gen,
        .baseline_freq = nvs_config_get_float(NVS_CONFIG_ASIC_FREQUENCY),
        .baseline_mv = nvs_config_get_u16(NVS_CONFIG_ASIC_VOLTAGE),
        .custom = cust,
    };

    mm40t_sp_mode_t prev_mode = s_sp.mode;
    uint8_t prev_sched = s_sp.scheduled_profile;
    float prev_freq = s_sp.effective_freq;
    uint16_t prev_mv = s_sp.effective_mv;

    taskENTER_CRITICAL(&s_sp_mux);
    if (s_sp_manual_req) {
        s_sp_manual_req = false;
        mm40t_sp_note_manual_change(&s_sp);
    }
    mm40t_sp_step(&s_sp, &in);
    snprintf(s_sp_win_name, sizeof s_sp_win_name, "%s", ps.profile_window_name);
    s_sp_next_change_local = ps.next_profile_change_local;
    mm40t_sp_mode_t cur_mode = s_sp.mode;
    uint8_t cur_sched = s_sp.scheduled_profile;
    float cur_freq = s_sp.effective_freq;
    uint16_t cur_mv = s_sp.effective_mv;
    taskEXIT_CRITICAL(&s_sp_mux);

    if (cur_mode != prev_mode || cur_sched != prev_sched
        || fabsf(cur_freq - prev_freq) > 1e-3f || cur_mv != prev_mv) {
        if (cur_mode == MM40T_SP_SCHEDULED) {
            ESP_LOGI(TAG, "Scheduled profile: %s (%.2f MHz / %u mV, window '%s')",
                     mm40t_sp_code_key(cur_sched), cur_freq, (unsigned) cur_mv, ps.profile_window_name);
            costean_event_record(COSTEAN_EV_INFO, COSTEAN_EV_CAT_SCHEDULE, "profile_change",
                                 "Scheduled profile -> %s ('%s', %.0f MHz / %u mV)",
                                 mm40t_sp_code_key(cur_sched), ps.profile_window_name, cur_freq, (unsigned) cur_mv);
        } else if (cur_mode == MM40T_SP_OVERRIDE && prev_mode != MM40T_SP_OVERRIDE) {
            ESP_LOGI(TAG, "Manual tuning change overrides scheduled window '%s' until it ends (%.2f MHz / %u mV)",
                     ps.profile_window_name, cur_freq, (unsigned) cur_mv);
            costean_event_record(COSTEAN_EV_INFO, COSTEAN_EV_CAT_SCHEDULE, "profile_override",
                                 "Manual override of '%s' (%.0f MHz / %u mV)",
                                 ps.profile_window_name, cur_freq, (unsigned) cur_mv);
        } else if (prev_mode == MM40T_SP_SCHEDULED && cur_mode == MM40T_SP_BASELINE) {
            ESP_LOGI(TAG, "Scheduled profile ended: returning to baseline (%.2f MHz / %u mV)", cur_freq, (unsigned) cur_mv);
            costean_event_record(COSTEAN_EV_INFO, COSTEAN_EV_CAT_SCHEDULE, "profile_baseline",
                                 "Scheduled profile ended -> baseline (%.0f MHz / %u mV)", cur_freq, (unsigned) cur_mv);
        }
    }
}

typedef struct {
    char host[128];
    uint16_t port;
    uint32_t gen;
} fo_probe_req_t;

static bool fo_tcp_probe(const char *host, uint16_t port, int timeout_ms)
{
    if (!host || !host[0] || port == 0) return false;
    char pstr[8];
    snprintf(pstr, sizeof pstr, "%u", (unsigned) port);
    struct addrinfo hints;
    memset(&hints, 0, sizeof hints);
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_family = AF_UNSPEC;
    struct addrinfo *res = NULL;
    if (getaddrinfo(host, pstr, &hints, &res) != 0 || !res) return false;

    bool ok = false;
    for (struct addrinfo *a = res; a && !ok; a = a->ai_next) {
        int fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) continue;
        int fl = fcntl(fd, F_GETFL, 0);
        if (fl >= 0) fcntl(fd, F_SETFL, fl | O_NONBLOCK);
        int rc = connect(fd, a->ai_addr, a->ai_addrlen);
        if (rc == 0) {
            ok = true;
        } else if (errno == EINPROGRESS) {
            fd_set wfds;
            FD_ZERO(&wfds);
            FD_SET(fd, &wfds);
            struct timeval tv = { .tv_sec = timeout_ms / 1000, .tv_usec = (timeout_ms % 1000) * 1000 };
            if (select(fd + 1, NULL, &wfds, NULL, &tv) > 0) {
                int soerr = -1;
                socklen_t len = sizeof soerr;
                if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &len) == 0 && soerr == 0) ok = true;
            }
        }
        close(fd);
    }
    freeaddrinfo(res);
    return ok;
}

static void fo_probe_task(void *arg)
{
    fo_probe_req_t *req = (fo_probe_req_t *) arg;
    bool ok = fo_tcp_probe(req->host, req->port, MM40T_FO_PROBE_TIMEOUT_MS);
    ESP_LOGI(TAG, "Failover auto-reboot probe %s:%u -> %s", req->host, (unsigned) req->port, ok ? "reachable" : "unreachable");
    s_fo_probe_ok = ok;
    s_fo_probe_done_gen = req->gen;
    s_fo_probe_done = true;
    s_fo_probe_running = false;
    free(req);
    vTaskDelete(NULL);
}

static void fo_start_probe(const char *host, uint16_t port)
{
    if (s_fo_probe_running) return;
    fo_probe_req_t *req = (fo_probe_req_t *) calloc(1, sizeof *req);
    if (!req) {
        s_fo_probe_ok = false;
        s_fo_probe_done_gen = ++s_fo_probe_gen;
        s_fo_probe_done = true;
        return;
    }
    snprintf(req->host, sizeof(req->host), "%s", host);
    req->port = port;
    req->gen = ++s_fo_probe_gen;
    s_fo_probe_done = false;
    s_fo_probe_ok = false;
    s_fo_probe_running = true;
    if (xTaskCreate(fo_probe_task, "mm40t_fo_probe", 4096, req, 3, NULL) != pdPASS) {
        ESP_LOGW(TAG, "Failover auto-reboot: could not start probe task");
        free(req);
        s_fo_probe_running = false;
        s_fo_probe_ok = false;
        s_fo_probe_done_gen = s_fo_probe_gen;
        s_fo_probe_done = true;
    }
}

static void fo_tick(GlobalState *gs)
{
    SystemModule *sys = &gs->SYSTEM_MODULE;
    uint16_t prim_idx = sys->primary_pool_index < MAX_POOLS ? sys->primary_pool_index : 0;
    const PoolConfig *prim = &sys->pools[prim_idx];
    char host[128];
    mm40t_fo_strip_host(prim->url, host, sizeof host);
    uint16_t port = prim->port;

    bool probe_done = s_fo_probe_done && (s_fo_probe_done_gen == s_fo_probe_gen);
    mm40t_fo_in_t in = {
        .reboot_min = s_fo_reboot_min,
        .on_fallback = sys->is_using_fallback,
        .user_chose_fallback = sys->use_fallback_stratum,
        .pool_split = pool_split_is_enabled() || pool_split_is_active(),
        .primary_configured = host[0] != 0 && port > 0,
        .fault = s_safety.state == MM40T_STATE_FAULT || s_sd_phase == MM40T_SD_FAILED,
        .standby_active = s_sb.mode == MM40T_SB_STANDBY || s_sb.mode == MM40T_SB_HOLD
                       || (s_sb_ps.loaded && s_sb_ps.clock_valid && s_sb_ps.standby),
        .manual_shutdown = s_sb.mode == MM40T_SB_MANUAL_OFF,
        .other_shutdown = s_sd_phase != MM40T_SD_NONE && s_fo.state != MM40T_FO_SHUTTING_DOWN,
        .sd_safe = s_sd_phase == MM40T_SD_SAFE,
        .mining_connected = !sys->pools_unavailable && !sys->mining_paused && net_is_connected(),
        .now_s = esp_timer_get_time() / 1000000,
        .probe_done = probe_done,
        .probe_ok = probe_done ? s_fo_probe_ok : false,
    };

    mm40t_fo_act_t act = mm40t_fo_step(&s_fo, &in);
    if (probe_done) s_fo_probe_done = false;

    switch (act) {
    case MM40T_FO_ACT_PROBE:
        ESP_LOGI(TAG, "Failover auto-reboot: on fallback for %u min, probing primary pool %s:%u",
                 (unsigned) (s_fo.on_fallback_s / 60), host, (unsigned) port);
        fo_start_probe(host, port);
        break;
    case MM40T_FO_ACT_SHUTDOWN:
        ESP_LOGW(TAG, "Failover auto-reboot: primary pool %s:%u reachable after %u min on fallback, starting clean restart",
                 host, (unsigned) port, (unsigned) (s_fo.on_fallback_s / 60));
        costean_event_record(COSTEAN_EV_WARN, COSTEAN_EV_CAT_FAILOVER, "failover_reboot",
                             "Failover auto-reboot: %s:%u back after %u min, shutting down",
                             host, (unsigned) port, (unsigned) (s_fo.on_fallback_s / 60));
        mm40t_request_shutdown();
        break;
    case MM40T_FO_ACT_RESTART:
        ESP_LOGW(TAG, "Failover auto-reboot: safe shutdown complete (PSU off & cooled), restarting miner");
        costean_event_record(COSTEAN_EV_WARN, COSTEAN_EV_CAT_FAILOVER, "failover_restart",
                             "Failover auto-reboot: safe shutdown done, restarting");
        costean_before_restart();   /* keep the 48 h history */
        nvs_config_flush(3000);
        boot_guard_restart_requested();
        esp_restart();
        break;
    default:
        break;
    }
}

/* The rail could not be confirmed off: latch a FAULT (fans 100 %, PSU told OFF again every second by the FAULT branch). */
static void sd_failed(GlobalState *gs, uint16_t mv, bool readable)
{
    s_sd_phase = MM40T_SD_FAILED;
    if (s_safety.state != MM40T_STATE_FAULT) {
        s_safety.state = MM40T_STATE_FAULT;
        s_safety.last_trip = MM40T_TRIP_PSU_OFF_FAIL;
        s_safety.trips++;
    }
    set_overheat_flag(true);
    gs->SYSTEM_MODULE.hardware_fault = true;
    snprintf(gs->SYSTEM_MODULE.hardware_fault_msg, sizeof(gs->SYSTEM_MODULE.hardware_fault_msg), "Shutdown: PSU did not switch off");
    VCORE_set_voltage(gs, 0.0f);
    ESP_LOGE(TAG, "Shutdown FAILED: PSU %s %u mV after the OFF command. Do not unplug under load; the FAULT latch keeps retrying OFF",
             readable ? "reports" : "does not answer,", mv);
}

/* Steps 1-3 of the shutdown, in the power task (blocking, a few seconds):
 *  1. stop work: expected hashrate 0, clock to 50 MHz (ASIC_set_frequency ramps on the 6.25 MHz grid)
 *  2. voltage down in 100 mV steps every 300 ms through the normal clamped VCORE/PSU path, to the 10500 mV floor
 *  3. rail off through the same path as a safety trip: chips into reset, PSU OFF command, readback must fall below 1.5 V
 * Nothing saved is touched: frequency, voltage, profile and pools in NVS stay as they are. */
static void sd_begin(GlobalState *gs)
{
    PowerManagementModule *pm = &gs->POWER_MANAGEMENT_MODULE;
    ESP_LOGW(TAG, "Shutdown requested: state %s, hashboard %s", mm40t_state_string(), mm40t_hashboard_string());
    s_sd_phase = MM40T_SD_RAMPING;
    if (s_safety.state == MM40T_STATE_RUNNING) {
        pm->expected_hashrate = 0;
        if (gs->ASIC_initalized) {
            ESP_LOGI(TAG, "Shutdown 1/3: clock %.2f -> %.0f MHz", pm->frequency_value, (double) MM40T_STOP_FREQ_MHZ);
            pm->frequency_value = MM40T_STOP_FREQ_MHZ;
            ASIC_set_frequency(gs);
        }
        s_idle_hold = false;
        uint16_t mv = s_safety.set_mv ? s_safety.set_mv : s_safety.run_mv;
        ESP_LOGI(TAG, "Shutdown 2/3: voltage %u -> %u mV in %d steps of %d mV", mv, (unsigned) MM40T_VOLT_MIN_MV,
                 mm40t_sd_ramp_steps(mv), MM40T_SD_VSTEP_MV);
        for (uint16_t n; (n = mm40t_sd_next_mv(mv)) != mv; mv = n) {
            if (VCORE_set_voltage(gs, n / 1000.0f) != ESP_OK) { ESP_LOGW(TAG, "Shutdown: set %u mV failed, going straight to OFF", n); break; }
            s_safety.set_mv = PSUYG_last_set_mv();
            vTaskDelay(pdMS_TO_TICKS(MM40T_SD_VSTEP_MS));
        }
        uint16_t rb = 0;
        if (PSUYG_read_vout_mv(&rb) == ESP_OK) ESP_LOGI(TAG, "Shutdown: rail at %u mV before OFF", rb);
        s_sd_phase = MM40T_SD_RAIL_OFF;
        ESP_LOGI(TAG, "Shutdown 3/3: chips into reset, PSU OFF");
        hashboard_off(gs, false);
        s_safety.state = MM40T_STATE_OFF;
    } else {
        s_sd_phase = MM40T_SD_RAIL_OFF;
        if (s_safety.state == MM40T_STATE_COOLING) {
            /* a thermal trip had already switched the rail off: cancel its auto-restart, our phase keeps fans at 100 % */
            s_safety.state = MM40T_STATE_OFF;
            set_overheat_flag(false);
        }
        uint16_t v = 0;
        if (PSUYG_output_on() || rail_read(&v) == MM40T_RAIL_ON) {
            if (s_safety.state == MM40T_STATE_FAULT) { VCORE_set_voltage(gs, 0.0f); s_psu_off_confirmed = psu_wait_output_low(); }
            else hashboard_off(gs, false);
        }
    }
    /* 40t.18: the polls inside hashboard_off already needed consecutive "off" answers; check once more here. */
    uint16_t v = 0;
    mm40t_rail_t rail = rail_read(&v);
    bool readable = rail != MM40T_RAIL_NO_ANSWER;
    s_sd_rail_mv = v;
    if (!s_psu_off_confirmed || rail != MM40T_RAIL_OFF) { sd_failed(gs, v, readable); return; }
    s_sd_phase = MM40T_SD_COOLING;
    s_sd_cool_start_us = esp_timer_get_time();
    mm40t_sd_cool_watch_init(&s_sd_watch);
    s_sd_cool_s = 0;
    ESP_LOGW(TAG, "Shutdown: hashboard rail off (%u mV). Fans 100 %% until the board is at or below %.0f C (%d..%d s)", v,
             (double) MM40T_SD_COOL_C, MM40T_SD_COOL_MIN_MS / 1000, MM40T_SD_COOL_MAX_MS / 1000);
}

/* Steps 4-5, once a second: keep the rail checked, cool, then SAFE (fans to minimum, clean-off marker in NVS).
 * read_us: when this VOUT reading was taken. 40t.1: only a fresh reading (taken after cooling began) is used, and the
 * FAULT needs MM40T_SD_COOL_ON_CONFIRM fresh ON readings in a row (mm40t_sd_cool_watch_add). */
static void sd_tick(GlobalState *gs, mm40t_rail_t rail, uint16_t vout, int64_t read_us)
{
    if (s_sd_phase != MM40T_SD_COOLING && s_sd_phase != MM40T_SD_SAFE) return;
    if (read_us < s_sd_cool_start_us) return;            /* stale reading from before the shutdown: ignore it */
    if (rail != MM40T_RAIL_NO_ANSWER) s_sd_rail_mv = vout;
    if (mm40t_sd_cool_watch_add(&s_sd_watch, rail, read_us, s_sd_cool_start_us)) {   /* output came back: FAULT wins */
        sd_failed(gs, vout, true);
        return;
    }
    if (rail == MM40T_RAIL_ON) return;                   /* first ON of a possible run: wait for the next fresh read */
    if (s_sd_phase != MM40T_SD_COOLING) return;
    uint32_t ms = (uint32_t) ((esp_timer_get_time() - s_sd_cool_start_us) / 1000);
    s_sd_cool_s = ms / 1000;
    float board = gs->POWER_MANAGEMENT_MODULE.vr_temp;
    if (mm40t_sd_cool_step(NAN, board, ms) == MM40T_SD_SAFE) {   /* ASIC diodes read nothing useful with the rail off */
        s_sd_phase = MM40T_SD_SAFE;
        sd_mark_clean();
        ESP_LOGW(TAG, "Shutdown done after %u s cooling (board %.1f C): SAFE TO UNPLUG. Fans at %d %%; restart the miner to mine again",
                 (unsigned) s_sd_cool_s, board, MM40T_FAN_MANUAL_MIN);
    }
}

void MM40T_POWER_task(void *pvParameters)
{
    GlobalState *gs = (GlobalState *) pvParameters;
    PowerManagementModule *pm = &gs->POWER_MANAGEMENT_MODULE;
    SystemModule *sys = &gs->SYSTEM_MODULE;
    ESP_LOGI(TAG, "Starting (PSU stays off until the hashboard is started)");
    s_task_owns_power = true;
    bool paused = false;
    int iout_fail = 0, iout_skip = 0;
    uint32_t last_psu_warn_s = 0;
    float last_freq = -1;
    uint16_t last_mv = 0;

    while (1) {
        pm->chip_temp_avg = Thermal_get_chip_temp(gs);
        pm->chip_temp2_avg = Thermal_get_chip_temp2(gs);
        pm->vr_temp = board_temp();
        uint16_t vout = 0;
        psuyg_vout_kind_t vkind = PSUYG_VOUT_BAD;
        int64_t vout_read_us = esp_timer_get_time();   /* 40t.1: when this reading was taken */
        esp_err_t verr = PSUYG_read_vout(&vout, &vkind);
        /* 40t.18: the output-off reply is an answer meaning 0 mV (PSU off at boot, after a trip, after shutdown),
         * not a read error. Only a missing or garbled answer counts as "no reply". */
        bool psu_ok = verr == ESP_OK;
        mm40t_rail_t rail = mm40t_rail_check(psu_ok || verr == ESP_ERR_INVALID_RESPONSE, psu_ok ? vkind : PSUYG_VOUT_BAD, vout);
        pm->core_voltage = psu_ok ? vout : 0;
        pm->voltage = psu_ok ? vout / 1000.0f : 0;
        /* Power as stock computes it: VOUT x IOUT (YeeGo cmd 0x87), AC input from cmd 0x04. If IOUT cannot be read the
         * number is an estimate and the API says so. */
        uint32_t iout_ma = 0;
        bool iout_ok = false;
        if (psu_ok && (iout_fail < 5 || ++iout_skip >= 30)) {
            iout_skip = 0;
            iout_ok = PSUYG_read_iout_ma(&iout_ma) == ESP_OK;
            iout_fail = iout_ok ? 0 : iout_fail + 1;
            if (!iout_ok && iout_fail == 5) ESP_LOGW(TAG, "PSU current (cmd 0x87) not readable: power is an estimate; retrying every 30 s");
            uint16_t vin_dv = 0;
            if (iout_ok && PSUYG_read_vin_dv(&vin_dv) == ESP_OK) pm->ac_input_v = vin_dv / 10.0f;
        }
        if (iout_ok) {
            pm->current = (float) iout_ma;                      /* mA, like the other boards */
            pm->power = mm40t_round_to(mm40t_psu_power_w(vout, iout_ma), 1);
            pm->power_estimated = false;
        } else {
            pm->current = 0;
            pm->power = mm40t_round_to(mm40t_estimate_power_w(pm->frequency_value, vout, gs->ASIC_initalized && !s_idle_hold), 0);
            pm->power_estimated = true;
        }

        /* 40t.3: scheduled standby (may request the shutdown below, release a boot hold or restart at the window end) */
        { static uint32_t s_ev_clk = 0; if ((s_ev_clk++ % 10U) == 0U) costean_event_log_sync_clock(); }
        if (sb_tick(gs)) { last_freq = pm->frequency_value; last_mv = s_safety.set_mv; }

        /* 40t.5: scheduled performance profiles (never touches baseline NVS; standby always wins) */
        sp_tick();

        /* 40t.4: failover auto-reboot (probes primary pool after configured fallback duration, safe ramp-down + restart) */
        fo_tick(gs);

        /* 40t.17: safe shutdown requested from the web UI / API */
        if (s_sd_request) {
            s_sd_request = false;
            sd_begin(gs);
            last_freq = -1; last_mv = 0; paused = false;
            /* 40t.1: sd_begin blocked for ~10-30 s, so vout / rail / psu_ok / iout above describe the board BEFORE the
             * shutdown (hardware test, 40t.18: stale 10980 mV -> false FAULT in sd_tick). Nothing in this iteration may use them:
             * show the confirmed-off values (or, if the shutdown failed, a fresh reading) and start the next iteration,
             * which reads the rail again after cooling began. */
            if (s_sd_phase == MM40T_SD_FAILED) {
                uint16_t v2 = 0;
                psuyg_vout_kind_t k2 = PSUYG_VOUT_BAD;
                bool ok2 = PSUYG_read_vout(&v2, &k2) == ESP_OK && k2 == PSUYG_VOUT_VALUE;
                pm->core_voltage = ok2 ? v2 : 0;
                pm->voltage = ok2 ? v2 / 1000.0f : 0;
            } else {
                pm->core_voltage = 0;
                pm->voltage = 0;
            }
            pm->current = 0;
            pm->power = 0;
            vTaskDelay(pdMS_TO_TICKS(MM40T_POLL_MS));
            continue;
        }
        sd_tick(gs, rail, vout, vout_read_us);

        switch (s_safety.state) {
        case MM40T_STATE_RUNNING: {
            bool wants_stop = sys->mining_paused || sys->pools_unavailable;
            if (wants_stop && !paused) {
                hashboard_off(gs, false);
                s_safety.state = MM40T_STATE_OFF;
                paused = true;
                break;
            }
            mm40t_sample_t x = {
                .asic_max_c = asic_max_temp(gs), .board_c = pm->vr_temp, .psu_read_ok = psu_ok, .vout_mv = vout,
                .fan_rpm = pm->fan_rpm, .fan2_rpm = pm->fan2_rpm, .fan_duty_pct = (uint8_t) pm->fan_perc,
                .iout_valid = iout_ok, .iout_ma = iout_ma, .clock_idle = s_idle_hold,
            };
            mm40t_action_t a = mm40t_safety_running_sample(&s_safety, &x);
            if (a == MM40T_ACT_SHUTDOWN_COOL || a == MM40T_ACT_SHUTDOWN_FAULT) {
                ESP_LOGE(TAG, "TRIP: %s (ASIC %.1f C, board %.1f C, PSU %s %u mV)", mm40t_trip_string(s_safety.last_trip),
                         x.asic_max_c, x.board_c, psu_ok ? "ok" : "no reply", vout);
                costean_event_record(COSTEAN_EV_ERROR, COSTEAN_EV_CAT_SAFETY,
                                     a == MM40T_ACT_SHUTDOWN_FAULT ? "fault" : "overheat",
                                     "Safety trip: %s (ASIC %.1f C, board %.1f C)",
                                     mm40t_trip_string(s_safety.last_trip), x.asic_max_c, x.board_c);
                hashboard_off(gs, true);
                if (!s_psu_off_confirmed) {
                    /* The chips are in reset and at 50 MHz, but the PSU still shows output: do not auto-restart. */
                    s_safety.state = MM40T_STATE_FAULT;
                    a = MM40T_ACT_SHUTDOWN_FAULT;
                    sys->hardware_fault = true;
                    snprintf(sys->hardware_fault_msg, sizeof(sys->hardware_fault_msg), "%s; PSU did not switch off", mm40t_trip_string(s_safety.last_trip));
                    break;
                }
                if (a == MM40T_ACT_SHUTDOWN_FAULT) {
                    sys->hardware_fault = true;
                    snprintf(sys->hardware_fault_msg, sizeof(sys->hardware_fault_msg), "Safety off: %s",
                             mm40t_trip_string(s_safety.last_trip));
                } else if (s_safety.freq_stepped) {
                    /* 40t.5: if a scheduled profile overheated, hold the stepped-down clock for the rest of this window
                     * without overwriting the user's saved baseline frequency. */
                    taskENTER_CRITICAL(&s_sp_mux);
                    bool held = mm40t_sp_note_thermal_stepdown(&s_sp, s_safety.run_freq, s_safety.run_mv);
                    taskEXIT_CRITICAL(&s_sp_mux);
                    if (held)
                        ESP_LOGW(TAG, "Overheat during scheduled window: holding %.2f MHz until window ends, baseline unchanged", s_safety.run_freq);
                    else
                        nvs_config_set_float(NVS_CONFIG_ASIC_FREQUENCY, s_safety.run_freq);
                } else {
                    /* 40t.17: tripped in the start-up settle window or with the clock idle at 50 MHz: the saved frequency stays */
                    ESP_LOGW(TAG, "Overheat trip during start-up/idle: restart at the same %.2f MHz, saved frequency unchanged", s_safety.run_freq);
                }
                break;
            }
            /* operating point changes (baseline or scheduled profile): always re-clamped here */
            float f = mm40t_clamp_freq(s_sp.effective_freq);
            uint16_t mv = mm40t_clamp_volt_mv(s_sp.effective_mv);
            if (last_mv == 0) last_mv = s_safety.set_mv;
            if (last_freq < 0) last_freq = pm->frequency_value;
            if (s_idle_hold) {
                if (!sys->pool_ready) break;    /* idle: stay at 50 MHz until a pool has connected */
                s_idle_hold = false;
                ESP_LOGI(TAG, "A pool is connected: ramping from %.0f MHz to %.2f MHz", last_freq, f);
            }
            /* Safe order: raise voltage before ramping clock up; ramp clock down before lowering voltage. */
            if (mv > last_mv) {
                if (VCORE_set_voltage(gs, mv / 1000.0f) == ESP_OK) {
                    s_safety.set_mv = mv;
                    s_safety.run_mv = mv;
                }
                last_mv = mv;
            }
            if (fabsf(f - last_freq) > 1e-3f) {
                ESP_LOGI(TAG, "Frequency %.2f -> %.2f MHz (300 ms ramp)", last_freq, f);
                pm->frequency_value = f;
                pm->expected_hashrate = mm40t_expected_ghs(f);
                ASIC_set_frequency(gs);
                ASIC_set_nonce_space(gs);
                mm40t_chips_on_global_freq_changed(f);
                s_safety.run_freq = f;
                last_freq = f;
            }
            if (mv < last_mv) {
                if (VCORE_set_voltage(gs, mv / 1000.0f) == ESP_OK) {
                    s_safety.set_mv = mv;
                    s_safety.run_mv = mv;
                }
                last_mv = mv;
            }
            break;
        }
        case MM40T_STATE_COOLING: {
            vTaskDelay(pdMS_TO_TICKS(MM40T_COOL_CHECK_MS - MM40T_POLL_MS));
            float asic = asic_max_temp(gs);   /* usually unavailable with the board off */
            float board = board_temp();
            mm40t_action_t a = mm40t_safety_cooling_check(&s_safety, asic, board);
            ESP_LOGW(TAG, "Cooling: board %.1f C, %d/%d checks ok", board, s_safety.cool_ok_checks, MM40T_COOL_CHECKS);
            if (a == MM40T_ACT_RESTART) {
                set_overheat_flag(false);
                if (mm40t_start_hashboard(gs, false) > 0) { last_freq = pm->frequency_value; last_mv = s_safety.set_mv; }
            }
            break;
        }
        case MM40T_STATE_OFF:
            if (s_sd_phase != MM40T_SD_NONE) {
                /* shut down: never restart by itself (a restart of the miner brings mining back) */
            } else if (s_sb.mode == MM40T_SB_HOLD) {
                /* 40t.3: held at boot for scheduled standby; sb_tick() releases it */
            } else if (s_held_no_pool && !sys->mining_paused && any_pool_configured(gs)) {
                s_held_no_pool = false;
                ESP_LOGI(TAG, "A pool is configured now: starting the hashboard");
                sys->asic_status = NULL;
                if (mm40t_start_hashboard(gs, true) > 0) { last_freq = pm->frequency_value; last_mv = s_safety.set_mv; }
            } else if (paused && !(sys->mining_paused || sys->pools_unavailable)) {
                paused = false;
                if (mm40t_start_hashboard(gs, false) > 0) { last_freq = pm->frequency_value; last_mv = s_safety.set_mv; }
            }
            /* The PSU must be off here; if it reports output anyway, say so (once every 30 s). */
            if (psu_ok && vout > 2000 && !paused && !gs->ASIC_initalized && !s_idle_hold) {
                uint32_t now_s = (uint32_t) (esp_timer_get_time() / 1000000);
                if (now_s - last_psu_warn_s >= 30) {
                    last_psu_warn_s = now_s;
                    ESP_LOGW(TAG, "PSU reports %u mV while the hashboard should be off", vout);
                }
            }
            break;
        case MM40T_STATE_FAULT:
            if (PSUYG_output_on() || (psu_ok && vout > 2000)) VCORE_set_voltage(gs, 0.0f);   /* keep it off */
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(MM40T_POLL_MS));
    }
}
