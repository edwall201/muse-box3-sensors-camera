// SPDX-License-Identifier: Apache-2.0
// Phone push notifications through ntfy, for arrivals in front of the camera.
#include "notify.h"

#include <ctype.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config_store.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "grove_camera.h"
#include "mbedtls/base64.h"
#include "noise_tunnel_internal.h"

#define KEY_TOPIC "notify_topic"
#define KEY_SERVER "notify_server"
#define KEY_PHOTO "notify_photo"
#define DEFAULT_SERVER "https://ntfy.sh"
#define TOPIC_MAX 64
#define SERVER_MAX 80   /* ">notify_server=" plus this fits the 96-byte console line */
#define MIN_INTERVAL_MS 60000
#define HTTP_TIMEOUT_MS 15000
/* Room beyond the control link's own reserve, as image downloads keep. TLS
 * buffers are in PSRAM (MBEDTLS_EXTERNAL_MEM_ALLOC) and lwIP may use PSRAM. */
#define PUSH_RESERVE_BYTES (4 * 1024)

static const char *TAG = "link.notify";

typedef enum { PUSH_ARRIVAL, PUSH_TEST } push_kind_t;

static atomic_bool s_sending;
static int64_t s_last_ms = -1;
static char s_last_result[64] = "none yet";

static bool topic_valid(const char *topic)
{
    size_t n = strlen(topic);
    if (n == 0 || n > TOPIC_MAX) return false;
    for (size_t i = 0; i < n; i++) {
        if (!isalnum((unsigned char)topic[i]) && topic[i] != '_' && topic[i] != '-') return false;
    }
    return true;
}

static bool server_valid(const char *server)
{
    size_t n = strlen(server);
    if (n <= 8 || n > SERVER_MAX || strncmp(server, "https://", 8) != 0) return false;
    for (size_t i = 8; i < n; i++) {
        unsigned char c = (unsigned char)server[i];
        if (!isalnum(c) && c != '.' && c != '-' && c != ':' && c != '/') return false;
    }
    return server[n - 1] != '/';
}

static bool load_topic(char *topic, size_t size)
{
    return config_get_str(KEY_TOPIC, topic, size) && topic_valid(topic);
}

static void load_server(char *server, size_t size)
{
    if (!config_get_str(KEY_SERVER, server, size) || !server_valid(server)) {
        snprintf(server, size, "%s", DEFAULT_SERVER);
    }
}

static bool photo_enabled(void)
{
    char value[4];
    return config_get_str(KEY_PHOTO, value, sizeof(value)) && !strcmp(value, "1");
}

static bool memory_allows_push(void)
{
    size_t keep = NOISE_TX_DMA_RESERVE_BYTES + PUSH_RESERVE_BYTES;
    return heap_caps_get_free_size(MALLOC_CAP_DMA) >= keep
           && heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) >= keep;
}

/* A fresh photo as JPEG bytes in PSRAM, or NULL. */
static unsigned char *take_photo(size_t *size, const char **error)
{
    char *base64 = NULL;
    *size = 0;
    if (!grove_camera_capture(&base64, error)) return NULL;
    size_t len = strlen(base64), capacity = len / 4 * 3, decoded = 0;
    unsigned char *jpeg = heap_caps_malloc(capacity ? capacity : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (jpeg && mbedtls_base64_decode(jpeg, capacity, &decoded, (const unsigned char *)base64, len) == 0) {
        *size = decoded;
    } else {
        free(jpeg);
        jpeg = NULL;
        *error = "photo could not be decoded";
    }
    free(base64);
    return jpeg;
}

static void set_result(const char *text)
{
    snprintf(s_last_result, sizeof(s_last_result), "%s", text);
}

static void send_push(push_kind_t kind)
{
    char topic[TOPIC_MAX + 1], server[SERVER_MAX + 1], url[SERVER_MAX + TOPIC_MAX + 2];
    if (!load_topic(topic, sizeof(topic))) {
        set_result("no topic set");
        return;
    }
    load_server(server, sizeof(server));
    snprintf(url, sizeof(url), "%s/%s", server, topic);

    const char *message = kind == PUSH_TEST ? "Test notification from the BOX-3."
                                            : "Someone arrived in front of the BOX-3.";
    size_t photo_size = 0;
    unsigned char *photo = NULL;
    const char *photo_error = NULL;
    if (photo_enabled()) {
        photo = take_photo(&photo_size, &photo_error);
        if (!photo) {
            ESP_LOGW(TAG, "sending without a photo: %s", photo_error ? photo_error : "capture failed");
            message = kind == PUSH_TEST ? "Test notification from the BOX-3 (the photo failed)."
                                        : "Someone arrived in front of the BOX-3 (the photo failed).";
        }
    }
    if (!memory_allows_push()) {
        free(photo);
        set_result("skipped: memory short of the link's reserve");
        ESP_LOGW(TAG, "push skipped: memory is short of the control link's reserve");
        return;
    }

    esp_http_client_config_t cfg = {
        .url = url,
        .method = photo ? HTTP_METHOD_PUT : HTTP_METHOD_POST,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = HTTP_TIMEOUT_MS,
        .buffer_size = 1024,
        .buffer_size_tx = 1024,
        .disable_auto_redirect = true,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        free(photo);
        set_result("failed: out of memory");
        return;
    }
    esp_http_client_set_header(client, "Title", "BOX-3");
    esp_http_client_set_header(client, "Tags", kind == PUSH_TEST ? "test_tube" : "bust_in_silhouette");
    if (photo) {
        /* With a file as the body, the text goes in a header. */
        esp_http_client_set_header(client, "Filename", "box3.jpg");
        esp_http_client_set_header(client, "Message", message);
        esp_http_client_set_post_field(client, (const char *)photo, (int)photo_size);
    } else {
        esp_http_client_set_header(client, "Content-Type", "text/plain");
        esp_http_client_set_post_field(client, message, (int)strlen(message));
    }
    size_t dma_before = heap_caps_get_free_size(MALLOC_CAP_DMA);
    esp_err_t err = esp_http_client_perform(client);
    ESP_LOGI(TAG, "DMA memory free: %u KB before, %u KB after", (unsigned)(dma_before / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_DMA) / 1024));
    int status = err == ESP_OK ? esp_http_client_get_status_code(client) : 0;
    esp_http_client_cleanup(client);
    free(photo);

    char result[64];
    if (err != ESP_OK) snprintf(result, sizeof(result), "failed: %s", esp_err_to_name(err));
    else if (status != 200) snprintf(result, sizeof(result), "failed: HTTP %d", status);
    else snprintf(result, sizeof(result), "sent%s", photo_size ? " with a photo" : "");
    set_result(result);
    if (err == ESP_OK && status == 200) ESP_LOGI(TAG, "push %s", result);
    else ESP_LOGW(TAG, "push %s", result);
}

