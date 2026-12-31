// Costean OS: fans driven straight from the ESP32-P4 (Magic Miner 40T / HQ01): LEDC PWM out + two PCNT tach inputs.
#pragma once
#include <stdint.h>
#include "esp_err.h"

#define BSP_FAN_PWM_GPIO 12          /* stock BSP_FAN_init: LEDC channel 0, timer 0, low-speed mode */
#define BSP_FAN_PWM_FREQ_HZ 25000
#define BSP_FAN_PWM_BITS 10          /* duty 0..1023, not inverted */
#define BSP_FAN_TACH1_GPIO 2         /* PCNT, rising edges */
#define BSP_FAN_TACH2_GPIO 3
#define BSP_FAN_PULSES_PER_REV 2
#define BSP_FAN_RPM_WINDOW_MS 1000   /* the fan task polls every 100 ms; rpm is counted over >= 1 s */

esp_err_t BSP_FAN_init(void);
esp_err_t BSP_FAN_set_speed(float fraction);   /* 0.0 .. 1.0 */
uint16_t BSP_FAN_get_rpm(int fan);             /* fan 0 = tach GPIO2, fan 1 = tach GPIO3 */
