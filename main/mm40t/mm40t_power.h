// Costean OS - Magic Miner 40T power/safety runtime (replaces POWER_MANAGEMENT_task on this board).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "mm40t_core.h"

typedef struct GlobalState GlobalState;

typedef struct {
    bool bus0_emc2103, bus0_tmp1075a, bus0_tmp1075b;
    bool bus1_emc2103, bus1_tmp1075a, bus1_tmp1075b, bus1_psu;
    bool thermal_on_expected_bus;   /* EMC2103 found on bus 0 (the assumed layout) */
} mm40t_probe_t;

/* NVS: first-boot defaults (Power Saving), one-time copy of the stock Wi-Fi/hostname keys, and re-validation of the
 * saved operating point every boot (anything outside the clamp is reset to Power Saving). Call before wifi_init. */
void mm40t_settings_boot(GlobalState *gs);
/* First Costean OS boot over stock only: carries stock's primary/fallback pool (NVS keys stratum_*, fb_*) into pool slots
 * 1/2 when those still hold the built-in placeholder. Stock keys are only read. Call after nvs_config_init() and
 * before SYSTEM_init_system() (which loads the pools into GlobalState). */
void mm40t_stock_pool_migrate(void);
/* Read-only I2C presence probe of both buses. Call after the bus-0 init and VCORE_init (bus 1). */
void mm40t_probe_buses(GlobalState *gs);
const mm40t_probe_t *mm40t_probe_result(void);

/* Powers the hashboard (PSU on at the clamped saved voltage), enumerates the chain and refuses to continue with
 * fewer than 30 chips (PSU off again, fault latched). Returns the chip count, or 0 when it is not mining. */
uint8_t mm40t_start_hashboard(GlobalState *gs, bool cold_boot);

/* Boot entry: holds the board OFF when no pool is configured (returns 1, tasks still start), otherwise powers it
 * and enumerates the chain at an idle 50 MHz clock until a pool is ready. 0 = hardware failure (not mining). */
uint8_t mm40t_boot_hashboard(GlobalState *gs);
bool mm40t_hashboard_held(void);          /* no pool configured: PSU off */
bool mm40t_hashboard_idle(void);          /* powered, clock at 50 MHz, waiting for a pool */
bool mm40t_psu_off_confirmed(void);       /* last OFF command was seen to drop the PSU output */

/* 40t.17 safe shutdown. mm40t_request_shutdown() only flags the request (safe from the HTTP task); the power task ramps
 * the clock and voltage down, switches the rail off, cools and then reports SAFE. false = one is already under way/done. */
bool mm40t_request_shutdown(void);
mm40t_sd_phase_t mm40t_shutdown_phase(void);
int mm40t_shutdown_fan_pct(void);         /* fan override for the fan task: -1 = none */
uint16_t mm40t_shutdown_rail_mv(void);    /* last rail readback after OFF */
uint32_t mm40t_shutdown_cool_s(void);     /* seconds of cooling so far */
int mm40t_last_poweroff_clean(void);      /* 1 clean, 0 not clean, -1 unknown (first boot with the marker) */

/* 40t.3 scheduled standby (logic and rules in mm40t_standby.h). */
#include "mm40t_standby.h"
typedef struct {
    mm40t_sb_mode_t mode;
    bool sched_loaded, clock_valid, enabled;
    bool standby_window_now;     /* schedules on and a standby window active now */
    bool hold_timed_out;
    char window[20];             /* name of that window */
    int64_t next_change_local;   /* local epoch s of the next standby start/end, 0 = none */
    int64_t local_now;
} mm40t_standby_status_t;
void mm40t_standby_status(mm40t_standby_status_t *out);
void mm40t_standby_note_manual_shutdown(void);   /* HTTP: Shut down pressed (rule b) */
bool mm40t_standby_manual_start(void);           /* HTTP: Start mining pressed; true = override flag saved (rule c) */

/* 40t.4 failover auto-reboot (logic and guards in mm40t_failover.h). */
#include "mm40t_failover.h"
typedef struct {
    uint16_t reboot_min;         /* 0 = Off, 5..1440 min */
    mm40t_fo_state_t state;
    uint32_t on_fallback_s;
    uint32_t next_probe_s;
    uint32_t probe_failed_count;
    bool last_probe_ok;
} mm40t_failover_status_t;
uint16_t mm40t_failover_reboot_min(void);
bool mm40t_set_failover_reboot_min(uint16_t min);
void mm40t_failover_status(mm40t_failover_status_t *out);

/* 40t.5 scheduled performance profiles + saved Custom profile (logic in mm40t_sched_profile.h). */
#include "mm40t_sched_profile.h"
typedef struct {
    mm40t_sp_mode_t mode;
    bool active;                 /* true when mode == MM40T_SP_SCHEDULED */
    uint8_t scheduled_profile;   /* 0 = none, 1..4 = MM40T_SP_CODE_* */
    mm40t_profile_t effective_profile;
    float effective_freq;
    uint16_t effective_mv;
    char window[20];
    int64_t next_change_local;   /* local epoch s of next profile change, 0 = none */
} mm40t_sched_profile_status_t;
void mm40t_custom_profile_get(mm40t_custom_profile_t *out);
bool mm40t_custom_profile_is_saved(void);
mm40t_err_t mm40t_custom_profile_save(float freq_mhz, int volt_mv);
void mm40t_sched_profile_note_manual_change(void);
void mm40t_sched_profile_status(mm40t_sched_profile_status_t *out);

void mm40t_log_started(void);   /* start-up line: real profile and trips */

void MM40T_POWER_task(void *pvParameters);

/* Status for the API / UI */
const mm40t_safety_t *mm40t_safety_state(void);
const char *mm40t_state_string(void);
const char *mm40t_hashboard_string(void);   /* "running", "idle: waiting for a pool", "off: no pool configured", ... */
