/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include "notify.c"

/* Settings in a fake NVS. */
static char nvs_topic[80], nvs_server[120], nvs_photo[4];
static char *slot(const char *key) {
    if (!strcmp(key, KEY_TOPIC)) return nvs_topic;
    if (!strcmp(key, KEY_SERVER)) return nvs_server;
    if (!strcmp(key, KEY_PHOTO)) return nvs_photo;
    assert(0); return NULL;
}
bool config_get_str(const char *key, char *out, size_t size) {
    const char *value = slot(key);
    if (!*value || strlen(value) >= size) return false;
    strcpy(out, value); return true;
}
bool config_set_str(const char *key, const char *value) { strcpy(slot(key), value); return true; }
bool config_erase_key(const char *key) { slot(key)[0] = 0; return true; }

static int64_t now_ms;
static size_t dma_free = 64 * 1024, internal_free = 64 * 1024;
static int task_fail, tasks, captures, capture_fail;
int64_t esp_timer_get_time(void) { return now_ms * 1000; }
const char *esp_err_to_name(esp_err_t err) { (void)err; return "fake"; }
size_t heap_caps_get_free_size(unsigned caps) { return caps == MALLOC_CAP_DMA ? dma_free : internal_free; }
void *heap_caps_malloc(size_t n, unsigned caps) { assert(caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)); return malloc(n); }
void vTaskDeleteWithCaps(void *task) { assert(!task); }
static void (*pending_task)(void *);
static void *pending_arg;
int xTaskCreateWithCaps(void (*fn)(void *), const char *name, unsigned stack, void *arg,
                        int priority, void *handle, unsigned caps) {
    assert(!strcmp(name, "notify") && stack == 8192 && priority == 3 && !handle);
    assert(caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (task_fail) return 0;
    tasks++; pending_task = fn; pending_arg = arg;
    return pdPASS;
}
static void run_task(void) {
    assert(pending_task);
    void (*fn)(void *) = pending_task;
    pending_task = NULL;
    fn(pending_arg);
}
bool grove_camera_capture(char **jpeg_base64, const char **error) {
    captures++;
    if (capture_fail) { *error = "camera busy"; return false; }
    *jpeg_base64 = malloc(9); /* "/9j/2Q==" is FF D8 FF D9 */
    memcpy(*jpeg_base64, "/9j/2Q==", 9);
    return true;
}
int mbedtls_base64_decode(unsigned char *dst, size_t cap, size_t *got, const unsigned char *src, size_t n) {
    assert(n == 8 && !memcmp(src, "/9j/2Q==", 8) && cap >= 4);
    dst[0] = 0xff; dst[1] = 0xd8; dst[2] = 0xff; dst[3] = 0xd9; *got = 4; return 0;
}

/* The fake HTTP client records one request. */
static struct {
    int inits, method, status, body_len;
    esp_err_t perform;
    char url[200], title[40], tags[40], filename[40], message[120], content_type[40];
    unsigned char body[200];
    bool bundle, cleaned;
} http;
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *cfg) {
    http.inits++;
    snprintf(http.url, sizeof(http.url), "%s", cfg->url);
    http.method = cfg->method;
    http.bundle = cfg->crt_bundle_attach == esp_crt_bundle_attach;
    assert(cfg->disable_auto_redirect && cfg->timeout_ms == HTTP_TIMEOUT_MS);
    http.title[0] = http.tags[0] = http.filename[0] = http.message[0] = http.content_type[0] = 0;
    http.cleaned = false;
    return (void *)1;
}
esp_err_t esp_http_client_set_header(esp_http_client_handle_t c, const char *key, const char *value) {
    assert(c == (void *)1);
    char *dst = !strcmp(key, "Title") ? http.title : !strcmp(key, "Tags") ? http.tags
              : !strcmp(key, "Filename") ? http.filename : !strcmp(key, "Message") ? http.message
              : !strcmp(key, "Content-Type") ? http.content_type : NULL;
    assert(dst);
    snprintf(dst, 40 + (dst == http.message) * 80, "%s", value);
    return ESP_OK;
}
esp_err_t esp_http_client_set_post_field(esp_http_client_handle_t c, const char *data, int len) {
    assert(c == (void *)1 && len > 0 && (size_t)len < sizeof(http.body));
    memcpy(http.body, data, (size_t)len); http.body_len = len; return ESP_OK;
}
esp_err_t esp_http_client_perform(esp_http_client_handle_t c) { assert(c == (void *)1); return http.perform; }
int esp_http_client_get_status_code(esp_http_client_handle_t c) { assert(c == (void *)1); return http.status; }
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c) { assert(c == (void *)1); http.cleaned = true; return ESP_OK; }
esp_err_t esp_crt_bundle_attach(void *conf) { (void)conf; return ESP_OK; }

