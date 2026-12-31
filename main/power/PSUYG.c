#include "PSUYG.h"

#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "mm40t/mm40t_core.h"

static const char *TAG = "PSUYG";

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
static SemaphoreHandle_t s_lock;
static uint16_t s_set_mv;
static bool s_on;

/* Same exchange as stock: write the frame, read back LEN+8 bytes, 300 ms timeout, up to 3 tries 50 ms apart. */
static esp_err_t xfer(const uint8_t *tx, size_t n, uint8_t *rx)
{
    if (!s_dev) return ESP_ERR_INVALID_STATE;
    esp_err_t err = ESP_FAIL;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int attempt = 0; attempt < 3; attempt++) {
        err = i2c_master_transmit_receive(s_dev, tx, n, rx, n, 300);
        if (err == ESP_OK) break;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    xSemaphoreGive(s_lock);
    if (err != ESP_OK) ESP_LOGE(TAG, "I2C transfer failed: %s", esp_err_to_name(err));
    return err;
}

esp_err_t PSUYG_init(void)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (!s_bus) {
        i2c_master_bus_config_t cfg = {
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .i2c_port = PSUYG_I2C_PORT,
            .sda_io_num = PSUYG_SDA_GPIO,
            .scl_io_num = PSUYG_SCL_GPIO,
            .glitch_ignore_cnt = 7,
            .flags.enable_internal_pullup = true,
        };
        esp_err_t err = i2c_new_master_bus(&cfg, &s_bus);
        if (err != ESP_OK) { ESP_LOGE(TAG, "I2C bus 1 init failed: %s", esp_err_to_name(err)); return err; }
        ESP_LOGI(TAG, "I2C bus 1 up (SDA %d, SCL %d)", PSUYG_SDA_GPIO, PSUYG_SCL_GPIO);
    }
    if (!s_dev) {
        i2c_device_config_t dc = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = PSUYG_I2C_ADDR, .scl_speed_hz = PSUYG_I2C_HZ };
        esp_err_t err = i2c_master_bus_add_device(s_bus, &dc, &s_dev);
        if (err != ESP_OK) { ESP_LOGE(TAG, "Failed to add PSUYG I2C device"); return err; }
    }
    /* Fail-safe: whatever state a crash/reboot left the PSU in, command its output OFF before anything else. */
    esp_err_t off = PSUYG_power(false);
    if (off != ESP_OK) ESP_LOGE(TAG, "PSU did not acknowledge OUTPUT OFF at init");
    return off;
}

bool PSUYG_is_ready(void) { return s_dev != NULL; }
uint16_t PSUYG_last_set_mv(void) { return s_set_mv; }
bool PSUYG_output_on(void) { return s_on; }
i2c_master_bus_handle_t PSUYG_bus(void) { return s_bus; }

esp_err_t PSUYG_power(bool on)
{
    uint8_t tx[16], rx[16];
    size_t n = psuyg_build_power(on, tx, sizeof tx);
    ESP_LOGI(TAG, "Powering %s PSUYG...", on ? "ON" : "OFF");
    if (on && (s_set_mv < MM40T_VOLT_MIN_MV || s_set_mv > MM40T_VOLT_MAX_MV)) {
        ESP_LOGE(TAG, "Refusing power ON: no valid voltage set");
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = xfer(tx, n, rx);
    if (err == ESP_OK) s_on = on;
    else if (!on) s_on = false;   /* assume worst case is handled by the caller (fault latch) */
    return err;
}

esp_err_t PSUYG_set_voltage_mv(uint16_t mv)
{
    if (mm40t_validate_volt(mv) != MM40T_OK) {
        ESP_LOGE(TAG, "Refusing %u mV: outside the %d-%d mV hard limit", mv, MM40T_VOLT_MIN_MV, MM40T_VOLT_MAX_MV);
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t tx[16], rx[16];
    size_t n = psuyg_build_set_vout(mv, tx, sizeof tx);
    if (!n) return ESP_ERR_INVALID_ARG;
    ESP_LOGI(TAG, "Set output %u.%02u V", mv / 1000, (mv % 1000) / 10);
    esp_err_t err = xfer(tx, n, rx);
    if (err == ESP_OK) s_set_mv = mv;
    return err;
}

static bool s_off_reply_logged;

esp_err_t PSUYG_read_vout(uint16_t *mv, psuyg_vout_kind_t *kind)
{
    uint8_t tx[16], rx[16] = {0};
    uint16_t v = 0;
    size_t n = psuyg_build_read_vout(tx, sizeof tx);
    if (mv) *mv = 0;                       /* a failed read never reports an older voltage */
    if (kind) *kind = PSUYG_VOUT_BAD;
    esp_err_t err = xfer(tx, n, rx);
    if (err != ESP_OK) return err;
    psuyg_vout_kind_t k = psuyg_classify_vout_reply(rx, n, &v);
    if (kind) *kind = k;
    if (k == PSUYG_VOUT_VALUE) {
        if (mv) *mv = v;
        s_off_reply_logged = false;
        return ESP_OK;
    }
    if (k == PSUYG_VOUT_OFF) {
        /* 40t.18: the PSU's output-off answer. Logged once per run of such replies, with the whole frame. */
        if (!s_off_reply_logged) {
            s_off_reply_logged = true;
            char hex[3 * 16 + 1];
            for (size_t i = 0; i < n && i < 16; i++) snprintf(hex + 3 * i, 4, "%02x ", rx[i]);
            ESP_LOGI(TAG, "VOUT: output-off reply (%s): the PSU output is off", hex);
        }
        return ESP_OK;
    }
    ESP_LOGW(TAG, "Unexpected VOUT reply %02x %02x %02x %02x %02x %02x %02x %02x", rx[0], rx[1], rx[2], rx[3], rx[4], rx[5], rx[6], rx[7]);
    return ESP_ERR_INVALID_RESPONSE;
}

esp_err_t PSUYG_read_vout_mv(uint16_t *mv)
{
    psuyg_vout_kind_t k;
    return PSUYG_read_vout(mv, &k);
}

esp_err_t PSUYG_read_iout_ma(uint32_t *ma)
{
    uint8_t tx[16], rx[16] = {0};
    size_t n = psuyg_build_read(PSUYG_CMD_READ_IOUT, tx, sizeof tx);
    esp_err_t err = xfer(tx, n, rx);
    if (err != ESP_OK) return err;
    return psuyg_parse_iout_reply(rx, n, ma) ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

esp_err_t PSUYG_read_vin_dv(uint16_t *dv)
{
    uint8_t tx[16], rx[16] = {0};
    size_t n = psuyg_build_read(PSUYG_CMD_READ_VIN, tx, sizeof tx);
    esp_err_t err = xfer(tx, n, rx);
    if (err != ESP_OK) return err;
    return psuyg_parse_vin_reply(rx, n, dv) ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

esp_err_t PSUYG_probe_bus1(uint8_t addr)
{
    if (!s_bus) return ESP_ERR_INVALID_STATE;
    return i2c_master_probe(s_bus, addr, 50);
}
