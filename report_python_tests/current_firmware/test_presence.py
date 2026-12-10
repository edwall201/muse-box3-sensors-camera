# SPDX-License-Identifier: Apache-2.0
"""Presence watch: arrivals, leaving, screen wake, greeting calls and backoff."""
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
typedef int portMUX_TYPE;
typedef enum { MUSE_MODE_BOOT, MUSE_MODE_IDLE, MUSE_MODE_LISTENING } muse_mode_t;
#define portMUX_INITIALIZER_UNLOCKED 0
#define taskENTER_CRITICAL(lock) ((void)(lock))
#define taskEXIT_CRITICAL(lock) ((void)(lock))
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_STATE 0x103
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define pdPASS 1
#define pdMS_TO_TICKS(ms) (ms)
/* Arguments sit in an unevaluated sizeof, so log-only values still count as used. */
int fake_log(const char *, ...);
#define ESP_LOGI(tag, ...) ((void)(tag), (void)sizeof(fake_log(__VA_ARGS__)))
#define ESP_LOGW(tag, ...) ((void)(tag), (void)sizeof(fake_log(__VA_ARGS__)))
#define ESP_LOGE(tag, ...) ((void)(tag), (void)sizeof(fake_log(__VA_ARGS__)))
int64_t esp_timer_get_time(void);
void vTaskDelay(unsigned);
const char *esp_err_to_name(esp_err_t);
int xTaskCreateWithCaps(void (*)(void *), const char *, unsigned, void *, int, void *, unsigned);
bool muse_voice_in_call(void);
bool muse_menu_is_open(void);
bool muse_voice_call_ready(void);
muse_mode_t muse_state_mode(float *);
bool muse_state_asleep(void);
void muse_state_set_asleep(bool);
void muse_state_poke(void);
void muse_input_touch_talk(bool);
'''


class PresenceTest(unittest.TestCase):
    def run_harness(self, greet):
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory)
            (out / "fakes.h").write_text(FAKES)
            # The greeting build also pushes; the other has neither.
            config = (f"#define GREET {int(greet)}\n#define NOTIFY {int(greet)}\n"
                      "#define CONFIG_HOMEHUB_BOX3_PRESENCE_MIN_SCORE 60\n")
            if greet:
                config += ("#define CONFIG_HOMEHUB_BOX3_PRESENCE_GREET 1\n"
                           "#define CONFIG_HOMEHUB_BOX3_PRESENCE_GREET_COOLDOWN_S 1800\n"
                           "#define CONFIG_HOMEHUB_BOX3_PRESENCE_NOTIFY 1\n")
            (out / "sdkconfig.h").write_text(config)
            for name in ["esp_err.h", "esp_heap_caps.h", "esp_log.h", "esp_timer.h",
                         "freertos/FreeRTOS.h", "freertos/idf_additions.h", "freertos/task.h",
                         "muse_input.h", "muse_menu.h", "muse_state.h", "muse_voice.h",
                         "muse_voice_call.h"]:
                p = out / name
                p.parent.mkdir(exist_ok=True)
                p.write_text('#include "fakes.h"\n')
            binary = out / "presence"
            command = [*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall",
                       "-Wextra", "-Werror", "-fsanitize=address,undefined",
                       "-I", str(out), "-I", str(ROOT / "main"), "-I", str(JSON),
                       str(ROOT / "tests/presence_harness.c"), str(JSON / "cJSON.c"),
                       "-lm", "-o", str(binary)]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('@presence {"camera":"ok","present":false', result.stdout)

    def test_presence_with_greeting(self):
        self.run_harness(greet=True)

    def test_presence_without_greeting(self):
        self.run_harness(greet=False)

    def test_wiring_under_the_option(self):
        main = ROOT / "main"
        kconfig = (main / "Kconfig.projbuild").read_text()
        self.assertIn("config HOMEHUB_BOX3_PRESENCE\n", kconfig)
        self.assertIn("config HOMEHUB_BOX3_PRESENCE_GREET\n", kconfig)
        self.assertIn('list(APPEND GADGET_SRCS "presence.c")', (main / "CMakeLists.txt").read_text())
        app = (main / "app.c").read_text()
        self.assertIn('strcmp(command, "presence.read")', app)
        self.assertIn("presence_start();", app)
        self.assertIn('add_command(commands, "presence.read"', (main / "noise_control.cpp").read_text())
        self.assertIn("presence_console_command(line)", (main / "sdk_token_console.c").read_text())
        for text, name in [(app, "app.c"), ((main / "noise_control.cpp").read_text(), "noise_control.cpp")]:
            at = text.index("presence.read")
            self.assertIn("#if CONFIG_HOMEHUB_BOX3_PRESENCE", text[:at][-400:], name)


if __name__ == "__main__":
    unittest.main()