static void console(const char *line) { assert(notify_console_command(line)); }

int main(void) {
    http.status = 200;

    /* No topic: arrivals push nothing, and the test asks for one. */
    notify_arrival();
    assert(tasks == 0);
    console("notify_test");
    assert(tasks == 0);
    assert(!notify_console_command("notify_x"));

    /* Topics and servers are validated before they are kept. */
    console("notify_topic=bad topic!");
    assert(!nvs_topic[0]);
    console("notify_topic=box3-ABCdef_123");
    assert(!strcmp(nvs_topic, "box3-ABCdef_123"));
    console("notify_server=http://plain.example");
    console("notify_server=https://ntfy.example.com/");
    assert(!nvs_server[0]);

    /* An arrival: a text push to ntfy.sh, from the push task. */
    now_ms = 100000;
    notify_arrival();
    assert(tasks == 1 && http.inits == 0);
    run_task();
    assert(http.inits == 1 && http.cleaned && http.bundle);
    assert(!strcmp(http.url, "https://ntfy.sh/box3-ABCdef_123") && http.method == HTTP_METHOD_POST);
    assert(!strcmp(http.title, "BOX-3") && !strcmp(http.tags, "bust_in_silhouette"));
    assert(!strcmp(http.content_type, "text/plain") && !http.filename[0]);
    assert(http.body_len == (int)strlen("Someone arrived in front of the BOX-3."));
    assert(!memcmp(http.body, "Someone arrived in front of the BOX-3.", (size_t)http.body_len));
    assert(!strcmp(s_last_result, "sent") && !atomic_load(&s_sending));

    /* Within a minute: no second push. After it: one more. */
    now_ms += MIN_INTERVAL_MS - 1;
    notify_arrival();
    assert(tasks == 1);
    now_ms += 1;
    notify_arrival();
    assert(tasks == 2);
    /* While it is still being sent, another start is dropped. */
    console("notify_test");
    assert(tasks == 2);
    run_task();
    assert(http.inits == 2);

    /* Photos: a fresh JPEG goes as the body, the text as a header. */
    console("notify_photo=1");
    assert(!strcmp(nvs_photo, "1"));
    console("notify_server=https://ntfy.example.com");
    console("notify_test");
    run_task();
    assert(captures == 1 && http.method == HTTP_METHOD_PUT);
    assert(!strcmp(http.url, "https://ntfy.example.com/box3-ABCdef_123"));
    assert(!strcmp(http.filename, "box3.jpg") && !strcmp(http.tags, "test_tube"));
    assert(!strcmp(http.message, "Test notification from the BOX-3."));
    assert(http.body_len == 4 && http.body[0] == 0xff && http.body[1] == 0xd8);
    assert(!strcmp(s_last_result, "sent with a photo"));

    /* A failed photo still pushes, as text that says so. */
    capture_fail = 1;
    console("notify_test");
    run_task();
    assert(http.method == HTTP_METHOD_POST && !http.filename[0]);
    assert(strstr((char *)http.body, "(the photo failed)"));
    capture_fail = 0;

    /* Short of the control link's reserve: skipped before connecting. */
    int inits = http.inits;
    dma_free = NOISE_TX_DMA_RESERVE_BYTES + PUSH_RESERVE_BYTES - 1;
    console("notify_test");
    run_task();
    assert(http.inits == inits && strstr(s_last_result, "skipped"));
    dma_free = 64 * 1024;

    /* Server errors are reported, and the next push still runs. */
    console("notify_photo=0");
    http.status = 403;
    console("notify_test");
    run_task();
    assert(!strcmp(s_last_result, "failed: HTTP 403"));
    http.status = 200; http.perform = ESP_FAIL;
    console("notify_test");
    run_task();
    assert(!strcmp(s_last_result, "failed: fake"));
    http.perform = ESP_OK;

    /* A task that cannot start does not leave the sender stuck. */
    task_fail = 1;
    console("notify_test");
    assert(!atomic_load(&s_sending));
    task_fail = 0;

    console("notify");
    console("notify_server=");
    console("notify_topic=");
    assert(!nvs_topic[0] && !nvs_server[0]);
    now_ms += 10 * MIN_INTERVAL_MS;
    tasks = 0;
    notify_arrival();
    assert(tasks == 0);   /* off again */
    return 0;
}
