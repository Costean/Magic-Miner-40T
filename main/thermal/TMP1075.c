#include <stdio.h>
#include "esp_log.h"
#include "i2c_bitaxe.h"

#include "TMP1075.h"

static const char *TAG = "TMP1075";

static i2c_master_dev_handle_t tmp1075_dev_handle[2];

static int temp_offset;
static uint8_t s_base = TMP1075_I2CADDR_DEFAULT;

uint8_t TMP1075_address(int device_index) { return (uint8_t) (s_base + (device_index ? 1 : 0)); }

/**
 * @brief Initialize the TMP1075 sensor.
 *
 * @return esp_err_t ESP_OK on success, or an error code on failure.
 */
esp_err_t TMP1075_init(int temp_offset_param, uint8_t base_addr)
{
    s_base = base_addr ? base_addr : TMP1075_I2CADDR_DEFAULT;
    ESP_ERROR_CHECK(i2c_bitaxe_add_device(s_base    , &tmp1075_dev_handle[0], TAG));
    ESP_ERROR_CHECK(i2c_bitaxe_add_device(s_base + 1, &tmp1075_dev_handle[1], TAG));

    temp_offset = temp_offset_param;

    return ESP_OK;
}

esp_err_t TMP1075_read_checked(int device_index, float *out_c)
{
    if (device_index < 0 || device_index >= 2 || out_c == NULL) return ESP_ERR_INVALID_ARG;
    uint8_t data[2];
    esp_err_t err = i2c_bitaxe_register_read(tmp1075_dev_handle[device_index], TMP1075_TEMP_REG, data, 2);
    if (err != ESP_OK) return err;
    int16_t raw_temp = (int16_t) (((uint16_t) data[0] << 8) | data[1]);
    *out_c = (raw_temp >> 4) * 0.0625f + temp_offset;
    return ESP_OK;
}

float TMP1075_read_temperature(int device_index)
{
    if (device_index < 0 || device_index >= 2) {
        ESP_LOGE(TAG, "Invalid device index");
        return -1;
    }
    
    uint8_t data[2];
    esp_err_t err = i2c_bitaxe_register_read(tmp1075_dev_handle[device_index], TMP1075_TEMP_REG, data, 2);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read temperature from device index %d: %s", device_index, esp_err_to_name(err));
        return -1;
    }

    int16_t raw_temp = ((int16_t)data[0] << 8) | data[1];
    raw_temp = raw_temp >> 4;
    float result = raw_temp * 0.0625f;
    return result + temp_offset;
}
