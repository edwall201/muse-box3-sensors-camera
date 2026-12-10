# SPDX-License-Identifier: Apache-2.0
"""Run the real VL53L0X initialization/ranging code against a register fake."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

FAKES = r'''#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
typedef int esp_err_t;
typedef void *i2c_bus_handle_t;
typedef void *i2c_bus_device_handle_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_INVALID_RESPONSE 0x108
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define pdPASS 1
#define pdMS_TO_TICKS(ms) (ms)
#define NULL_I2C_MEM_ADDR 255
void vTaskDelay(unsigned);
void vTaskDeleteWithCaps(void *);
int xTaskCreateWithCaps(void (*)(void *), const char *, unsigned, void *, int, void *, unsigned);
int64_t esp_timer_get_time(void);
i2c_bus_device_handle_t i2c_bus_device_create(i2c_bus_handle_t, unsigned, unsigned);
int i2c_bus_write_bytes(i2c_bus_device_handle_t, uint8_t, size_t, const uint8_t *);
int i2c_bus_read_bytes(i2c_bus_device_handle_t, uint8_t, size_t, uint8_t *);
'''


class DistanceSensorTest(unittest.TestCase):
    def test_single_shot_and_faults(self):
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory)
            (out / "fakes.h").write_text(FAKES)
            for name in ["esp_err.h", "esp_timer.h", "esp_heap_caps.h", "i2c_bus.h",
                         "freertos/FreeRTOS.h", "freertos/task.h", "freertos/idf_additions.h"]:
                path = out / name
                path.parent.mkdir(exist_ok=True)
                path.write_text('#include "fakes.h"\n')
            binary = out / "distance"
            command = [*shlex.split(os.environ.get("CXX", "c++")), "-std=c++17", "-Wall",
                       "-Wextra", "-Werror", "-fsanitize=address,undefined", "-g",
                       "-I", str(out), "-I", str(ROOT / "main"),
                       str(ROOT / "tests/distance_sensor_harness.cpp"),
                       str(ROOT / "main/vl53l0x/VL53L0X.cpp"), "-o", str(binary)]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=20)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('"ok":true,"distance_mm":1000', result.stdout)
            self.assertIn("PASS distance", result.stdout)

    def test_sdk_integration(self):
        cmake = (ROOT / "main/CMakeLists.txt").read_text()
        self.assertIn('"distance_sensor.cpp" "vl53l0x/VL53L0X.cpp"', cmake)
        console = (ROOT / "main/sdk_token_console.c").read_text()
        self.assertIn('#include "distance_sensor.h"', console)
        self.assertIn("distance_sensor_console_command(line)", console)


if __name__ == "__main__":
    unittest.main()
