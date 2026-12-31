#include "mm40t_api.h"

#include <string.h>
#include <stdlib.h>
#include "esp_log.h"
#include "global_state.h"
#include "nvs_config.h"
#include "connect.h"
#include "mm40t_core.h"
#include "mm40t_power.h"
#include "mm40t_lcd.h"
#include "mm40t_die_temp.h"
#include "costean/costean_core.h"

static const char *TAG = "mm40t_api";

static void read_current(mm40t_perf_t *c)
{
    memset(c, 0, sizeof(*c));
    c->freq_mhz = nvs_config_get_float(NVS_CONFIG_ASIC_FREQUENCY);
    c->volt_mv = nvs_config_get_u16(NVS_CONFIG_ASIC_VOLTAGE);
    c->temp_target = (uint8_t) nvs_config_get_u16(NVS_CONFIG_TEMP_TARGET);
    c->fan_auto = nvs_config_get_bool(NVS_CONFIG_AUTO_FAN_SPEED);
    c->fan_manual_pct = (uint8_t) nvs_config_get_u16(NVS_CONFIG_MANUAL_FAN_SPEED);
    char *h = nvs_config_get_string(NVS_CONFIG_HOSTNAME);
    if (h) { strncpy(c->hostname, h, sizeof(c->hostname) - 1); free(h); }
}

