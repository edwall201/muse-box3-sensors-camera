// SPDX-License-Identifier: Apache-2.0
#include "distance_sensor.h"

#include <atomic>
#include <cstdio>
#include <cstring>

#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "grove_i2c.h"
#include "vl53l0x/VL53L0X.h"

namespace {
constexpr unsigned ADDRESS = 0x29; // 7-bit; ST's 0x52 includes the R/W bit.
constexpr unsigned BUS_HZ = 200000;
constexpr int CAMERA_WAIT_MS = 5000;
constexpr uint16_t POLL_TIMEOUT_MS = 250;

i2c_bus_device_handle_t s_device;
VL53L0X s_sensor;
bool s_initialized;
std::atomic<bool> s_console_busy{false};

esp_err_t initialize()
{
    // Restore page zero after an interrupted operation, then reset the sensor.
    // Retry on the next request after unplug/replug or any transport failure.
    s_sensor.resetTransport();
    s_sensor.writeReg(0xFF, 0x00);
    s_sensor.writeReg(VL53L0X::SOFT_RESET_GO2_SOFT_RESET_N, 0x00);
    vTaskDelay(pdMS_TO_TICKS(2) + 1);
    s_sensor.writeReg(VL53L0X::SOFT_RESET_GO2_SOFT_RESET_N, 0x01);
    vTaskDelay(pdMS_TO_TICKS(2) + 1);
    if (s_sensor.io_error != ESP_OK) return s_sensor.io_error;
    if (s_sensor.readReg(VL53L0X::IDENTIFICATION_MODEL_ID) != 0xEE) {
        return s_sensor.io_error != ESP_OK ? s_sensor.io_error : ESP_ERR_NOT_FOUND;
    }
    bool ok = s_sensor.init();
    if (s_sensor.io_error != ESP_OK) return s_sensor.io_error;
    if (!ok) return ESP_ERR_TIMEOUT; // Model checked above; calibration timed out.
    s_initialized = true;
    return ESP_OK;
}

const char *error_text(esp_err_t err)
{
    if (err == ESP_ERR_INVALID_STATE) return "camera or distance sensor busy";
    if (err == ESP_ERR_TIMEOUT) return "VL53L0X timed out";
    if (err == ESP_ERR_NOT_FOUND) return "VL53L0X model ID not found at 0x29";
    if (err == ESP_ERR_INVALID_RESPONSE) return "VL53L0X returned an invalid range";
    if (err == ESP_ERR_NO_MEM) return "distance sensor allocation failed";
    return "VL53L0X I2C error; check power, SDA and SCL";
}

void console_read(void *)
{
    uint16_t mm = 0;
    esp_err_t err = distance_sensor_read(&mm);
    if (err == ESP_OK) {
        printf("@distance {\"ok\":true,\"distance_mm\":%u}\n", (unsigned)mm);
    } else {
        printf("@distance {\"ok\":false,\"distance_mm\":null,\"error\":\"%s\"}\n", error_text(err));
    }
    fflush(stdout);
    s_console_busy.store(false);
    vTaskDeleteWithCaps(nullptr);
}
} // namespace

esp_err_t distance_sensor_read(uint16_t *distance_mm)
{
    if (!distance_mm) return ESP_ERR_INVALID_ARG;
    *distance_mm = 0;
    i2c_bus_handle_t bus = nullptr;
    esp_err_t err = grove_i2c_acquire(&bus, CAMERA_WAIT_MS);
    if (err != ESP_OK) return err;

    // All driver state and device creation are protected by the shared lock.
    if (!s_device) {
        s_device = i2c_bus_device_create(bus, ADDRESS, BUS_HZ);
        if (!s_device) err = ESP_ERR_NO_MEM;
        else {
            s_sensor.setDevice(s_device);
            s_sensor.setTimeout(POLL_TIMEOUT_MS);
        }
    }
    if (err == ESP_OK && !s_initialized) err = initialize();
    uint16_t mm = 0;
    if (err == ESP_OK) {
        s_sensor.resetTransport();
        mm = s_sensor.readRangeSingleMillimeters();
        if (s_sensor.io_error != ESP_OK) err = s_sensor.io_error;
        else if (s_sensor.timeoutOccurred()) err = ESP_ERR_TIMEOUT;
        // Raw hardware status 11 means range complete, not ST's PAL status 0.
        else if (s_sensor.range_status != 11 || !mm || mm >= 8190) err = ESP_ERR_INVALID_RESPONSE;
    }
    if (err == ESP_OK) *distance_mm = mm;
    else s_initialized = false;
    grove_i2c_release();
    return err;
}

bool distance_sensor_console_command(const char *line)
{
    if (strcmp(line, "distance_read")) return false;
    if (s_console_busy.exchange(true)) {
        printf("@distance {\"ok\":false,\"distance_mm\":null,\"error\":\"distance read busy\"}\n");
    } else if (xTaskCreateWithCaps(console_read, "distance_read", 4096, nullptr, 4, nullptr,
                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        s_console_busy.store(false);
        printf("@distance {\"ok\":false,\"distance_mm\":null,\"error\":\"could not start distance read\"}\n");
    }
    return true;
}
