// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "esp_err.h"
#include "i2c_bus.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Internal shared-bus access: GPIO39 SDA / GPIO21 SCL, 3.3 V side.
 * Serializes an entire sensor operation against camera/presence operations.
 * On success the caller must release; on failure it must not release.
 * Task context only. The returned bus is owned by the Grove camera module. */
esp_err_t grove_i2c_acquire(i2c_bus_handle_t *bus, int wait_ms);
void grove_i2c_release(void);

#ifdef __cplusplus
}
#endif