cJSON *mm40t_status_json(GlobalState *gs)
{
    mm40t_perf_t c;
    read_current(&c);
    cJSON *r = cJSON_CreateObject();
    mm40t_profile_t p = mm40t_profile_match(c.freq_mhz, c.volt_mv);
    static const char *keys[] = {"power_saving", "balanced", "performance", "custom"};
    cJSON_AddStringToObject(r, "profile", keys[p]);
    cJSON_AddNumberToObject(r, "frequency", c.freq_mhz);
    cJSON_AddNumberToObject(r, "coreVoltage", c.volt_mv);
    cJSON_AddNumberToObject(r, "temptarget", c.temp_target);
    cJSON_AddBoolToObject(r, "autofanspeed", c.fan_auto);
    cJSON_AddNumberToObject(r, "manualFanSpeed", c.fan_manual_pct);
    cJSON_AddStringToObject(r, "hostname", c.hostname);
    cJSON_AddNumberToObject(r, "expectedHashrateGhs", mm40t_expected_ghs(c.freq_mhz));

    cJSON *lim = cJSON_AddObjectToObject(r, "limits");
    cJSON_AddNumberToObject(lim, "freqMin", MM40T_FREQ_MIN_MHZ);
    cJSON_AddNumberToObject(lim, "freqMax", MM40T_FREQ_MAX_MHZ);
    cJSON_AddNumberToObject(lim, "freqStep", MM40T_FREQ_GRID_MHZ);
    cJSON_AddNumberToObject(lim, "voltMin", MM40T_VOLT_MIN_MV);
    cJSON_AddNumberToObject(lim, "voltMax", MM40T_VOLT_MAX_MV);
    cJSON_AddNumberToObject(lim, "tempMin", MM40T_TEMP_TARGET_MIN);
    cJSON_AddNumberToObject(lim, "tempMax", MM40T_TEMP_TARGET_MAX);
    cJSON_AddNumberToObject(lim, "fanMin", MM40T_FAN_MANUAL_MIN);

    {   /* 40t.5: separately saved Custom profile (survives switching presets and reboots) */
        mm40t_custom_profile_t cp;
        mm40t_custom_profile_get(&cp);
        cJSON *cpo = cJSON_AddObjectToObject(r, "customProfile");
        cJSON_AddBoolToObject(cpo, "saved", cp.saved);
        if (cp.saved) {
            cJSON_AddNumberToObject(cpo, "frequency", cp.freq_mhz);
            cJSON_AddNumberToObject(cpo, "coreVoltage", cp.volt_mv);
            cJSON_AddNumberToObject(cpo, "expectedHashrateGhs", mm40t_expected_ghs(cp.freq_mhz));
        } else {
            cJSON_AddNullToObject(cpo, "frequency");
            cJSON_AddNullToObject(cpo, "coreVoltage");
            cJSON_AddNullToObject(cpo, "expectedHashrateGhs");
        }
    }
    {   /* 40t.5: live scheduled profile state (effective operating point vs saved baseline) */
        mm40t_sched_profile_status_t sp;
        mm40t_sched_profile_status(&sp);
        cJSON *spo = cJSON_AddObjectToObject(r, "scheduledProfile");
        cJSON_AddStringToObject(spo, "mode", mm40t_sp_mode_key(sp.mode));
        cJSON_AddBoolToObject(spo, "active", sp.active);
        cJSON_AddStringToObject(spo, "profile", mm40t_sp_code_key(sp.scheduled_profile));
        cJSON_AddStringToObject(spo, "effectiveProfile", keys[sp.effective_profile <= 3 ? sp.effective_profile : 3]);
        cJSON_AddNumberToObject(spo, "effectiveFrequency", sp.effective_freq);
        cJSON_AddNumberToObject(spo, "effectiveVoltage", sp.effective_mv);
        cJSON_AddStringToObject(spo, "window", sp.window);
        if (sp.next_change_local) {
            char hm[8];
            mm40t_sb_hhmm(sp.next_change_local, hm, sizeof hm);
            cJSON_AddNumberToObject(spo, "nextChangeLocal", (double) sp.next_change_local);
            cJSON_AddStringToObject(spo, "nextChangeHHMM", hm);
        } else cJSON_AddNullToObject(spo, "nextChangeLocal");
    }

    cJSON *profiles = cJSON_AddArrayToObject(r, "profiles");
    for (int i = 0; i < 3; i++) {
        const mm40t_profile_info_t *pi = mm40t_profile_info((mm40t_profile_t) i);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "key", pi->key);
        cJSON_AddStringToObject(o, "name", pi->name);
        cJSON_AddNumberToObject(o, "frequency", pi->freq_mhz);
        cJSON_AddNumberToObject(o, "coreVoltage", pi->volt_mv);
        cJSON_AddNumberToObject(o, "temptarget", pi->temp_target);
        cJSON_AddItemToArray(profiles, o);
    }

    const mm40t_safety_t *s = mm40t_safety_state();
    cJSON *sa = cJSON_AddObjectToObject(r, "safety");
    cJSON_AddStringToObject(sa, "state", mm40t_state_string());
    cJSON_AddStringToObject(sa, "lastTrip", mm40t_trip_string(s->last_trip));
    cJSON_AddNumberToObject(sa, "trips", s->trips);
    cJSON_AddNumberToObject(sa, "runFrequency", s->run_freq);
    cJSON_AddNumberToObject(sa, "runVoltage", s->run_mv);
    cJSON_AddStringToObject(sa, "hashboard", mm40t_hashboard_string());
    cJSON_AddBoolToObject(sa, "psuOffConfirmed", mm40t_psu_off_confirmed());
    cJSON_AddNumberToObject(sa, "psuReadbackMv", gs->POWER_MANAGEMENT_MODULE.core_voltage);
    cJSON_AddBoolToObject(sa, "lastTripThermal", mm40t_trip_is_thermal(s->last_trip));   /* 40t.17: only these are "overheat" */
    /* 40t.17: safe shutdown status (POST /api/costean/shutdown) */
    mm40t_sd_phase_t ph = mm40t_shutdown_phase();
    cJSON *sd = cJSON_AddObjectToObject(r, "shutdown");
    cJSON_AddStringToObject(sd, "phase", mm40t_sd_phase_key(ph));
    cJSON_AddBoolToObject(sd, "safeToUnplug", ph == MM40T_SD_SAFE);
    cJSON_AddNumberToObject(sd, "railMv", mm40t_shutdown_rail_mv());
    cJSON_AddNumberToObject(sd, "coolSeconds", mm40t_shutdown_cool_s());
    cJSON_AddNumberToObject(sd, "coolTargetC", MM40T_SD_COOL_C);
    int lo = mm40t_last_poweroff_clean();
    cJSON_AddStringToObject(sd, "lastPowerOff", lo == 1 ? "clean" : lo == 0 ? "not clean" : "unknown");
    {   /* 40t.3: scheduled standby (Schedules tab, dashboard, Home Assistant) */
        mm40t_standby_status_t sb;
        mm40t_standby_status(&sb);
        cJSON *so = cJSON_AddObjectToObject(r, "standby");
        cJSON_AddStringToObject(so, "mode", mm40t_sb_mode_key(sb.mode));   /* run hold standby override manual_off */
        cJSON_AddBoolToObject(so, "schedulesOn", sb.enabled);
        cJSON_AddBoolToObject(so, "clockValid", sb.clock_valid);
        cJSON_AddBoolToObject(so, "inStandbyWindow", sb.standby_window_now);
        cJSON_AddStringToObject(so, "window", sb.window);
        if (sb.next_change_local) {
            char hm[8];
            mm40t_sb_hhmm(sb.next_change_local, hm, sizeof hm);
            cJSON_AddNumberToObject(so, "nextChangeLocal", (double) sb.next_change_local);
            cJSON_AddStringToObject(so, "nextChange", sb.standby_window_now ? "run" : "standby");
            cJSON_AddStringToObject(so, "nextChangeHHMM", hm);
        } else cJSON_AddNullToObject(so, "nextChangeLocal");
        if (sb.local_now) cJSON_AddNumberToObject(so, "localNow", (double) sb.local_now);
        cJSON_AddBoolToObject(so, "holdTimedOut", sb.hold_timed_out);
        cJSON_AddNumberToObject(so, "fanPct", MM40T_FAN_MANUAL_MIN);
    }
    cJSON *ps = cJSON_AddObjectToObject(r, "psu");
    cJSON_AddNumberToObject(ps, "outputMv", gs->POWER_MANAGEMENT_MODULE.core_voltage);
    cJSON_AddNumberToObject(ps, "currentA", mm40t_round_to(gs->POWER_MANAGEMENT_MODULE.current / 1000.0f, 1));
    cJSON_AddNumberToObject(ps, "powerW", mm40t_round_to(gs->POWER_MANAGEMENT_MODULE.power, 0));
    cJSON_AddBoolToObject(ps, "powerEstimated", gs->POWER_MANAGEMENT_MODULE.power_estimated);
    cJSON_AddNumberToObject(ps, "acInputV", mm40t_round_to(gs->POWER_MANAGEMENT_MODULE.ac_input_v, 1));
    cJSON_AddNumberToObject(sa, "boardTemp", mm40t_round_to(gs->POWER_MANAGEMENT_MODULE.vr_temp, 1));
    {   /* 40t.4: failover auto-reboot setting and live status */
        mm40t_failover_status_t fo;
        mm40t_failover_status(&fo);
        cJSON_AddNumberToObject(r, "failoverRebootMin", fo.reboot_min);
        cJSON *foo = cJSON_AddObjectToObject(r, "failover");
        cJSON_AddNumberToObject(foo, "rebootMin", fo.reboot_min);
        cJSON_AddStringToObject(foo, "state", mm40t_fo_state_key(fo.state));
        cJSON_AddNumberToObject(foo, "onFallbackSeconds", fo.on_fallback_s);
        cJSON_AddNumberToObject(foo, "nextProbeSeconds", fo.next_probe_s);
        cJSON_AddNumberToObject(foo, "probeFailedCount", fo.probe_failed_count);
        cJSON_AddBoolToObject(foo, "lastProbeOk", fo.last_probe_ok);
    }
        cJSON *lc = cJSON_AddObjectToObject(r, "lcd");
    cJSON_AddBoolToObject(lc, "running", mm40t_lcd_running());
    cJSON_AddNumberToObject(lc, "orientation", mm40t_lcd_get_orientation());   /* 0..3, bit0 mirror X, bit1 mirror Y */
    {   /* 40t.2: what the front LCD shows now and why (schedule window / screen timeout / always-lit screens) */
        mm40t_lcd_screen_status_t ss;
        mm40t_lcd_screen_status(&ss);
        static const char *modes[] = {"normal", "dim", "off"};
        char win[24] = "", tz[32] = "";
        costean_screen_window_name(win, sizeof win);
        costean_timezone(tz, sizeof tz);
        cJSON_AddStringToObject(lc, "screen", modes[ss.mode <= 2 ? ss.mode : 0]);
        cJSON_AddStringToObject(lc, "screenReason", mm40t_scr_reason_key(ss.reason));
        cJSON_AddStringToObject(lc, "scheduleScreen", modes[ss.sched_mode <= 2 ? ss.sched_mode : 0]);
        cJSON_AddStringToObject(lc, "scheduleWindow", win);
        cJSON_AddNumberToObject(lc, "timeoutMin", ss.timeout_min);
        if (ss.timeout_left_s >= 0) cJSON_AddNumberToObject(lc, "timeoutLeftS", ss.timeout_left_s);
        else cJSON_AddNullToObject(lc, "timeoutLeftS");
        cJSON_AddStringToObject(lc, "timeZone", tz);
    }

    const mm40t_probe_t *pr = mm40t_probe_result();
    cJSON *pb = cJSON_AddObjectToObject(r, "i2cProbe");
    cJSON_AddBoolToObject(pb, "bus0Emc2103", pr->bus0_emc2103);
    cJSON_AddBoolToObject(pb, "bus0Tmp1075", pr->bus0_tmp1075a || pr->bus0_tmp1075b);
    cJSON_AddBoolToObject(pb, "bus1Emc2103", pr->bus1_emc2103);
    cJSON_AddBoolToObject(pb, "bus1Tmp1075", pr->bus1_tmp1075a || pr->bus1_tmp1075b);
    cJSON_AddBoolToObject(pb, "bus1Psu", pr->bus1_psu);
    cJSON_AddItemToObject(r, "dieTemp", mm40t_die_temp_status_json(gs));
    return r;
}

