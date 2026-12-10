# SPDX-License-Identifier: Apache-2.0
"""The "Hey Muse" wake word: its wiring, feature settings and model file."""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]


def read(name):
    return (ROOT / name).read_text()


class WakeWordTest(unittest.TestCase):
    def test_idle_audio_hook(self):
        voice = read("components/muse/muse_voice.c")
        self.assertIn("__attribute__((weak)) void muse_voice_idle_audio(const int16_t *pcm, size_t frames)",
                      voice)
        capture = voice[voice.index("static void idle_capture(void)"):]
        capture = capture[:capture.index("\n}\n")]
        # Only settled idle audio reaches the listener, just before the pre-roll keeps it.
        self.assertLess(capture.index("s_settle--"), capture.index("muse_voice_idle_audio(s_chunk"))
        self.assertLess(capture.index("muse_voice_idle_audio(s_chunk"), capture.index("pre_put();"))
        self.assertIn('extern "C" void muse_voice_idle_audio(const int16_t *pcm, size_t frames)',
                      read("main/wake_word.cc"))

    def test_build_wiring_is_gated(self):
        cmake = read("main/CMakeLists.txt")
        block = cmake[cmake.index("if(CONFIG_HOMEHUB_BOX3_WAKE_WORD)"):]
        self.assertIn('list(APPEND GADGET_SRCS "wake_word.cc")', block.split("endif()")[0])
        self.assertIn('target_add_binary_data(${COMPONENT_LIB} "wake_word_model.tflite" BINARY)', cmake)
        app = read("main/app.c")
        start = app.index("wake_word_start();")
        self.assertIn("#if CONFIG_HOMEHUB_BOX3_WAKE_WORD", app[app.rfind("#if ", 0, start):start])
        kconfig = read("main/Kconfig.projbuild")
        self.assertRegex(kconfig, r"config HOMEHUB_BOX3_WAKE_WORD\n\s+bool .*\n\s+depends on "
                                  r"MUSE_BOARD_ESPRESSIF_BOX_3 && MUSE_REALTIME_VOICE && SPIRAM")
        self.assertRegex(kconfig, r"config HOMEHUB_BOX3_WAKE_WORD_CUTOFF[\s\S]*?default 250")
        components = read("main/idf_component.yml")
        for dependency in ["espressif/esp-tflite-micro", "espressif/esp-nn",
                           "esphome/esp-micro-speech-features"]:
            self.assertIn(dependency + ":", components)
        profile = read("devices/sdkconfig.muse-espressif-box-3-wakeword")
        self.assertIn("CONFIG_HOMEHUB_BOX3_WAKE_WORD=y", profile.splitlines())

    def test_features_match_microwakeword_training(self):
        # Must match the frontend microWakeWord trains with (ESPHome's micro_wake_word).
        source = read("main/wake_word.cc")
        for setting in ["config.window.size_ms = 30;", "FEATURES = 40;", "STEP_MS = 10;",
                        "lower_band_limit = 125.0;", "upper_band_limit = 7500.0;",
                        "smoothing_bits = 10;", "even_smoothing = 0.025;", "odd_smoothing = 0.06;",
                        "min_signal_remaining = 0.05;", "strength = 0.95;", "offset = 80.0;",
                        "gain_bits = 21;", "scale_shift = 6;", "* 256 + 333) / 666 - 128"]:
            self.assertIn(setting, source)
        # Setup allocations go to PSRAM; the voice session needs the internal RAM.
        self.assertIn("heap_caps_malloc_extmem_enable(0);", source)
        self.assertIn("xStreamBufferSpacesAvailable(s_audio) >= bytes", source)

    def test_model_is_a_small_tflite_flatbuffer(self):
        model = (ROOT / "main/wake_word_model.tflite").read_bytes()
        self.assertEqual(model[4:8], b"TFL3")
        self.assertLess(len(model), 128 * 1024)
        arena = int(re.search(r"TENSOR_ARENA = (\d+) \* 1024", read("main/wake_word.cc")).group(1))
        self.assertGreaterEqual(arena * 1024, 26 * 1024)   # the Hey Muse model uses 25,580 bytes


if __name__ == "__main__":
    unittest.main()
