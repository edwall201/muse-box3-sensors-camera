/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include "web_console.c"

/* Fake NVS. */
static char nvs_password[80];
bool config_get_str(const char *key, char *out, size_t size) {
    assert(!strcmp(key, KEY_PASSWORD));
    if (!*nvs_password || strlen(nvs_password) >= size) return false;
    strcpy(out, nvs_password); return true;
}
bool config_set_str(const char *key, const char *value) {
    assert(!strcmp(key, KEY_PASSWORD)); strcpy(nvs_password, value); return true;
}
bool config_erase_key(const char *key) { assert(!strcmp(key, KEY_PASSWORD)); nvs_password[0] = 0; return true; }

/* Fake server: records the start, the routes and one response. */
static int starts, stops, start_fail;
static httpd_config_t started;
static httpd_uri_t routes_seen[8];
static int route_count;
esp_err_t httpd_start(httpd_handle_t *handle, const httpd_config_t *config) {
    starts++;
    if (start_fail) return ESP_FAIL;
    started = *config; route_count = 0; *handle = (void *)1; return ESP_OK;
}
esp_err_t httpd_stop(httpd_handle_t handle) { assert(handle == (void *)1); stops++; return ESP_OK; }
esp_err_t httpd_register_uri_handler(httpd_handle_t handle, const httpd_uri_t *uri) {
    assert(handle == (void *)1 && route_count < 8); routes_seen[route_count++] = *uri; return ESP_OK;
}
static struct {
    char status[40], type[40], auth_header[80], cache[20];
    unsigned char body[8192];
    size_t body_len;
} resp;
size_t httpd_req_get_hdr_value_len(httpd_req_t *req, const char *field) {
    if (!strcmp(field, "X-BOX3")) return req->x_box3 ? strlen(req->x_box3) : 0;
    assert(!strcmp(field, "Authorization")); return req->auth ? strlen(req->auth) : 0;
}
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t *req, const char *field, char *buf, size_t size) {
    assert(!strcmp(field, "Authorization") && req->auth && strlen(req->auth) < size);
    strcpy(buf, req->auth); return ESP_OK;
}
esp_err_t httpd_resp_set_status(httpd_req_t *req, const char *status) { (void)req; snprintf(resp.status, sizeof(resp.status), "%s", status); return ESP_OK; }
esp_err_t httpd_resp_set_type(httpd_req_t *req, const char *type) { (void)req; snprintf(resp.type, sizeof(resp.type), "%s", type); return ESP_OK; }
esp_err_t httpd_resp_set_hdr(httpd_req_t *req, const char *field, const char *value) {
    (void)req;
    if (!strcmp(field, "WWW-Authenticate")) snprintf(resp.auth_header, sizeof(resp.auth_header), "%s", value);
    else if (!strcmp(field, "Cache-Control")) snprintf(resp.cache, sizeof(resp.cache), "%s", value);
    else assert(0);
    return ESP_OK;
}
esp_err_t httpd_resp_send(httpd_req_t *req, const char *buf, ssize_t len) {
    (void)req;
    size_t n = len == HTTPD_RESP_USE_STRLEN ? strlen(buf) : (size_t)len;
    assert(n < sizeof(resp.body));
    memcpy(resp.body, buf, n); resp.body[n] = 0; resp.body_len = n;
    return ESP_OK;
}

/* A real Base64 decoder, so the password check is exercised end to end. */
int mbedtls_base64_decode(unsigned char *dst, size_t cap, size_t *got, const unsigned char *src, size_t n) {
    static const char *alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (n % 4) return -1;
    size_t out = 0;
    for (size_t i = 0; i < n; i += 4) {
        unsigned v = 0; int pad = 0;
        for (int k = 0; k < 4; k++) {
            unsigned char c = src[i + k];
            const char *p = c == '=' ? NULL : strchr(alphabet, c);
            if (c == '=') pad++; else if (!p || !c) return -1;
            v = v << 6 | (p ? (unsigned)(p - alphabet) : 0);
        }
        for (int k = 0; k < 3 - pad; k++) {
            if (out >= cap) return -2;
            dst[out++] = (unsigned char)(v >> (16 - 8 * k));
        }
    }
    *got = out; return 0;
}

