#ifndef TMP1075_H_
#define TMP1075_H_

#include <stdint.h>
#include "esp_err.h"

#define TMP1075_I2CADDR_DEFAULT 0x4A  ///< TMP1075 i2c address (most boards; HQ01 uses 0x48/0x49)
#define TMP1075_TEMP_REG 0x00         ///< Temperature register
#define TMP1075_CONFIG_REG 0x01       ///< Configuration register
#define TMP1075_LOW_LIMIT 0x02        ///< Low limit register
#define TMP1075_HIGH_LIMIT 0x03       ///< High limit register
#define TMP1075_DEVICE_ID 0x0F        ///< Device ID register

float TMP1075_read_temperature(int);
/* Same read, but an I2C error is reported instead of being returned as -1 degrees. */
esp_err_t TMP1075_read_checked(int device_index, float *out_c);
/* base_addr 0 = TMP1075_I2CADDR_DEFAULT; the second sensor is base_addr + 1 */
esp_err_t TMP1075_init(int temp_offset_param, uint8_t base_addr);
uint8_t TMP1075_address(int device_index);

#endif /* TMP1075_H_ */
