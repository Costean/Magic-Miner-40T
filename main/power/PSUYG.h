// Costean OS - YeeGo PSU ("PSUYG") driver for the Magic Miner 40T. I2C bus 1 (SDA GPIO20, SCL GPIO21), address 0x01, 100 kHz.
// Every voltage goes through the hard clamp in mm40t_core (10500-11700 mV since 40t.16); out-of-range requests are refused.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/i2c_master.h"
#include "mm40t/mm40t_core.h"

#define PSUYG_I2C_PORT 1
#define PSUYG_SDA_GPIO 20
#define PSUYG_SCL_GPIO 21
#define PSUYG_I2C_HZ 100000

esp_err_t PSUYG_init(void);                 /* creates bus 1, adds the device, then commands OUTPUT OFF */
bool PSUYG_is_ready(void);
esp_err_t PSUYG_power(bool on);
esp_err_t PSUYG_set_voltage_mv(uint16_t mv); /* refuses outside the clamp, never powers on by itself */
esp_err_t PSUYG_read_vout_mv(uint16_t *mv);
/* 40t.18: one VOUT read, classified. ESP_OK = the PSU answered (kind VALUE or OFF, mv 0 for OFF);
 * ESP_ERR_INVALID_RESPONSE = answered without a PSUYG frame; other errors = no answer (I2C failure). mv is always set. */
esp_err_t PSUYG_read_vout(uint16_t *mv, psuyg_vout_kind_t *kind);
esp_err_t PSUYG_read_iout_ma(uint32_t *ma);  /* stock cmd 0x87: output current (read only) */
esp_err_t PSUYG_read_vin_dv(uint16_t *dv);   /* stock cmd 0x04: AC input volts in 0.1 V (read only) */
uint16_t PSUYG_last_set_mv(void);
bool PSUYG_output_on(void);
/* Read-only presence check of an address on bus 1 (used by the boot-time I2C probe) */
esp_err_t PSUYG_probe_bus1(uint8_t addr);
i2c_master_bus_handle_t PSUYG_bus(void);
