# SPDX-License-Identifier: Apache-2.0
"""Host tests for ESP-NOW packets, tracking and receiver motion policy."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
JSON = Path(os.environ.get("CJSON_SOURCE_DIR", ROOT / "managed_components/espressif__cjson/cJSON"))


class RobotLinkTest(unittest.TestCase):
    def test_receiver_radio_and_watchdog(self):
        self.run_receiver(6)

    def test_receiver_legacy_callback(self):
        self.run_receiver(4)

    def run_receiver(self, idf_major):
        receiver = Path(os.environ.get("ROBOT_RECEIVER_SOURCE_DIR", ROOT.parents[1] / "stackforce/receiver"))
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory)
            (out / "robot_radio_fakes.h").write_text((ROOT / "tests/robot_radio_fakes.h").read_text())
            for name in ["esp_err.h", "esp_now.h", "esp_timer.h", "esp_wifi.h", "esp_idf_version.h",
                         "freertos/FreeRTOS.h", "freertos/queue.h"]:
                path = out / name
                path.parent.mkdir(exist_ok=True)
                path.write_text('#include "robot_radio_fakes.h"\n')
            for name in ["stackforce_receiver.c", "stackforce_receiver.h"]:
                (out / name).write_text((receiver / name).read_text())
            binary = out / "receiver"
            command = [*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra",
                       "-Werror", "-fsanitize=address,undefined", "-g", f"-DESP_IDF_VERSION_MAJOR={idf_major}", "-I", str(out),
                       "-I", str(ROOT / "main"), str(ROOT / "tests/robot_receiver_harness.c"),
                       str(ROOT / "main/robot_protocol.c"), "-o", str(binary)]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=20)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS robot receiver", result.stdout)

    def test_sender_radio_and_console(self):
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory)
            (out / "robot_radio_fakes.h").write_text((ROOT / "tests/robot_radio_fakes.h").read_text())
            for name in ["esp_err.h", "esp_heap_caps.h", "esp_log.h", "esp_now.h", "esp_random.h",
                         "esp_timer.h", "esp_wifi.h", "freertos/FreeRTOS.h", "freertos/task.h",
                         "freertos/idf_additions.h", "config_store.h", "muse_voice.h"]:
                path = out / name
                path.parent.mkdir(exist_ok=True)
                path.write_text('#include "robot_radio_fakes.h"\n')
            # Quoted config_store.h must resolve to the fake before SDK headers.
            (out / "robot_sender.c").write_text((ROOT / "main/robot_sender.c").read_text())
            binary = out / "sender"
            command = [*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra",
                       "-Werror", "-fsanitize=address,undefined", "-g", "-I", str(out),
                       "-I", str(ROOT / "main"), "-I", str(JSON),
                       str(ROOT / "tests/robot_sender_harness.c"), str(ROOT / "main/robot_protocol.c"),
                       str(ROOT / "main/robot_tracking.c"), str(JSON / "cJSON.c"), "-lm", "-o", str(binary)]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=20)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS robot sender", result.stdout)
            self.assertNotIn("00112233445566778899aabbccddeeff", result.stdout)

    def test_protocol_tracking_and_watchdog(self):
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / "robot"
            command = [*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall",
                       "-Wextra", "-Werror", "-fsanitize=address,undefined", "-g",
                       "-I", str(ROOT / "main"), "-I", str(JSON),
                       str(ROOT / "tests/robot_protocol_harness.c"), str(JSON / "cJSON.c"),
                       "-lm", "-o", str(binary)]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=20)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS robot protocol", result.stdout)

    def test_feature_integration(self):
        main = ROOT / "main"
        if not (main / "CMakeLists.txt").is_file():
            main = ROOT.parents[1] / ".sdk/esp32/main"
        self.assertIn('"robot_sender.c" "robot_protocol.c" "robot_tracking.c"', (main / "CMakeLists.txt").read_text())
        self.assertIn("robot_sender_start();", (main / "app.c").read_text())
        self.assertIn("robot_sender_console_command(line)", (main / "sdk_token_console.c").read_text())
        self.assertIn("config HOMEHUB_BOX3_ROBOT_LINK", (main / "Kconfig.projbuild").read_text())


if __name__ == "__main__":
    unittest.main()
