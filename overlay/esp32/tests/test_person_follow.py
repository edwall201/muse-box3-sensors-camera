"""Run the actual following policy and task against deterministic sensors/motors."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
JSON = Path(os.environ.get('CJSON_SOURCE_DIR', ROOT.parents[1] / '.sdk/esp32/managed_components/espressif__cjson/cJSON'))
FAKES = r'''
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_FAIL -1
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define pdPASS 1
#define pdMS_TO_TICKS(ms) (ms)
int64_t esp_timer_get_time(void);
void vTaskDelay(unsigned);
void vTaskDeleteWithCaps(void *);
int xTaskCreateWithCaps(void (*)(void *), const char *, unsigned, void *, unsigned, void *, unsigned);
bool config_get_str(const char *, char *, size_t);
bool config_set_str(const char *, const char *);
'''


class PersonFollowTest(unittest.TestCase):
    def test_policy_and_worker(self):
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            (folder / 'fakes.h').write_text(FAKES)
            for name in ['config_store.h', 'esp_err.h', 'esp_timer.h', 'esp_heap_caps.h', 'freertos/FreeRTOS.h',
                         'freertos/task.h', 'freertos/idf_additions.h']:
                path = folder / name
                path.parent.mkdir(exist_ok=True)
                path.write_text('#include "fakes.h"\n')
            binary = folder / 'follow'
            cmd = [*shlex.split(os.environ.get('CC', 'cc')), '-std=c11', '-Wall', '-Wextra', '-Werror',
                   '-fsanitize=address,undefined', '-g', '-I', str(folder), '-I', str(ROOT / 'main'),
                   '-I', str(JSON), str(ROOT / 'tests/person_follow_harness.c'), str(JSON / 'cJSON.c'),
                   '-lm', '-o', str(binary)]
            for command in [cmd, [str(binary)]]:
                result = subprocess.run(command, capture_output=True, text=True, timeout=30)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_integration(self):
        sdk = ROOT.parents[1] / '.sdk/esp32/main'
        self.assertIn('"person_follow.c"', (sdk / 'CMakeLists.txt').read_text())
        console = (sdk / 'sdk_token_console.c').read_text()
        self.assertLess(console.index('person_follow_console_command(line)'), console.index('l298n_motor_console_command(line)'))
        self.assertIn('depends on HOMEHUB_BOX3_GROVE_CAMERA && HOMEHUB_BOX3_L298N_CHANNEL_B',
                      (sdk / 'Kconfig.projbuild').read_text())
