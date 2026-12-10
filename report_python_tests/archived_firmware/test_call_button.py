# SPDX-License-Identifier: Apache-2.0
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

class CallButtonTest(unittest.TestCase):
    def test_gpio_debounce_and_call_gestures(self):
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory)
            (out / "fakes.h").write_text('''#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
typedef int esp_err_t;
typedef void *TimerHandle_t;
typedef struct { uint64_t pin_bit_mask; int mode; int pull_up_en; } gpio_config_t;
#define GPIO_NUM_41 41
#define GPIO_NUM_0 0
#define GPIO_MODE_INPUT 1
#define GPIO_PULLUP_ENABLE 1
#define ESP_OK 0
#define pdTRUE 1
#define pdPASS 1
#define pdMS_TO_TICKS(ms) (ms)
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGE(tag, ...) ((void)(tag))
int gpio_get_level(int pin);
int gpio_config(const gpio_config_t *cfg);
int64_t esp_timer_get_time(void);
const char *esp_err_to_name(int error);
bool muse_menu_is_open(void);
void muse_input_touch_talk(bool pressed);
TimerHandle_t xTimerCreate(const char *, unsigned, int, void *, void (*)(TimerHandle_t));
int xTimerStart(TimerHandle_t, unsigned);
int xTimerDelete(TimerHandle_t, unsigned);
''')
            for name in ["driver/gpio.h", "esp_log.h", "esp_timer.h", "freertos/FreeRTOS.h",
                         "freertos/timers.h", "muse_input.h", "muse_menu.h"]:
                p = out / name
                p.parent.mkdir(exist_ok=True)
                p.write_text('#include "fakes.h"\n')
            command = [*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall",
                       "-Wextra", "-Werror", "-I", str(out), "-I", str(ROOT / "main"),
                       str(ROOT / "tests/call_button_harness.c"), "-o", str(out / "button")]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(out / "button")], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

if __name__ == "__main__":
    unittest.main()
