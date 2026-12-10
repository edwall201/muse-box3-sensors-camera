# SPDX-License-Identifier: Apache-2.0
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
JSON = Path(os.environ.get("CJSON_SOURCE_DIR", ROOT / "managed_components/espressif__cjson/cJSON"))

class DhtSensorTest(unittest.TestCase):
    def test_sensor_readings_and_disconnected_sensor(self):
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory)
            source = (ROOT / "main/dht_sensor.c").read_text()
            start = source.index("// ---- Cached readings")
            end = source.index("// ---- Background driver")
            (out / "dht_cached.inc").write_text(source[start:end])
            cc = shlex.split(os.environ.get("CC", "cc"))
            command = [*cc, "-std=c11", "-Wall", "-Wextra", "-Werror",
                       "-DCJSON_NESTING_LIMIT=16", "-I", str(JSON), "-I", str(out),
                       str(ROOT / "tests/link_dht_sensor_harness.c"), str(JSON / "cJSON.c"),
                       "-lm", "-o", str(out / "dht")]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(out / "dht")], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_feature_registration_and_dispatch(self):
        noise = (ROOT / "main/noise_control.cpp").read_text()
        block = noise.split("#if CONFIG_HOMEHUB_DHT_SENSOR", 1)[1].split("#endif", 1)[0]
        self.assertIn('add_command(commands, "sensors.read"', block)
        app = (ROOT / "main/app.c").read_text().split("static cJSON *on_ws_command(", 1)[1]
        block = app.split("#if CONFIG_HOMEHUB_DHT_SENSOR", 1)[1].split("#endif", 1)[0]
        self.assertIn('strcmp(command, "sensors.read")', block)
        self.assertIn("return dht_sensor_command();", block)

if __name__ == "__main__":
    unittest.main()
