# SPDX-License-Identifier: Apache-2.0
"""External light: GPIO set-up, light.set/light.read, the console and active-low relays."""
from pathlib import Path
import os
import shlex
import shutil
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
#define ESP_OK 0
#define ESP_FAIL -1
typedef struct {
    uint64_t pin_bit_mask;
    int mode, pull_up_en, pull_down_en, intr_type;
} gpio_config_t;
#define GPIO_MODE_OUTPUT 2
#define GPIO_PULLUP_DISABLE 0
#define GPIO_PULLDOWN_DISABLE 0
#define GPIO_INTR_DISABLE 0
#define CONFIG_HOMEHUB_BOX3_LIGHT 1
#define CONFIG_HOMEHUB_BOX3_LIGHT_GPIO 38
int fake_log(const char *, ...);
#define ESP_LOGI(tag, ...) ((void)(tag), (void)sizeof(fake_log(__VA_ARGS__)))
#define ESP_LOGW(tag, ...) ((void)(tag), (void)sizeof(fake_log(__VA_ARGS__)))
int gpio_set_level(int pin, uint32_t level);
int gpio_config(const gpio_config_t *cfg);
'''


class LightTest(unittest.TestCase):
    def build_and_run(self, active_low):
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory)
            fakes = FAKES + ("#define CONFIG_HOMEHUB_BOX3_LIGHT_ACTIVE_LOW 1\n" if active_low else "")
            (out / "fakes.h").write_text(fakes)
            for name in ["driver/gpio.h", "esp_log.h", "sdkconfig.h"]:
                p = out / name
                p.parent.mkdir(exist_ok=True)
                p.write_text('#include "fakes.h"\n')
            # Compiled from a copy, so its quoted includes find the fakes first.
            for name in ["light.c", "light.h"]:
                shutil.copy(ROOT / "main" / name, out / name)
            binary = out / "light"
            command = [*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall",
                       "-Wextra", "-Werror", "-fsanitize=address,undefined",
                       "-I", str(out), "-I", str(JSON), str(ROOT / "tests/light_harness.c"),
                       str(JSON / "cJSON.c"), "-lm", "-o", str(binary)]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            return result.stdout

    def test_active_high(self):
        stdout = self.build_and_run(active_low=False)
        self.assertIn('@light {"ok":true,"on":true,"gpio":38}', stdout)
        self.assertIn('@light {"ok":true,"on":false,"gpio":38}', stdout)

    def test_active_low(self):
        self.build_and_run(active_low=True)

    def test_wiring_under_the_option(self):
        main = ROOT / "main"
        kconfig = (main / "Kconfig.projbuild").read_text()
        for option in ["config HOMEHUB_BOX3_LIGHT\n", "config HOMEHUB_BOX3_LIGHT_GPIO\n",
                       "config HOMEHUB_BOX3_LIGHT_ACTIVE_LOW\n"]:
            self.assertIn(option, kconfig)
        self.assertIn('list(APPEND GADGET_SRCS "light.c")', (main / "CMakeLists.txt").read_text())
        app = (main / "app.c").read_text()
        for needle in ["light_init();", '"light.set"', "light_set_command(params)",
                       '"light.read"', "light_read_command()"]:
            self.assertIn(needle, app)
        registration = (main / "noise_control.cpp").read_text()
        self.assertIn('add_command(commands, "light.set"', registration)
        self.assertIn('add_command(commands, "light.read"', registration)
        console = (main / "sdk_token_console.c").read_text()
        at = console.index("light_console_command(line)")
        self.assertIn("#if CONFIG_HOMEHUB_BOX3_LIGHT", console[:at][-120:])
        profile = ROOT / "devices/sdkconfig.muse-espressif-box-3-light"
        self.assertIn("CONFIG_HOMEHUB_BOX3_LIGHT=y", profile.read_text())


if __name__ == "__main__":
    unittest.main()