static void push_task(void *arg)
{
    send_push((push_kind_t)(intptr_t)arg);
    atomic_store(&s_sending, false);
    vTaskDeleteWithCaps(NULL);
}

static void start_push(push_kind_t kind)
{
    if (atomic_exchange(&s_sending, true)) {
        ESP_LOGI(TAG, "push skipped: one is still being sent");
        return;
    }
    if (xTaskCreateWithCaps(push_task, "notify", 8192, (void *)(intptr_t)kind, 3, NULL,
                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        atomic_store(&s_sending, false);
        set_result("failed: could not start");
        ESP_LOGW(TAG, "push skipped: could not start its task");
    }
}

void notify_arrival(void)
{
    char topic[TOPIC_MAX + 1];
    if (!load_topic(topic, sizeof(topic))) return;   /* pushes are off */
    int64_t now_ms = esp_timer_get_time() / 1000;
    if (s_last_ms >= 0 && now_ms - s_last_ms < MIN_INTERVAL_MS) {
        ESP_LOGI(TAG, "push skipped: the last one was under a minute ago");
        return;
    }
    s_last_ms = now_ms;
    start_push(PUSH_ARRIVAL);
}

static void print_status(void)
{
    char topic[TOPIC_MAX + 1], server[SERVER_MAX + 1];
    bool has_topic = load_topic(topic, sizeof(topic));
    load_server(server, sizeof(server));
    /* The topic works like a password: show only its start. */
    printf("@notify {\"topic\":%s%.3s%s,\"server\":\"%s\",\"photo\":%s,\"last\":\"%s\"}\n",
           has_topic ? "\"" : "null", has_topic ? topic : "", has_topic ? "...\"" : "",
           server, photo_enabled() ? "true" : "false", s_last_result);
}

static void reply(bool ok, const char *message)
{
    printf("@notify {\"ok\":%s,\"message\":\"%s\"}\n", ok ? "true" : "false", message);
}

bool notify_console_command(const char *line)
{
    if (!strcmp(line, "notify")) {
        print_status();
    } else if (!strcmp(line, "notify_test")) {
        char topic[TOPIC_MAX + 1];
        if (!load_topic(topic, sizeof(topic))) {
            reply(false, "set a topic first: >notify_topic=<topic>");
        } else {
            start_push(PUSH_TEST);
            reply(true, "sending; check >notify in a few seconds");
        }
    } else if (!strncmp(line, "notify_topic=", 13)) {
        const char *topic = line + 13;
        if (!*topic) {
            config_erase_key(KEY_TOPIC);
            reply(true, "topic cleared; pushes are off");
        }
        else if (!topic_valid(topic)) reply(false, "use 1-64 of A-Z a-z 0-9 _ -");
        else reply(config_set_str(KEY_TOPIC, topic), "topic saved");
    } else if (!strncmp(line, "notify_server=", 14)) {
        const char *server = line + 14;
        if (!*server) {
            config_erase_key(KEY_SERVER);
            reply(true, "server reset to https://ntfy.sh");
        }
        else if (!server_valid(server)) reply(false, "use an https:// URL without a trailing slash");
        else reply(config_set_str(KEY_SERVER, server), "server saved");
    } else if (!strcmp(line, "notify_photo=1") || !strcmp(line, "notify_photo=0")) {
        bool on = line[13] == '1';
        reply(config_set_str(KEY_PHOTO, on ? "1" : "0"), on ? "photos on" : "photos off");
    } else {
        return false;
    }
    fflush(stdout);
    return true;
}
