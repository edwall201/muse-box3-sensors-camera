// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* One fresh VL53L0X single-shot reading, in millimetres; no background task.
 * Shares GPIO39/21 with the Grove camera, at 7-bit address 0x29.
 * Lazily initializes/calibrates on first use. May block waiting up to 5 s
 * for the camera plus initialization/ranging (each sensor poll <=250 ms).
 * ESP_OK means the device reported a completed, hardware-valid range.
 * Other returns include busy (ESP_ERR_INVALID_STATE), timeout, I2C errors,
 * wrong model (ESP_ERR_NOT_FOUND), and invalid range (ESP_ERR_INVALID_RESPONSE).
 * On any failure *distance_mm is zero; callers must check the return value.
 * Task context only. Does not identify the object or perform motion control.
 */
esp_err_t distance_sensor_read(uint16_t *distance_mm);

/* USB diagnostic: >distance_read -> @distance {"ok":true,"distance_mm":...} */
bool distance_sensor_console_command(const char *line);

#ifdef __cplusplus
}
#endif
