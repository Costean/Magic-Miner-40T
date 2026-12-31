// Costean OS: GPIO fan control + dual tachometer for the Magic Miner 40T (values match the stock firmware's setup).
#include "BSP_FAN.h"

#include "driver/ledc.h"
#include "driver/pulse_cnt.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "bsp_fan";

typedef struct {
    pcnt_unit_handle_t unit;
    int64_t last_us;
    uint16_t rpm;
} tach_t;

static tach_t s_tach[2];
static bool s_ready;

static esp_err_t tach_init(tach_t *t, int gpio)
{
    pcnt_unit_config_t ucfg = { .low_limit = -100, .high_limit = 30000 };
    ESP_RETURN_ON_ERROR(pcnt_new_unit(&ucfg, &t->unit), TAG, "pcnt unit (GPIO%d)", gpio);
    pcnt_chan_config_t ccfg = { .edge_gpio_num = gpio, .level_gpio_num = -1 };
    pcnt_channel_handle_t ch;
    ESP_RETURN_ON_ERROR(pcnt_new_channel(t->unit, &ccfg, &ch), TAG, "pcnt channel (GPIO%d)", gpio);
    ESP_RETURN_ON_ERROR(pcnt_channel_set_edge_action(ch, PCNT_CHANNEL_EDGE_ACTION_INCREASE, PCNT_CHANNEL_EDGE_ACTION_HOLD), TAG, "edge");
    ESP_RETURN_ON_ERROR(pcnt_unit_enable(t->unit), TAG, "enable");
    ESP_RETURN_ON_ERROR(pcnt_unit_clear_count(t->unit), TAG, "clear");
    ESP_RETURN_ON_ERROR(pcnt_unit_start(t->unit), TAG, "start");
    t->last_us = esp_timer_get_time();
    return ESP_OK;
}

esp_err_t BSP_FAN_init(void)
{
    ledc_timer_config_t tcfg = {
        .speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_10_BIT, .timer_num = LEDC_TIMER_0,
        .freq_hz = BSP_FAN_PWM_FREQ_HZ, .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&tcfg), TAG, "ledc timer");
    ledc_channel_config_t ccfg = {
        .gpio_num = BSP_FAN_PWM_GPIO, .speed_mode = LEDC_LOW_SPEED_MODE, .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0, .duty = 0, .hpoint = 0,
    };
    ESP_RETURN_ON_ERROR(ledc_channel_config(&ccfg), TAG, "ledc channel");
    ESP_RETURN_ON_ERROR(tach_init(&s_tach[0], BSP_FAN_TACH1_GPIO), TAG, "tach 1");
    ESP_RETURN_ON_ERROR(tach_init(&s_tach[1], BSP_FAN_TACH2_GPIO), TAG, "tach 2");
    s_ready = true;
    ESP_LOGI(TAG, "GPIO fan PWM on GPIO%d (%d Hz, %d-bit), tachs on GPIO%d/GPIO%d", BSP_FAN_PWM_GPIO, BSP_FAN_PWM_FREQ_HZ,
             BSP_FAN_PWM_BITS, BSP_FAN_TACH1_GPIO, BSP_FAN_TACH2_GPIO);
    return ESP_OK;
}

esp_err_t BSP_FAN_set_speed(float fraction)
{
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    if (!(fraction > 0.0f)) fraction = 0.0f;   /* also catches NAN */
    if (fraction > 1.0f) fraction = 1.0f;
    uint32_t duty = (uint32_t) (fraction * 1023.0f);
    ESP_RETURN_ON_ERROR(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty), TAG, "set duty");
    return ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

uint16_t BSP_FAN_get_rpm(int fan)
{
    if (!s_ready || fan < 0 || fan > 1) return 0;
    tach_t *t = &s_tach[fan];
    int64_t now = esp_timer_get_time();
    int64_t dt = now - t->last_us;
    if (dt < BSP_FAN_RPM_WINDOW_MS * 1000LL) return t->rpm;
    int count = 0;
    if (pcnt_unit_get_count(t->unit, &count) != ESP_OK) return t->rpm;
    pcnt_unit_clear_count(t->unit);
    t->last_us = now;
    float rpm = count > 0 ? (float) count / BSP_FAN_PULSES_PER_REV * 60.0f * 1e6f / (float) dt : 0.0f;
    t->rpm = rpm > 65535.0f ? 65535 : (uint16_t) rpm;
    return t->rpm;
}
