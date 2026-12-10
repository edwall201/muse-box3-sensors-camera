# SPDX-License-Identifier: Apache-2.0
"""Exercise the real Grove driver with a fragmented I2C slave and faults."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
JSON = Path(os.environ.get("CJSON_SOURCE_DIR", ROOT / "managed_components/espressif__cjson/cJSON"))

FAKES = r'''#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
typedef int esp_err_t;
typedef int i2c_port_t;
typedef void *i2c_bus_handle_t;
typedef void *i2c_bus_device_handle_t;
typedef struct {
    int mode, sda_io_num, scl_io_num;
    bool sda_pullup_en, scl_pullup_en;
    struct { uint32_t clk_speed; } master;
} i2c_config_t;
#define I2C_MODE_MASTER 1
#define I2C_NUM_SW_0 3
#define NULL_I2C_MEM_ADDR 255
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_INVALID_RESPONSE 0x108
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_NOT_ALLOWED 0x10C
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_ARG 0x102
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define pdPASS 1
#define pdMS_TO_TICKS(ms) (ms)
/* Arguments sit in an unevaluated sizeof, so log-only values still count as used. */
int fake_log(const char *, ...);
#define ESP_LOGI(tag, ...) ((void)(tag), (void)sizeof(fake_log(__VA_ARGS__)))
#define ESP_LOGW(tag, ...) ((void)(tag), (void)sizeof(fake_log(__VA_ARGS__)))
void vTaskDelay(unsigned);
void vTaskDeleteWithCaps(void *);
int xTaskCreateWithCaps(void (*)(void *), const char *, unsigned, void *, int, void *, unsigned);
int64_t esp_timer_get_time(void);
const char *esp_err_to_name(int);
void *heap_caps_malloc(size_t, unsigned);
i2c_bus_handle_t i2c_bus_create(i2c_port_t, const i2c_config_t *);
i2c_bus_device_handle_t i2c_bus_device_create(i2c_bus_handle_t, unsigned, unsigned);
int i2c_bus_write_bytes(i2c_bus_device_handle_t, uint8_t, size_t, const uint8_t *);
int i2c_bus_read_bytes(i2c_bus_device_handle_t, uint8_t, size_t, uint8_t *);
int mbedtls_base64_decode(unsigned char *, size_t, size_t *, const unsigned char *, size_t);
int mbedtls_base64_encode(unsigned char *, size_t, size_t *, const unsigned char *, size_t);
'''


class GroveCameraTest(unittest.TestCase):
    def test_capture_transport_faults_and_recovery(self):
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory)
            (out / "fakes.h").write_text(FAKES)
            for name in ["esp_err.h", "esp_heap_caps.h", "esp_log.h", "esp_timer.h", "i2c_bus.h",
                         "freertos/FreeRTOS.h", "freertos/task.h", "freertos/idf_additions.h",
                         "mbedtls/base64.h"]:
                p = out / name
                p.parent.mkdir(exist_ok=True)
                p.write_text('#include "fakes.h"\n')
            binary = out / "grove"
            command = [*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall",
                       "-Wextra", "-Werror", "-fsanitize=address,undefined",
                       "-I", str(out), "-I", str(ROOT / "main"), "-I", str(JSON),
                       "-I", str(ROOT / "components/camera"),
                       str(ROOT / "tests/grove_camera_harness.c"),
                       str(ROOT / "components/camera/sscma_proto.c"), str(JSON / "cJSON.c"),
                       "-lm", "-o", str(binary)]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS Grove", result.stdout)

    def test_camera_command_is_advertised_and_dispatched(self):
        for name, needle in [("main/noise_control.cpp", 'add_command(commands, "camera.capture"'),
                             ("main/app.c", 'strcmp(command, "camera.capture")'),
                             ("main/noise_control.cpp", 'add_command(commands, "camera.detect"'),
                             ("main/app.c", 'strcmp(command, "camera.detect")'),
                             ("main/app.c", 'static void grove_detect_task(')]:
            text = (ROOT / name).read_text()
            pos = text.index(needle)
            condition = text[text.rfind("#if ", 0, pos):pos].splitlines()[0]
            self.assertIn("CONFIG_HOMEHUB_BOX3_GROVE_CAMERA", condition)
        text = (ROOT / "main/app.c").read_text()
        self.assertIn("#define camera_capture_base64 grove_camera_capture", text)
        self.assertIn('xTaskCreateWithCaps(watcher_camera_capture_task, "camera_capture"', text)
        self.assertIn('xTaskCreateWithCaps(grove_detect_task, "camera_detect"', text)
        self.assertIn('cJSON *payload = grove_camera_detect(&error);', text)


if __name__ == "__main__":
    unittest.main()
