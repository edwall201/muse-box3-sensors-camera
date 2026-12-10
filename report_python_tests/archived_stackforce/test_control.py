# SPDX-License-Identifier: Apache-2.0
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class StackforceControlTest(unittest.TestCase):
    def test_motion_and_control_authority(self):
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / "control"
            command = [*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall", "-Wextra",
                       "-Werror", "-fsanitize=address,undefined", "-g",
                       "-I", str(ROOT / "stackforce/arduino"), "-I", str(ROOT / "overlay/esp32/main"),
                       str(ROOT / "stackforce/tests/control_harness.c"),
                       str(ROOT / "stackforce/arduino/stackforce_control.c"),
                       str(ROOT / "overlay/esp32/main/robot_protocol.c"), "-lm", "-o", str(binary)]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=20)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("PASS StackForce integration", result.stdout)


if __name__ == "__main__":
    unittest.main()