static int captures, capture_fail;
bool grove_camera_capture(char **jpeg_base64, const char **error) {
    captures++;
    if (capture_fail) { *error = "Grove camera timed out; check its USB power and I2C wiring"; return false; }
    *jpeg_base64 = malloc(9); memcpy(*jpeg_base64, "/9j/2Q==", 9); /* FF D8 FF D9 */
    return true;
}
static int detects, detect_fail;
cJSON *grove_camera_detect(const char **error) {
    detects++;
    if (detect_fail) { *error = "Grove camera timed out; check its USB power and I2C wiring"; return NULL; }
    return cJSON_Parse("{\"model\":\"Face Detection\",\"count\":1,\"units\":\"fraction\",\"objects\":"
                       "[{\"label\":\"face\",\"score\":88,\"x\":0.42,\"y\":0.4,\"w\":0.12,\"h\":0.18}],"
                       "\"inference_ms\":41}");
}
void *heap_caps_malloc(size_t n, unsigned caps) { assert(caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)); return malloc(n); }
cJSON *presence_status(void) { return cJSON_Parse("{\"camera\":\"ok\",\"present\":true,\"arrived_s\":12,\"events\":[]}"); }
cJSON *dht_sensor_command(void) {
    return cJSON_Parse("{\"ok\":true,\"payload\":{\"temperature\":{\"value\":24},\"humidity\":{\"value\":33}}}");
}
static bool light_on, light_fail;
static int light_sets;
bool light_set(bool on) { light_sets++; if (light_fail) return false; light_on = on; return true; }
bool light_is_on(void) { return light_on; }
static uint32_t ip_addr = 192 | 168 << 8 | 1 << 16 | 50u << 24;   /* lwIP byte order */
esp_netif_t *esp_netif_get_handle_from_ifkey(const char *key) { assert(!strcmp(key, "WIFI_STA_DEF")); return (void *)2; }
esp_err_t esp_netif_get_ip_info(esp_netif_t *netif, esp_netif_ip_info_t *info) {
    assert(netif == (void *)2); info->ip.addr = ip_addr; return ESP_OK;
}

static const httpd_uri_t *route(const char *uri) {
    for (int i = 0; i < route_count; i++) {
        if (!strcmp(routes_seen[i].uri, uri)) return &routes_seen[i];
    }
    assert(0); return NULL;
}
static void send_request(const char *uri, httpd_method_t method, const char *auth, const char *x_box3) {
    memset(&resp, 0, sizeof(resp));
    const httpd_uri_t *r = route(uri);
    assert(r->method == method);
    httpd_req_t req = { .auth = auth, .x_box3 = x_box3, .user_ctx = r->user_ctx };
    assert(r->handler(&req) == ESP_OK);
}
static void request(const char *uri, const char *auth) { send_request(uri, HTTP_GET, auth, NULL); }
static void post(const char *uri, const char *auth, const char *x_box3) { send_request(uri, HTTP_POST, auth, x_box3); }
#define GOOD "Basic Ym94Mzpjb3JyZWN0LWhvcnNl"          /* box3:correct-horse */
#define WRONG "Basic Ym94Mzp3cm9uZy1ob3JzZTE="         /* box3:wrong-horse1 */
#define LONGER "Basic Ym94Mzpjb3JyZWN0LWhvcnNleA=="    /* box3:correct-horsex */

