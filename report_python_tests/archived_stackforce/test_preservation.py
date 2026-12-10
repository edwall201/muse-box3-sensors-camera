"""Check preservation of vendor algorithms and rejection of control changes."""
import importlib.util
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("preservation", ROOT / "scripts/stackforce_preservation.py")
preservation = importlib.util.module_from_spec(spec)
spec.loader.exec_module(preservation)


class PreservationTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        vendor = ROOT / "stackforce/vendor/calibration/bipedal/src/main.cpp"
        generated = ROOT / ".stackforce/robot/src/main.cpp"
        if not vendor.is_file() or not generated.is_file():
            raise unittest.SkipTest("Prepare the downloaded StackForce source first")
        cls.original, cls.integrated = vendor.read_text(), generated.read_text()

    def test_vendor_control_algorithms_preserved(self):
        report = preservation.verify_control_preservation(self.original, self.integrated)
        self.assertEqual(len(report["vendor_control_functions"]), 7)

    def test_rejects_pid_and_motor_mixer_changes(self):
        for old, new in [("PID_VEL.I = 0.00153", "PID_VEL.I = 0.003"),
                         ("targetVoltage + controlTarget.differVel", "targetVoltage - controlTarget.differVel"),
                         ("90+LFSERVO_OFFSET+servoLeftFront", "90-LFSERVO_OFFSET+servoLeftFront")]:
            with self.subTest(change=old):
                self.assertIn(old, self.integrated)
                with self.assertRaisesRegex(ValueError, "Unexpected change"):
                    preservation.verify_control_preservation(self.original, self.integrated.replace(old, new))


if __name__ == "__main__":
    unittest.main()