const char *mm40t_patch(GlobalState *gs, const cJSON *o)
{
    (void) gs;
    if (!cJSON_IsObject(o)) return "mm40t: expected an object";
    mm40t_perf_req_t q;
    memset(&q, 0, sizeof(q));
    const cJSON *it;
    if ((it = cJSON_GetObjectItem(o, "profile"))) {
        if (!cJSON_IsString(it)) return mm40t_err_string(MM40T_ERR_PROFILE);
        q.profile = mm40t_profile_from_key(it->valuestring);
        if (q.profile < 0) return mm40t_err_string(MM40T_ERR_PROFILE);
        q.has_profile = true;
    }
    if ((it = cJSON_GetObjectItem(o, "frequency"))) { if (!cJSON_IsNumber(it)) return "frequency must be a number"; q.has_freq = true; q.freq_mhz = (float) it->valuedouble; }
    if ((it = cJSON_GetObjectItem(o, "coreVoltage"))) { if (!cJSON_IsNumber(it)) return "coreVoltage must be a number"; q.has_volt = true; q.volt_mv = (int) it->valuedouble; }
    if ((it = cJSON_GetObjectItem(o, "temptarget"))) { if (!cJSON_IsNumber(it)) return "temptarget must be a number"; q.has_temp = true; q.temp_target = (int) it->valuedouble; }
    if ((it = cJSON_GetObjectItem(o, "autofanspeed"))) { if (!cJSON_IsBool(it)) return "autofanspeed must be true/false"; q.has_fan_auto = true; q.fan_auto = cJSON_IsTrue(it); }
    if ((it = cJSON_GetObjectItem(o, "manualFanSpeed"))) { if (!cJSON_IsNumber(it)) return "manualFanSpeed must be a number"; q.has_fan_manual = true; q.fan_manual_pct = (int) it->valuedouble; }
    if ((it = cJSON_GetObjectItem(o, "hostname"))) { if (!cJSON_IsString(it)) return mm40t_err_string(MM40T_ERR_HOSTNAME); q.has_hostname = true; q.hostname = it->valuestring; }

    if ((it = cJSON_GetObjectItem(o, "lcdOrientation"))) {
        if (!cJSON_IsNumber(it) || it->valuedouble < 0 || it->valuedouble > 3) return "lcdOrientation must be 0, 1, 2 or 3";
        if (!mm40t_lcd_set_orientation((uint8_t) it->valuedouble)) return "front LCD is not running";
    }

    if ((it = cJSON_GetObjectItem(o, "failoverRebootMin"))) {   /* 40t.4: 0 = Off, or 5..1440 min */
        if (!cJSON_IsNumber(it)) return "failoverRebootMin must be a number (0 or 5..1440)";
        int m = (int) it->valuedouble;
        if ((double) m != it->valuedouble || !mm40t_fo_valid_min(m))
            return "failoverRebootMin must be 0 (off) or 5..1440 minutes";
        if (!mm40t_set_failover_reboot_min((uint16_t) m)) return "could not save failoverRebootMin";
    }

        if ((it = cJSON_GetObjectItem(o, "lcdWake"))) {   /* 40t.2: light a timed-out screen and restart the timeout */
        if (!cJSON_IsBool(it)) return "lcdWake must be true/false";
        if (cJSON_IsTrue(it)) mm40t_lcd_wake();
    }

    if ((it = cJSON_GetObjectItem(o, "dieTempSafetyUse"))) {
        if (cJSON_IsTrue(it)) {
            return "Per-chip die temperature is display-only in 40t.7 and cannot drive thermal safety";
        }
    }
    if ((it = cJSON_GetObjectItem(o, "dieTempEnabled"))) {
        if (!cJSON_IsBool(it)) return "dieTempEnabled must be a boolean";
        mm40t_die_temp_set_enabled(cJSON_IsTrue(it));
    }

    if ((it = cJSON_GetObjectItem(o, "lcdTestBlock"))) {   /* shows the BLOCK FOUND screen for N seconds (5..120) with a TEST footer */
        if (!cJSON_IsNumber(it) && !cJSON_IsTrue(it)) return "lcdTestBlock must be a number of seconds (5..120)";
        ESP_LOGI(TAG, "lcdTestBlock request received");
        if (!mm40t_lcd_test_block(cJSON_IsNumber(it) ? (int) it->valuedouble : 30)) return "front LCD is not running";
    }

    /* 40t.5: save Custom profile independently without changing the active preset */
    if ((it = cJSON_GetObjectItem(o, "customProfile"))) {
        if (!cJSON_IsObject(it)) return "customProfile must be an object";
        const cJSON *cf = cJSON_GetObjectItem(it, "frequency");
        const cJSON *cv = cJSON_GetObjectItem(it, "coreVoltage");
        if (!cf || !cJSON_IsNumber(cf) || !cv || !cJSON_IsNumber(cv))
            return "customProfile requires numeric frequency and coreVoltage";
        mm40t_err_t ce = mm40t_custom_profile_save((float) cf->valuedouble, (int) cv->valuedouble);
        if (ce != MM40T_OK) return mm40t_err_string(ce);
    }

    /* 40t.5: selecting profile "custom" without explicit freq/volt loads the saved Custom profile if present */
    if (q.has_profile && q.profile == MM40T_PROFILE_CUSTOM && !q.has_freq && !q.has_volt) {
        mm40t_custom_profile_t cp;
        mm40t_custom_profile_get(&cp);
        if (cp.saved) {
            q.has_freq = true; q.freq_mhz = cp.freq_mhz;
            q.has_volt = true; q.volt_mv = cp.volt_mv;
        }
    }

    mm40t_perf_t cur, out;
    read_current(&cur);
    mm40t_err_t e = mm40t_perf_apply(&cur, &q, &out);
    if (e != MM40T_OK) return mm40t_err_string(e);

    if (out.freq_mhz != cur.freq_mhz) nvs_config_set_float(NVS_CONFIG_ASIC_FREQUENCY, out.freq_mhz);
    if (out.volt_mv != cur.volt_mv) nvs_config_set_u16(NVS_CONFIG_ASIC_VOLTAGE, out.volt_mv);
    if (out.temp_target != cur.temp_target) nvs_config_set_u16(NVS_CONFIG_TEMP_TARGET, out.temp_target);
    if (out.fan_auto != cur.fan_auto) nvs_config_set_bool(NVS_CONFIG_AUTO_FAN_SPEED, out.fan_auto);
    if (out.fan_manual_pct != cur.fan_manual_pct) nvs_config_set_u16(NVS_CONFIG_MANUAL_FAN_SPEED, out.fan_manual_pct);
    if (strcmp(out.hostname, cur.hostname) != 0) {
        nvs_config_set_string(NVS_CONFIG_HOSTNAME, out.hostname);
        esp_err_t err = wifi_apply_hostname(out.hostname);   /* DHCP + mDNS */
        if (err != ESP_OK) ESP_LOGW(TAG, "hostname saved, applies after restart (%s)", esp_err_to_name(err));
    }
    /* 40t.5: applying Custom also updates the saved Custom profile; any manual tuning change overrides an active window */
    if ((q.has_profile && q.profile == MM40T_PROFILE_CUSTOM)
        || ((q.has_freq || q.has_volt) && mm40t_profile_match(out.freq_mhz, out.volt_mv) == MM40T_PROFILE_CUSTOM)) {
        mm40t_custom_profile_save(out.freq_mhz, out.volt_mv);
    }
    if (q.has_profile || q.has_freq || q.has_volt) {
        mm40t_sched_profile_note_manual_change();
    }
    ESP_LOGI(TAG, "Performance: %.2f MHz / %u mV, target %u C, fan %s %u %%", out.freq_mhz, out.volt_mv, out.temp_target,
             out.fan_auto ? "auto" : "manual", out.fan_manual_pct);
    return NULL;
}

