# SPDX-License-Identifier: Apache-2.0
"""Home-network web page: password, routes, photos, status, detections, the light and the console."""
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
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define CONFIG_HOMEHUB_DHT_SENSOR 1
#define CONFIG_HOMEHUB_BOX3_LIGHT 1
#define CONFIG_HOMEHUB_BOX3_L298N 1
#define CONFIG_HOMEHUB_BOX3_PERSON_FOLLOW 1
typedef void *httpd_handle_t;
typedef struct { const char *auth; const char *x_box3; void *user_ctx; size_t content_len; const char *body; size_t received; } httpd_req_t;
typedef enum { HTTP_GET = 1, HTTP_POST = 3 } httpd_method_t;
typedef struct {
    const char *uri;
    httpd_method_t method;
    esp_err_t (*handler)(httpd_req_t *r);
    void *user_ctx;
} httpd_uri_t;
typedef struct {
    unsigned task_priority, stack_size, task_caps, server_port, ctrl_port, max_open_sockets, max_uri_handlers;
    unsigned recv_wait_timeout, send_wait_timeout;
    bool lru_purge_enable;
} httpd_config_t;
#define HTTPD_DEFAULT_CONFIG() { .task_priority = 5, .stack_size = 4096, .task_caps = 3, \
    .server_port = 80, .ctrl_port = 32768, .max_open_sockets = 7, .max_uri_handlers = 8, .lru_purge_enable = false }
#define HTTPD_RESP_USE_STRLEN -1
typedef void esp_netif_t;
typedef struct { struct { uint32_t addr; } ip; } esp_netif_ip_info_t;
/* Arguments sit in an unevaluated sizeof, so log-only values still count as used. */
int fake_log(const char *, ...);
#define ESP_LOGI(tag, ...) ((void)(tag), (void)sizeof(fake_log(__VA_ARGS__)))
#define ESP_LOGW(tag, ...) ((void)(tag), (void)sizeof(fake_log(__VA_ARGS__)))
bool config_get_str(const char *key, char *out, size_t size);
bool config_set_str(const char *key, const char *value);
bool config_erase_key(const char *key);
esp_err_t httpd_start(httpd_handle_t *handle, const httpd_config_t *config);
esp_err_t httpd_stop(httpd_handle_t handle);
esp_err_t httpd_register_uri_handler(httpd_handle_t handle, const httpd_uri_t *uri);
size_t httpd_req_get_hdr_value_len(httpd_req_t *req, const char *field);
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t *req, const char *field, char *buf, size_t size);
esp_err_t httpd_resp_set_status(httpd_req_t *req, const char *status);
esp_err_t httpd_resp_set_type(httpd_req_t *req, const char *type);
esp_err_t httpd_resp_set_hdr(httpd_req_t *req, const char *field, const char *value);
esp_err_t httpd_resp_send(httpd_req_t *req, const char *buf, ssize_t len);
int httpd_req_recv(httpd_req_t *req, char *buf, size_t len);
#define L298N_REMOTE_FRESH_MS 500U
esp_err_t l298n_motor_remote_drive(int, int, unsigned);
int l298n_motor_remote_duty(unsigned);
esp_err_t person_follow_start(bool);
esp_err_t person_follow_preview_start(void);
esp_err_t person_follow_calibrate(double, const char **);
void person_follow_stop(void);
bool person_follow_enabled(void);
bool person_follow_remote_heartbeat(void);
bool person_follow_camera_in_use(void);
int mbedtls_base64_decode(unsigned char *, size_t, size_t *, const unsigned char *, size_t);
bool grove_camera_capture(char **jpeg_base64, const char **error);
#include "cJSON.h"
cJSON *grove_camera_detect(const char **error);
cJSON *person_follow_status(void);
bool light_set(bool on);
bool light_is_on(void);
void *heap_caps_malloc(size_t, unsigned);
esp_netif_t *esp_netif_get_handle_from_ifkey(const char *key);
esp_err_t esp_netif_get_ip_info(esp_netif_t *netif, esp_netif_ip_info_t *info);
'''


class WebConsoleTest(unittest.TestCase):
    def test_page_routes_and_password(self):
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory)
            (out / "fakes.h").write_text(FAKES)
            (out / "presence.h").write_text('#include "cJSON.h"\ncJSON *presence_status(void);\n')
            (out / "dht_sensor.h").write_text('#include "cJSON.h"\ncJSON *dht_sensor_command(void);\n')
            for name in ["config_store.h", "esp_heap_caps.h", "esp_http_server.h", "esp_log.h",
                         "esp_netif.h", "grove_camera.h", "light.h", "l298n_motor.h", "person_follow.h", "mbedtls/base64.h", "sdkconfig.h"]:
                p = out / name
                p.parent.mkdir(exist_ok=True)
                p.write_text('#include "fakes.h"\n')
            # Compiled from a copy, so its quoted includes find the fakes first.
            for name in ["web_console.c", "web_console.h"]:
                shutil.copy(ROOT / "main" / name, out / name)
            binary = out / "web"
            command = [*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall",
                       "-Wextra", "-Werror", "-fsanitize=address,undefined",
                       "-I", str(out), "-I", str(JSON), str(ROOT / "tests/web_console_harness.c"),
                       str(JSON / "cJSON.c"), "-lm", "-o", str(binary)]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('@web {"running":true,"url":"http://192.168.1.50/","user":"box3"}', result.stdout)
            # The password is never printed.
            self.assertNotIn("correct-horse", result.stdout)

    def test_wiring_under_the_option(self):
        main = ROOT / "main"
        self.assertIn("config HOMEHUB_BOX3_WEB\n", (main / "Kconfig.projbuild").read_text())
        cmake = (main / "CMakeLists.txt").read_text()
        self.assertIn('list(APPEND GADGET_SRCS "web_console.c")', cmake)
        self.assertIn("esp_http_server", cmake)
        app = (main / "app.c").read_text()
        self.assertIn("web_console_start();", app)
        console = (main / "sdk_token_console.c").read_text()
        at = console.index("web_console_console_command(line)")
        self.assertIn("#if CONFIG_HOMEHUB_BOX3_WEB", console[:at][-200:])


if __name__ == "__main__":
    unittest.main()