int main(void) {
    /* Without a password the page stays off. */
    web_console_start();
    assert(starts == 0);
    assert(web_console_console_command("web_password=short"));
    assert(web_console_console_command("web_password=has:colon1"));
    assert(web_console_console_command("web_password=has space1"));
    assert(!nvs_password[0] && starts == 0);
    assert(!web_console_console_command("webx"));

    /* A password starts it, with its stack in PSRAM and few sockets. */
    assert(web_console_console_command("web_password=correct-horse"));
    assert(starts == 1 && !strcmp(nvs_password, "correct-horse"));
    assert(started.stack_size == 8192 && started.task_caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    assert(started.max_open_sockets == 3 && started.lru_purge_enable && route_count == 6);
    assert(started.max_uri_handlers >= (unsigned)route_count);
    web_console_start();
    assert(starts == 1);   /* already running */

    /* Every route asks for the password. */
    const char *uris[] = { "/", "/status", "/photo.jpg", "/detect", "/light/on", "/light/off" };
    const char *auths[] = { NULL, "Bearer x", WRONG, LONGER, "Basic !!!!", "Basic Ym94Mw==" };
    for (int u = 0; u < 6; u++) {
        for (unsigned a = 0; a < sizeof(auths) / sizeof(auths[0]); a++) {
            send_request(uris[u], u >= 4 ? HTTP_POST : HTTP_GET, auths[a], "1");
            assert(!strcmp(resp.status, "401 Unauthorized") && strstr(resp.auth_header, "Basic realm"));
        }
    }
    assert(captures == 0 && detects == 0 && light_sets == 0);

    request("/", GOOD);
    assert(!resp.status[0] && !strcmp(resp.type, "text/html; charset=utf-8") && !strcmp(resp.cache, "no-store"));
    assert(!strncmp((char *)resp.body, "<!doctype html>", 15) && strstr((char *)resp.body, "photo.jpg"));
    assert(strstr((char *)resp.body, "id=save") && strstr((char *)resp.body, "a.download='box3-"));
    assert(strstr((char *)resp.body, "id=lightcard hidden") && strstr((char *)resp.body, "'X-BOX3':'1'"));

    request("/status", GOOD);
    assert(!strcmp(resp.type, "application/json"));
    cJSON *status = cJSON_Parse((char *)resp.body);
    assert(cJSON_IsTrue(cJSON_GetObjectItem(cJSON_GetObjectItem(status, "presence"), "present")));
    assert(cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(status, "sensors"), "temperature"), "value")->valueint == 24);
    assert(cJSON_IsFalse(cJSON_GetObjectItem(cJSON_GetObjectItem(status, "light"), "on")));
    cJSON_Delete(status);

    /* The light: POST with the X-BOX3 header, so a cross-site form cannot switch it. */
    post("/light/on", GOOD, NULL);
    assert(!strcmp(resp.status, "403 Forbidden") && light_sets == 0 && !light_on);
    post("/light/on", GOOD, "1");
    assert(!resp.status[0] && !strcmp(resp.type, "application/json") && !strcmp(resp.cache, "no-store"));
    assert(!strcmp((char *)resp.body, "{\"on\":true}") && light_on);
    request("/status", GOOD);
    status = cJSON_Parse((char *)resp.body);
    assert(cJSON_IsTrue(cJSON_GetObjectItem(cJSON_GetObjectItem(status, "light"), "on")));
    cJSON_Delete(status);
    post("/light/off", GOOD, "1");
    assert(!strcmp((char *)resp.body, "{\"on\":false}") && !light_on);
    light_fail = 1;
    post("/light/on", GOOD, "1");
    assert(!strcmp(resp.status, "503 Service Unavailable") && !light_on);
    light_fail = 0;

    request("/photo.jpg", GOOD);
    assert(captures == 1 && !resp.status[0] && !strcmp(resp.type, "image/jpeg") && resp.body_len == 4);
    assert(resp.body[0] == 0xff && resp.body[1] == 0xd8 && resp.body[3] == 0xd9 && !atomic_load(&s_photo_busy));
    capture_fail = 1;
    request("/photo.jpg", GOOD);
    assert(!strcmp(resp.status, "503 Service Unavailable") && strstr((char *)resp.body, "timed out"));
    capture_fail = 0;
    atomic_store(&s_photo_busy, true);   /* one photo at a time */
    request("/photo.jpg", GOOD);
    assert(!strcmp(resp.status, "503 Service Unavailable") && captures == 2);
    atomic_store(&s_photo_busy, false);

    /* Detections: the console's JSON shape, a 503 with the camera's reason, and
     * no detection while a photo holds the camera. */
    request("/detect", GOOD);
    assert(detects == 1 && !resp.status[0] && !strcmp(resp.type, "application/json") && !strcmp(resp.cache, "no-store"));
    cJSON *detect = cJSON_Parse((char *)resp.body);
    assert(cJSON_IsTrue(cJSON_GetObjectItem(detect, "ok")));
    cJSON *object = cJSON_GetArrayItem(cJSON_GetObjectItem(cJSON_GetObjectItem(detect, "payload"), "objects"), 0);
    assert(cJSON_GetObjectItem(object, "score")->valueint == 88 && cJSON_GetObjectItem(object, "x")->valuedouble == 0.42);
    cJSON_Delete(detect);
    detect_fail = 1;
    request("/detect", GOOD);
    assert(!strcmp(resp.status, "503 Service Unavailable") && strstr((char *)resp.body, "timed out") && detects == 2);
    detect_fail = 0;
    atomic_store(&s_photo_busy, true);
    request("/detect", GOOD);
    assert(!strcmp(resp.status, "503 Service Unavailable") && strstr((char *)resp.body, "photo") && detects == 2);
    atomic_store(&s_photo_busy, false);

    assert(web_console_console_command("web"));

    /* Clearing the password stops the page; a failed start is reported. */
    assert(web_console_console_command("web_password="));
    assert(stops == 1 && !nvs_password[0]);
    start_fail = 1;
    assert(web_console_console_command("web_password=correct-horse"));
    assert(starts == 2 && !s_server);
    start_fail = 0;
    web_console_start();
    assert(starts == 3 && s_server);
    return 0;
}
