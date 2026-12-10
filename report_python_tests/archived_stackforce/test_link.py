from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
FAKES = r'''
#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
typedef int esp_err_t;
#define ESP_OK 0
#define WIFI_STA 1
#define WIFI_OFF 0
#define WIFI_SECOND_CHAN_NONE 0
#define ESP_MAC_WIFI_STA 0
struct HWCDC {
    void setTxTimeoutMs(unsigned) {}
    int availableForWrite() { return 1024; }
    size_t write(const uint8_t *, size_t n) { return n; }
};
struct WiFiClass {
    bool mode(int);
    void persistent(bool) {}
    void disconnect(bool, bool) {}
    void setSleep(bool) {}
};
extern WiFiClass WiFi;
struct ESPClass { void restart(); };
extern ESPClass ESP;
struct Preferences {
    bool begin(const char *, bool) { return true; }
    size_t getString(const char *name, char *out, size_t size) {
        if (!strcmp(name, "key") && size >= 33) {
            strcpy(out, "00112233445566778899aabbccddeeff"); return 32;
        }
        return 0;
    }
    uint8_t getUChar(const char *, uint8_t fallback) { return fallback; }
    size_t putUChar(const char *, uint8_t) { return 1; }
    size_t putString(const char *, const char *s) { return strlen(s); }
};
int64_t esp_timer_get_time();
esp_err_t esp_read_mac(uint8_t *, int);
esp_err_t esp_wifi_set_channel(uint8_t, int);
esp_err_t esp_now_deinit();
'''


class LinkStartupTest(unittest.TestCase):
    def test_manual_hardware_and_opt_in_radio(self):
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            (folder / "radio_test_fakes.h").write_text(FAKES)
            for header in ["Arduino.h", "WiFi.h", "Preferences.h", "esp_timer.h", "esp_wifi.h",
                           "esp_mac.h", "esp_now.h", "esp_err.h", "HWCDC.h"]:
                (folder / header).write_text('#include "radio_test_fakes.h"\n')
            (folder / "stackforce_device.h").write_text(
                '#define STACKFORCE_CALIBRATION_VERIFIED 0\n#define STACKFORCE_WHEEL_RADIUS_MM 35.0f\n'
                '#define STACKFORCE_FORWARD_SIGN 1\n#define STACKFORCE_YAW_SIGN 1\n'
                '#define STACKFORCE_BOX3_MAC "7c:2c:67:9a:55:a8"\n')
            flags = ["-Wall", "-Wextra", "-Werror", "-g", "-fsanitize=address,undefined",
                     "-I", str(folder), "-I", str(ROOT / "stackforce/arduino"),
                     "-I", str(ROOT / "stackforce/receiver"), "-I", str(ROOT / "overlay/esp32/main")]
            objects = []
            for source in ["stackforce/arduino/stackforce_control.c", "overlay/esp32/main/robot_protocol.c"]:
                target = folder / (Path(source).stem + ".o")
                self.run_command([*shlex.split(os.environ.get("CC", "cc")), "-std=c11", *flags,
                                  "-c", str(ROOT / source), "-o", str(target)])
                objects.append(str(target))
            for bench in [0, 1]:
                with self.subTest(bench=bench):
                    binary = folder / ("link" + str(bench))
                    self.run_command([*shlex.split(os.environ.get("CXX", "c++")), "-std=c++17", *flags,
                                      "-DSTACKFORCE_BENCH_ONLY=" + str(bench),
                                      str(ROOT / "stackforce/arduino/stackforce_link.cpp"),
                                      str(ROOT / "stackforce/tests/link_harness.cpp"), *objects,
                                      "-o", str(binary)])
                    self.run_command([str(binary)])

    def run_command(self, args):
        result = subprocess.run(args, capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
