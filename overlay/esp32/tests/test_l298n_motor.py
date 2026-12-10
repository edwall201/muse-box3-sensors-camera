"""Exercise the real L298N module with deterministic GPIO and task fakes."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
FAKES = r'''
#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef int esp_err_t;
typedef void *TaskHandle_t;
typedef int ledc_channel_t;
typedef struct { int speed_mode, duty_resolution, timer_num, freq_hz, clk_cfg; } ledc_timer_config_t;
typedef struct { int gpio_num, speed_mode, channel, intr_type, timer_sel; unsigned duty, hpoint; } ledc_channel_config_t;
#define LEDC_LOW_SPEED_MODE 0
#define LEDC_CHANNEL_6 6
#define LEDC_CHANNEL_7 7
#define LEDC_TIMER_2 2
#define LEDC_TIMER_10_BIT 10
#define LEDC_AUTO_CLK 0
#define LEDC_INTR_DISABLE 0
typedef struct { uint64_t pin_bit_mask; int mode, pull_up_en, pull_down_en, intr_type; } gpio_config_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define GPIO_MODE_OUTPUT 1
#define GPIO_PULLUP_DISABLE 0
#define GPIO_PULLDOWN_ENABLE 1
#define GPIO_INTR_DISABLE 0
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define pdPASS 1
#define pdTRUE 1
#define pdFALSE 0
#define pdMS_TO_TICKS(ms) (ms)
#define portMAX_DELAY UINT32_MAX
#define eSetBits 1
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGE(tag, ...) ((void)(tag))
#define CONFIG_HOMEHUB_BOX3_L298N_IN1_GPIO 10
#if BAD_PINS == 1
#define CONFIG_HOMEHUB_BOX3_L298N_IN2_GPIO 10
#elif BAD_PINS == 2
#define CONFIG_HOMEHUB_BOX3_L298N_IN2_GPIO 13
#else
#define CONFIG_HOMEHUB_BOX3_L298N_IN2_GPIO 11
#endif
#define CONFIG_HOMEHUB_BOX3_L298N_ENA_GPIO 12
#define CONFIG_HOMEHUB_BOX3_L298N_CHANNEL_B WITH_B
#if BAD_PINS == 3
#define CONFIG_HOMEHUB_BOX3_L298N_IN3_GPIO 10
#else
#define CONFIG_HOMEHUB_BOX3_L298N_IN3_GPIO 9
#endif
#define CONFIG_HOMEHUB_BOX3_L298N_IN4_GPIO 14
#if BAD_PINS == 4
#define CONFIG_HOMEHUB_BOX3_L298N_ENB_GPIO 13
#else
#define CONFIG_HOMEHUB_BOX3_L298N_ENB_GPIO 42
#endif
#if INVERT_B
#define CONFIG_HOMEHUB_BOX3_L298N_INVERT_B 1
#endif
#define CONFIG_HOMEHUB_BOX3_L298N_TEST_ON_BOOT ON_BOOT
int gpio_set_level(int, uint32_t);
int gpio_config(const gpio_config_t *);
int xTaskCreateWithCaps(void (*)(void *), const char *, unsigned, void *, unsigned, TaskHandle_t *, unsigned);
int xTaskNotify(TaskHandle_t, uint32_t, int);
int xTaskNotifyWait(uint32_t, uint32_t, uint32_t *, unsigned);
int ledc_timer_config(const ledc_timer_config_t *);
int ledc_channel_config(const ledc_channel_config_t *);
int ledc_set_duty(int, int, uint32_t);
int ledc_update_duty(int, int);
int64_t esp_timer_get_time(void);
'''


class L298NMotorTest(unittest.TestCase):
    def test_sequence_stop_and_faults(self):
        self.run_harness(False)

    def test_conflicting_pins_rejected(self):
        for pins in [1, 2, 3, 4]:
            self.run_harness(pins)

    def test_single_channel_compatibility(self):
        self.run_harness(False, with_b=False)

    def test_follow_pulses_and_cancellation(self):
        for invert in [False, True]:
            self.run_harness(False, invert_b=invert, follow=True)

    def test_manual_pulses_directions_deadline_and_exclusive_ownership(self):
        for invert in [False, True]:
            self.run_harness(False, invert_b=invert, remote=True)

    def test_continuous_pwm_ramping_freshness_and_network_watchdogs(self):
        for invert in [False, True]:
            self.run_harness(False, invert_b=invert, smooth=True)

    def test_continuous_manual_pwm_speed_reversal_stop_and_timeout(self):
        for invert in [False, True]:
            self.run_harness(False, invert_b=invert, manual=True)

    def test_inverted_channel_b(self):
        self.run_harness(False, invert_b=True)

    def test_optional_one_shot_on_boot(self):
        self.run_harness(False, on_boot=True)

    def run_harness(self, bad_pins, on_boot=False, with_b=True, invert_b=False, follow=False, remote=False, smooth=False, manual=False):
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            (folder / "fakes.h").write_text(FAKES)
            for name in ["esp_err.h", "esp_log.h", "esp_heap_caps.h", "esp_timer.h", "sdkconfig.h", "driver/gpio.h", "driver/ledc.h",
                         "freertos/FreeRTOS.h", "freertos/task.h", "freertos/idf_additions.h"]:
                path = folder / name
                path.parent.mkdir(exist_ok=True)
                path.write_text('#include "fakes.h"\n')
            binary = folder / "motor"
            command = [*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra",
                       "-Werror", "-Wno-unused-function", "-fsanitize=address,undefined", "-g",
                       "-DBAD_PINS=" + str(int(bad_pins)), "-DON_BOOT=" + str(int(on_boot)),
                       "-DFOLLOW_TEST=" + str(int(follow)), "-DWITH_B=" + str(int(with_b)), "-DINVERT_B=" + str(int(invert_b)),
                       "-DREMOTE_TEST=" + str(int(remote)),
                       "-I", str(folder), "-I", str(ROOT / "main"),
                       str(ROOT / ("tests/manual_motor_harness.c" if manual else "tests/smooth_motor_harness.c" if smooth else "tests/l298n_motor_harness.c")), "-o", str(binary)]
            for args in [command, [str(binary)]]:
                result = subprocess.run(args, capture_output=True, text=True, timeout=30)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_sdk_integration(self):
        main = ROOT / "main"
        if not (main / "CMakeLists.txt").exists():
            main = ROOT.parents[1] / ".sdk/esp32/main"
        self.assertIn('"l298n_motor.c"', (main / "CMakeLists.txt").read_text())
        self.assertIn("l298n_motor_start();", (main / "app.c").read_text())
        self.assertIn("l298n_motor_console_command(line)", (main / "sdk_token_console.c").read_text())