const char *mm40t_check_system_patch(const cJSON *root)
{
    const cJSON *it;
    if ((it = cJSON_GetObjectItem(root, "frequency")) && cJSON_IsNumber(it)) {
        mm40t_err_t e = mm40t_validate_freq((float) it->valuedouble); if (e) return mm40t_err_string(e);
    }
    if ((it = cJSON_GetObjectItem(root, "coreVoltage")) && cJSON_IsNumber(it)) {
        mm40t_err_t e = mm40t_validate_volt((int) it->valuedouble); if (e) return mm40t_err_string(e);
    }
    if ((it = cJSON_GetObjectItem(root, "temptarget")) && cJSON_IsNumber(it)) {
        mm40t_err_t e = mm40t_validate_temp_target((int) it->valuedouble); if (e) return mm40t_err_string(e);
    }
    if ((it = cJSON_GetObjectItem(root, "manualFanSpeed")) && cJSON_IsNumber(it)) {
        mm40t_err_t e = mm40t_validate_fan_manual((int) it->valuedouble); if (e) return mm40t_err_string(e);
    }
    if ((it = cJSON_GetObjectItem(root, "minFanSpeed")) && cJSON_IsNumber(it) && it->valuedouble < MM40T_FAN_MANUAL_MIN) {
        return mm40t_err_string(MM40T_ERR_FAN_RANGE);
    }
    if ((it = cJSON_GetObjectItem(root, "hostname")) && cJSON_IsString(it)) {
        mm40t_err_t e = mm40t_validate_hostname(it->valuestring); if (e) return mm40t_err_string(e);
    }
    return NULL;
}
