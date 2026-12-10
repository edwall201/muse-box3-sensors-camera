# SPDX-License-Identifier: Apache-2.0
"""Execute the real BOX-3 registration and guide for both feature profiles."""
from pathlib import Path
import json
import os
import shlex
import subprocess
import tempfile
import unittest

from test_link_ota import function_source

ROOT = Path(__file__).resolve().parents[1]
JSON = ROOT / "managed_components/espressif__cjson/cJSON"


class Box3DeviceTest(unittest.TestCase):
    def build_run(self, source, enabled, extra=()):
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory)
            (out / "sdkconfig.h").write_text(
                '#define CONFIG_MUSE_BOARD_ESPRESSIF_BOX_3 1\n' +
                ''.join(f'#define {name} {int(enabled)}\n' for name in [
                    'CONFIG_HOMEHUB_BOX3_GROVE_CAMERA', 'CONFIG_HOMEHUB_DHT_SENSOR',
                    'CONFIG_HOMEHUB_BOX3_CALL_BUTTON', 'CONFIG_MUSE_REALTIME_VOICE',
                    'CONFIG_HOMEHUB_BOX3_PRESENCE']))
            (out / "test.c").write_text(source)
            binary = out / "test"
            command = [*shlex.split(os.environ.get('CC', 'cc')), '-std=c11', '-Wall', '-Wextra',
                       '-Werror', '-fsanitize=address,undefined', '-I', str(out), '-I', str(JSON),
                       '-I', str(ROOT / 'main'), str(out / 'test.c'), *map(str, extra),
                       str(JSON / 'cJSON.c'), '-lm', '-o', str(binary)]
            compiled = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(compiled.returncode, 0, compiled.stdout + compiled.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            return result.stdout

    def test_guide_and_cached_sensor_diagnostic(self):
        source = r'''
#include "sdkconfig.h"
#include "box3_device.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int reads;
cJSON *dht_sensor_command(void) {
    reads++;
    return cJSON_Parse("{\"ok\":false,\"error\":{\"code\":\"no_readings\"}}");
}
int main(void) {
    cJSON *guide = box3_device_guide_command();
    assert(guide && cJSON_IsTrue(cJSON_GetObjectItem(guide, "ok")));
    char *text = cJSON_PrintUnformatted(guide); assert(text); puts(text);
    assert(reads == 0); /* Discovery must not read or operate hardware. */
    free(text); cJSON_Delete(guide);
    assert(!box3_device_console_command("other"));
    assert(box3_device_console_command("device_test"));
    assert(reads == CONFIG_HOMEHUB_DHT_SENSOR);
    return 0;
}
'''
        for enabled in [False, True]:
            with self.subTest(features=enabled):
                output = self.build_run(source, enabled, [ROOT / 'main/box3_device.c']).splitlines()
                guide = json.loads(output[0])['payload']
                self.assertEqual(guide['format'], 'markdown')
                self.assertLessEqual(len(guide['guide'].encode()), 2048)
                self.assertEqual('camera.capture' in guide['guide'], enabled)
                self.assertEqual('camera.detect' in guide['guide'], enabled)
                self.assertEqual('presence.read' in guide['guide'], enabled)
                self.assertEqual('sensors.read' in guide['guide'], enabled)
                device = json.loads(output[1].split('@device ', 1)[1])
                self.assertEqual(device['device_family'], 'gadget')
                self.assertTrue(device['device.guide'])
                self.assertEqual('camera.capture' in device, enabled)
                self.assertEqual('camera.detect' in device, enabled)
                self.assertEqual('presence.read' in device, enabled)
                self.assertEqual('sensors.read' in device, enabled)
                if enabled:
                    self.assertEqual(device['sensors.read']['error']['code'], 'no_readings')

    def test_actual_registration_matches_upstream_device_contract(self):
        source = (ROOT / 'main/noise_control.cpp').read_text()
        functions = '\n'.join(function_source(source, signature) for signature in [
            'static cJSON *string_param(', 'static void add_command(',
            'static void add_register_metadata_string(', 'static char *build_register_json('])
        harness = r'''
#include "sdkconfig.h"
#include "box3_device.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#define nullptr NULL
#define ESP_LOGI(...) ((void)0)
typedef struct { char version[32]; } esp_app_desc_t;
static esp_app_desc_t app = { .version = "999.0.0" };
const esp_app_desc_t *esp_app_get_description(void) { return &app; }
bool ota_is_enabled(void) { return false; }
static char s_wifi_ssid[33] = "test", s_register_req_id[40];
static const char *s_node_id = "test-node", *s_display_name = "BOX-3";
static void copy_wifi_ssid(char *out, size_t n) { snprintf(out, n, "%s", s_wifi_ssid); }
static void make_uuid(char *out, size_t n) { snprintf(out, n, "test-request"); }
'''
        harness += functions + r'''
int main(void) {
    char *registration = build_register_json();
    assert(registration && strlen(registration) < 8192);
    puts(registration); free(registration); return 0;
}
'''
        for enabled in [False, True]:
            with self.subTest(features=enabled):
                register = json.loads(self.build_run(harness, enabled))
                params = register['params']
                self.assertEqual(params['device_family'], 'gadget')
                self.assertEqual(params['model_id'], 'muse-gadget-espressif-box-3')
                self.assertEqual(params['metadata']['model_name'], 'Espressif ESP32-S3-BOX-3')
                commands = params['commands_v2']
                self.assertIn('device.guide', commands)
                self.assertEqual('camera.capture' in commands, enabled)
                self.assertEqual('sensors.read' in commands, enabled)
                self.assertEqual('camera.detect' in commands, enabled)
                self.assertEqual('presence.read' in commands, enabled)
                if enabled:
                    self.assertEqual(commands['camera.capture']['timeout_ms'], 30000)
                    self.assertEqual(commands['camera.detect']['timeout_ms'], 25000)


if __name__ == '__main__':
    unittest.main()
