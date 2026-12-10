# SPDX-License-Identifier: Apache-2.0
"""ntfy phone pushes: settings, request shape, photos, limits and failures."""
from pathlib import Path
import os
import shlex
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

FAKES = r'''#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef int esp_err_t;
typedef void *esp_http_client_handle_t;
typedef enum { HTTP_METHOD_GET, HTTP_METHOD_POST, HTTP_METHOD_PUT } esp_http_client_method_t;
typedef struct {
    const char *url;
    esp_http_client_method_t method;
    esp_err_t (*crt_bundle_attach)(void *conf);
    int timeout_ms, buffer_size, buffer_size_tx;
    bool disable_auto_redirect;
} esp_http_client_config_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define MALLOC_CAP_DMA 4
#define MALLOC_CAP_INTERNAL 8
#define pdPASS 1
#define NOISE_TX_DMA_RESERVE_BYTES (16 * 1024)
/* Arguments sit in an unevaluated sizeof, so log-only values still count as used. */
int fake_log(const char *, ...);
#define ESP_LOGI(tag, ...) ((void)(tag), (void)sizeof(fake_log(__VA_ARGS__)))
#define ESP_LOGW(tag, ...) ((void)(tag), (void)sizeof(fake_log(__VA_ARGS__)))
bool config_get_str(const char *key, char *out, size_t size);
bool config_set_str(const char *key, const char *value);
bool config_erase_key(const char *key);
int64_t esp_timer_get_time(void);
const char *esp_err_to_name(esp_err_t);
size_t heap_caps_get_free_size(unsigned caps);
void *heap_caps_malloc(size_t, unsigned);
void vTaskDeleteWithCaps(void *);
int xTaskCreateWithCaps(void (*)(void *), const char *, unsigned, void *, int, void *, unsigned);
bool grove_camera_capture(char **jpeg_base64, const char **error);
int mbedtls_base64_decode(unsigned char *, size_t, size_t *, const unsigned char *, size_t);
esp_err_t esp_crt_bundle_attach(void *conf);
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *);
esp_err_t esp_http_client_set_header(esp_http_client_handle_t, const char *, const char *);
esp_err_t esp_http_client_set_post_field(esp_http_client_handle_t, const char *, int);
esp_err_t esp_http_client_perform(esp_http_client_handle_t);
int esp_http_client_get_status_code(esp_http_client_handle_t);
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t);
'''


class NotifyTest(unittest.TestCase):
    def test_pushes(self):
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory)
            (out / "fakes.h").write_text(FAKES)
            for name in ["config_store.h", "esp_crt_bundle.h", "esp_heap_caps.h", "esp_http_client.h",
                         "esp_log.h", "esp_timer.h", "freertos/FreeRTOS.h", "freertos/idf_additions.h",
                         "freertos/task.h", "grove_camera.h", "mbedtls/base64.h",
                         "noise_tunnel_internal.h"]:
                p = out / name
                p.parent.mkdir(exist_ok=True)
                p.write_text('#include "fakes.h"\n')
            # Compiled from a copy, so its quoted includes find the fakes first.
            for name in ["notify.c", "notify.h"]:
                shutil.copy(ROOT / "main" / name, out / name)
            binary = out / "notify"
            command = [*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall",
                       "-Wextra", "-Werror", "-fsanitize=address,undefined",
                       "-I", str(out), str(ROOT / "tests/notify_harness.c"), "-o", str(binary)]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            # The status line never shows the whole topic, which works like a password.
            status = [l for l in result.stdout.splitlines() if l.startswith('@notify {"topic"')]
            self.assertEqual(len(status), 1, result.stdout)
            self.assertIn('"topic":"box...","server":"https://ntfy.example.com"', status[0])
            self.assertNotIn("box3-ABCdef_123", result.stdout)

    def test_wiring_under_the_option(self):
        main = ROOT / "main"
        kconfig = (main / "Kconfig.projbuild").read_text()
        self.assertIn("config HOMEHUB_BOX3_PRESENCE_NOTIFY\n", kconfig)
        self.assertIn('list(APPEND GADGET_SRCS "notify.c")', (main / "CMakeLists.txt").read_text())
        console = (main / "sdk_token_console.c").read_text()
        self.assertIn("notify_console_command(line)", console)
        at = console.index("notify_console_command(line)")
        self.assertIn("#if CONFIG_HOMEHUB_BOX3_PRESENCE_NOTIFY", console[:at][-200:])


if __name__ == "__main__":
    unittest.main()
