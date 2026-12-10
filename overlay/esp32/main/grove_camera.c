// SPDX-License-Identifier: Apache-2.0
/* Seeed_Arduino_SSCMA's I2C transport: 0x10, operation, big-endian
 * length, optional payload, two zero checksum bytes; separate transfers
 * with >=2ms gaps. The XIAO headers expose the 3.3V side of its shifters.
 *
 * The BOX-3 BSP allocates both hardware I2C ports, including the unused
 * dock bus on GPIO41/40. Use Espressif's software bus on GPIO39/21 so the
 * GPIO41 call button and the board's audio/touch buses keep their pins.
 */
#include "grove_camera.h"
#include "grove_i2c.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "i2c_bus.h"
#include "mbedtls/base64.h"
#include "sscma_proto.h"

#define GROVE_SDA 39
#define GROVE_SCL 21
#define GROVE_ADDRESS 0x62
#define GROVE_HZ 200000
#define RX_MAX (192 * 1024)
#define CAPTURE_MS 22000
#define DETECT_MS 15000
#define DETECT_MAX_ITEMS 20
#define INFO_MAX (16 * 1024)
#define STEP_MS 4000        /* one AT reply, or one INVOKE event */
#define RETRY_MIN_MS 3000   /* time a second detection attempt needs */
#define COMMAND_WAIT_MS 5000 /* a command waits this long for a presence check */
#define PRESENCE_MS 6000    /* one background presence check */

static const char *TAG = "link.grove.camera";
static i2c_bus_handle_t s_bus;
static i2c_bus_device_handle_t s_dev;
static atomic_bool s_busy;
static atomic_bool s_console_busy;
static sscma_rx_t s_rx = { .max = RX_MAX };

/* Muse's commands wait for a background presence check to finish; the
 * presence check itself never waits (wait_ms 0). */
static bool take_camera(int wait_ms)
{
    for (int waited = 0; atomic_exchange(&s_busy, true); waited += 20) {
        if (waited >= wait_ms) return false;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return true;
}

static void gap(void)
{
    vTaskDelay(pdMS_TO_TICKS(2) + 1);
}

static esp_err_t prepare_bus(void)
{
    if (!s_bus) {
        const i2c_config_t cfg = {
            .mode = I2C_MODE_MASTER,
            .sda_io_num = GROVE_SDA,
            .scl_io_num = GROVE_SCL,
            .sda_pullup_en = true,
            .scl_pullup_en = true,
            .master.clk_speed = GROVE_HZ,
        };
        s_bus = i2c_bus_create((i2c_port_t)I2C_NUM_SW_0, &cfg);
        if (!s_bus) return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t grove_i2c_acquire(i2c_bus_handle_t *bus, int wait_ms)
{
    if (!bus || wait_ms < 0) return ESP_ERR_INVALID_ARG;
    *bus = NULL;
    if (!take_camera(wait_ms)) return ESP_ERR_INVALID_STATE;
    esp_err_t err = prepare_bus();
    if (err != ESP_OK) {
        atomic_store(&s_busy, false);
        return err;
    }
    *bus = s_bus;
    return ESP_OK;
}

void grove_i2c_release(void)
{
    atomic_store(&s_busy, false);
}

static esp_err_t prepare(void)
{
    esp_err_t err = prepare_bus();
    if (err != ESP_OK) return err;
    if (!s_dev) {
        s_dev = i2c_bus_device_create(s_bus, GROVE_ADDRESS, GROVE_HZ);
        if (!s_dev) return ESP_ERR_NO_MEM;
        ESP_LOGI(TAG, "Grove I2C ready: SDA GPIO%d, SCL GPIO%d, address 0x%02x, configured %u Hz",
                 GROVE_SDA, GROVE_SCL, GROVE_ADDRESS, (unsigned)GROVE_HZ);
    }
    return ESP_OK;
}

static esp_err_t packet(uint8_t operation, const void *payload, uint16_t size)
{
    if (payload && size > SSCMA_MAX_PAYLOAD) return ESP_ERR_INVALID_SIZE;
    uint8_t buf[SSCMA_PACKET] = {0x10, operation, size >> 8, size & 255};
    size_t bytes = 6;
    if (payload) {
        memcpy(buf + 4, payload, size);
        bytes += size;
    }
    gap();
    return i2c_bus_write_bytes(s_dev, NULL_I2C_MEM_ADDR, bytes, buf);
}

static esp_err_t command(const char *at)
{
    size_t size = strlen(at);
    return size <= SSCMA_MAX_PAYLOAD ? packet(SSCMA_CMD_WRITE, at, size)
                                    : ESP_ERR_INVALID_SIZE;
}

/* Read at most 250 bytes per iteration, so command deadlines are checked
 * between chunks even if a broken slave reports a never-ending response. */
static esp_err_t receive(void)
{
    uint8_t length[2];
    esp_err_t err = packet(SSCMA_CMD_AVAILABLE, NULL, 0);
    if (err != ESP_OK) return err;
    gap();
    err = i2c_bus_read_bytes(s_dev, NULL_I2C_MEM_ADDR, 2, length);
    if (err != ESP_OK) return err;
    unsigned size = (unsigned)length[0] << 8 | length[1];
    if (size == 0xffff) return ESP_ERR_INVALID_RESPONSE;
    if (!size) return ESP_OK;
    if (size > SSCMA_MAX_PAYLOAD) size = SSCMA_MAX_PAYLOAD;
    err = packet(SSCMA_CMD_READ, NULL, size);
    if (err != ESP_OK) return err;
    uint8_t buf[SSCMA_MAX_PAYLOAD];
    gap();
    err = i2c_bus_read_bytes(s_dev, NULL_I2C_MEM_ADDR, size, buf);
    if (err != ESP_OK) return err;
    return sscma_rx_feed(&s_rx, buf, size) ? ESP_OK : ESP_ERR_NO_MEM;
}

static bool number_is(const cJSON *json, const char *key, int expected)
{
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(json, key);
    return cJSON_IsNumber(value) && value->valuedouble == expected;
}

/* Query replies may carry the '?' of their command ("INFO?"). */
static bool name_is(const char *got, const char *name)
{
    size_t n = strlen(name);
    return got && strncmp(got, name, n) == 0 && (!got[n] || (got[n] == '?' && !got[n + 1]));
}

/* A non-zero "code" means the Grove rejected the command: ESP_ERR_NOT_ALLOWED,
 * kept apart from I2C errors (ESP_FAIL and others) so they are not confused. */
static esp_err_t wait_for(const char *name, int type, int64_t deadline, cJSON **out)
{
    *out = NULL;
    const char *kind = type == SSCMA_TYPE_EVENT ? "event" : "reply";
    while (esp_timer_get_time() < deadline) {
        char *raw;
        while ((raw = sscma_rx_next(&s_rx))) {
            cJSON *json = cJSON_Parse(raw);
            const char *got = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(json, "name"));
            if (name_is(got, name) && number_is(json, "type", type)) {
                if (!number_is(json, "code", 0)) {
                    ESP_LOGW(TAG, "%s %s returned code %g", name, kind,
                             cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(json, "code")));
                    cJSON_Delete(json);
                    return ESP_ERR_NOT_ALLOWED;
                }
                *out = json;
                return ESP_OK;
            }
            cJSON_Delete(json);
        }
        esp_err_t err = receive();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "I2C read failed waiting for the %s %s (%s)", name, kind, esp_err_to_name(err));
            return err;
        }
    }
    ESP_LOGW(TAG, "no %s %s in time", name, kind);
    return ESP_ERR_TIMEOUT;
}

static int64_t step_deadline(int64_t deadline)
{
    int64_t step = esp_timer_get_time() + STEP_MS * 1000LL;
    return step < deadline ? step : deadline;
}

static esp_err_t request_reply(const char *at, const char *name, int64_t deadline, cJSON **reply)
{
    *reply = NULL;
    if (esp_timer_get_time() >= deadline) return ESP_ERR_TIMEOUT;
    esp_err_t err = command(at);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "I2C write failed sending %s (%s)", name, esp_err_to_name(err));
        return err;
    }
    return wait_for(name, SSCMA_TYPE_RESPONSE, step_deadline(deadline), reply);
}

static esp_err_t request(const char *at, const char *name, int64_t deadline)
{
    cJSON *reply = NULL;
    esp_err_t err = request_reply(at, name, deadline, &reply);
    cJSON_Delete(reply);
    return err;
}

/* Validate the payload before exposing it to Muse or the USB test command. */
static esp_err_t extract_image(const cJSON *event, char **out)
{
    const cJSON *data = cJSON_GetObjectItemCaseSensitive(event, "data");
    const char *image = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(data, "image"));
    if (!image) return ESP_ERR_INVALID_RESPONSE;
    size_t len = strlen(image);
    if (len < 8 || len > RX_MAX - 1024 || len % 4) return ESP_ERR_INVALID_RESPONSE;
    size_t capacity = len / 4 * 3, decoded = 0;
    unsigned char *jpeg = heap_caps_malloc(capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!jpeg) return ESP_ERR_NO_MEM;
    int rc = mbedtls_base64_decode(jpeg, capacity, &decoded, (const unsigned char *)image, len);
    /* The Grove pads its JPEG buffer with NUL bytes (observed on the
     * factory 2025.01.02 firmware). Remove that padding, then require EOI. */
    while (decoded > 4 && jpeg[decoded - 1] == 0) decoded--;
    bool valid = rc == 0 && decoded >= 4 && jpeg[0] == 0xff && jpeg[1] == 0xd8
                 && jpeg[decoded - 2] == 0xff && jpeg[decoded - 1] == 0xd9;
    if (!valid) { free(jpeg); return ESP_ERR_INVALID_RESPONSE; }
    size_t encoded_capacity = (decoded + 2) / 3 * 4 + 1, encoded = 0;
    char *copy = heap_caps_malloc(encoded_capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!copy) { free(jpeg); return ESP_ERR_NO_MEM; }
    rc = mbedtls_base64_encode((unsigned char *)copy, encoded_capacity, &encoded, jpeg, decoded);
    free(jpeg);
    if (rc) { free(copy); return ESP_ERR_INVALID_RESPONSE; }
    copy[encoded] = 0;
    *out = copy;
    return ESP_OK;
}

static esp_err_t capture_once(int64_t deadline, char **jpeg_base64)
{
    sscma_rx_free(&s_rx);
    /* A previous timed-out capture might still be sampling. BREAK also
     * stops an old continuous preview before we take a fresh photograph. */
    esp_err_t err = request("AT+BREAK\r\n", "BREAK", deadline);
    sscma_rx_free(&s_rx);
    if (err == ESP_OK) err = request("AT+SENSOR=1,1,2\r\n", "SENSOR", deadline);
    if (err == ESP_OK) err = request("AT+SAMPLE=1\r\n", "SAMPLE", deadline);
    cJSON *frame = NULL;
    if (err == ESP_OK) err = wait_for("SAMPLE", SSCMA_TYPE_EVENT, deadline, &frame);
    if (err == ESP_OK) err = extract_image(frame, jpeg_base64);
    cJSON_Delete(frame);
    sscma_rx_free(&s_rx);
    return err;
}

bool grove_camera_capture(char **jpeg_base64, const char **error)
{
    if (!jpeg_base64 || !error) return false;
    *jpeg_base64 = NULL;
    *error = NULL;
    if (!take_camera(COMMAND_WAIT_MS)) {
        *error = "camera busy";
        return false;
    }
    int64_t started = esp_timer_get_time();
    int64_t deadline = started + CAPTURE_MS * 1000LL;
    esp_err_t err = prepare();
    if (err == ESP_OK) {
        err = capture_once(deadline, jpeg_base64);
        if (err == ESP_ERR_INVALID_RESPONSE && deadline - esp_timer_get_time() >= 4000000) {
            /* Discard the bad frame and request a new one within the same deadline. */
            ESP_LOGW(TAG, "invalid image response; retrying a new capture");
            err = capture_once(deadline, jpeg_base64);
        }
    }
    bool ok = err == ESP_OK;
    if (ok) {
        ESP_LOGI(TAG, "captured a 640x480 JPEG (%u base64 bytes) in %lld ms",
                 (unsigned)strlen(*jpeg_base64), (esp_timer_get_time() - started) / 1000);
    } else {
        *error = err == ESP_ERR_TIMEOUT ? "Grove camera timed out; check its USB power and I2C wiring"
                 : err == ESP_ERR_NO_MEM ? "camera memory allocation failed"
                 : err == ESP_ERR_INVALID_RESPONSE ? "Grove camera returned an invalid JPEG; no current image is available"
                                 : "Grove camera unavailable; check its USB power, SDA and SCL";
        ESP_LOGW(TAG, "capture failed: %s (%s)", *error, esp_err_to_name(err));
    }
    atomic_store(&s_busy, false);
    return ok;
}

/* ---- On-board inference: AT+INVOKE runs the model flashed on the Grove. */

/* SenseCraft AI stores the model description with AT+INFO, normally as
 * Base64 JSON such as {"name": ..., "classes": [...]}; plain JSON and a
 * quoted string are accepted too. Labels are optional: NULL on any failure. */
static cJSON *model_info(int64_t deadline)
{
    cJSON *reply = NULL;
    if (request_reply("AT+INFO?\r\n", "INFO", deadline, &reply) != ESP_OK) {
        cJSON_Delete(reply);
        return NULL;
    }
    const cJSON *data = cJSON_GetObjectItemCaseSensitive(reply, "data");
    const char *text = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(data, "info"));
    size_t len = text ? strlen(text) : 0;
    if (len >= 2 && text[0] == '"' && text[len - 1] == '"') { text++; len -= 2; }
    cJSON *info = len ? cJSON_ParseWithLength(text, len) : NULL;
    if (!cJSON_IsObject(info) && len && len % 4 == 0 && len <= INFO_MAX) {
        cJSON_Delete(info);
        info = NULL;
        size_t capacity = len / 4 * 3 + 1, decoded = 0;
        unsigned char *plain = heap_caps_malloc(capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (plain && mbedtls_base64_decode(plain, capacity - 1, &decoded,
                                           (const unsigned char *)text, len) == 0) {
            info = cJSON_ParseWithLength((const char *)plain, decoded);
        }
        free(plain);
    }
    cJSON_Delete(reply);
    if (!cJSON_IsObject(info)) {
        cJSON_Delete(info);
        return NULL;
    }
    return info;
}

static bool numbers(const cJSON *array, int count, double *out)
{
    if (!cJSON_IsArray(array) || cJSON_GetArraySize(array) < count) return false;
    for (int i = 0; i < count; i++) {
        const cJSON *value = cJSON_GetArrayItem(array, i);
        if (!cJSON_IsNumber(value)) return false;
        out[i] = value->valuedouble;
    }
    return true;
}

/* Position as a fraction of the frame, rounded to two decimals. */
static double fraction(double value, double size)
{
    double f = value / size;
    f = f < 0 ? 0 : f > 1 ? 1 : f;
    return (int)(f * 100 + 0.5) / 100.0;
}

/* A label, a 0-100 score and optional positions; NULL once `list` is full. */
static cJSON *add_item(cJSON *list, const cJSON *classes, double score, double target)
{
    if (cJSON_GetArraySize(list) >= DETECT_MAX_ITEMS) return NULL;
    cJSON *item = cJSON_CreateObject();
    if (!item) return NULL;
    int index = target >= 0 && target < 100000 ? (int)target : -1;
    const char *label = cJSON_GetStringValue(cJSON_GetArrayItem(classes, index));
    char fallback[24];
    if (!label || !*label) {
        snprintf(fallback, sizeof(fallback), "class %d", index);
        label = fallback;
    }
    cJSON_AddStringToObject(item, "label", label);
    cJSON_AddNumberToObject(item, "score", score < 0 ? 0 : score > 100 ? 100 : (int)score);
    cJSON_AddItemToArray(list, item);
    return item;
}

static void add_position(cJSON *item, const char *key, double value, const double *frame, int axis)
{
    if (!item) return;
    if (frame) cJSON_AddNumberToObject(item, key, fraction(value, frame[axis]));
    else cJSON_AddNumberToObject(item, key, value < 0 ? 0 : value > 65535 ? 65535 : (int)value);
}

/* SSCMA results: boxes [x, y, w, h, score, target] with x, y the box centre,
 * keypoints [[box], [[x, y, score], ...]], points [x, y, score, target] and
 * classes [score, target]. Positions are pixels of the model's frame; with
 * its `resolution` [w, h] they become fractions, otherwise stay pixels. */
static esp_err_t add_results(cJSON *payload, const cJSON *data, const cJSON *classes)
{
    if (!cJSON_IsObject(data)) return ESP_ERR_INVALID_RESPONSE;
    double size[2];
    const double *frame = numbers(cJSON_GetObjectItemCaseSensitive(data, "resolution"), 2, size)
                          && size[0] > 0 && size[1] > 0 ? size : NULL;
    const cJSON *boxes = cJSON_GetObjectItemCaseSensitive(data, "boxes");
    const cJSON *keypoints = cJSON_GetObjectItemCaseSensitive(data, "keypoints");
    const cJSON *points = cJSON_GetObjectItemCaseSensitive(data, "points");
    const cJSON *scores = cJSON_GetObjectItemCaseSensitive(data, "classes");
    cJSON *total = cJSON_AddNumberToObject(payload, "count", 0);
    cJSON *units = cJSON_AddStringToObject(payload, "units", frame ? "fraction" : "pixels");
    cJSON *objects = cJSON_AddArrayToObject(payload, "objects");
    if (!total || !units || !objects) return ESP_ERR_NO_MEM;
    int count = 0;
    const cJSON *entry;
    for (int pass = 0; pass < 2; pass++) {
        const cJSON *list = pass ? keypoints : boxes;
        cJSON_ArrayForEach(entry, list) {
            double b[6];
            if (!numbers(pass ? cJSON_GetArrayItem(entry, 0) : entry, 6, b)) {
                return ESP_ERR_INVALID_RESPONSE;
            }
            count++;
            cJSON *item = add_item(objects, classes, b[4], b[5]);
            add_position(item, "x", b[0], frame, 0);
            add_position(item, "y", b[1], frame, 1);
            add_position(item, "w", b[2], frame, 0);
            add_position(item, "h", b[3], frame, 1);
        }
    }
    if (points) {
        cJSON *list = cJSON_AddArrayToObject(payload, "points");
        if (!list) return ESP_ERR_NO_MEM;
        cJSON_ArrayForEach(entry, points) {
            double p[4];
            if (!numbers(entry, 4, p)) return ESP_ERR_INVALID_RESPONSE;
            count++;
            cJSON *item = add_item(list, classes, p[2], p[3]);
            add_position(item, "x", p[0], frame, 0);
            add_position(item, "y", p[1], frame, 1);
        }
    }
    if (scores) {
        cJSON *list = cJSON_AddArrayToObject(payload, "classifications");
        if (!list) return ESP_ERR_NO_MEM;
        cJSON_ArrayForEach(entry, scores) {
            double c[2];
            if (!numbers(entry, 2, c)) return ESP_ERR_INVALID_RESPONSE;
            add_item(list, classes, c[0], c[1]);
        }
    }
    cJSON_SetNumberValue(total, count);
    double perf[3];
    if (numbers(cJSON_GetObjectItemCaseSensitive(data, "perf"), 3, perf)
        && perf[1] >= 0 && perf[1] < 1e6) {
        cJSON_AddNumberToObject(payload, "inference_ms", (int)perf[1]);
    }
    return ESP_OK;
}

static esp_err_t detect_once(int64_t deadline, bool with_info, cJSON **out)
{
    *out = NULL;
    sscma_rx_free(&s_rx);
    esp_err_t err = request("AT+BREAK\r\n", "BREAK", deadline);
    sscma_rx_free(&s_rx);
    if (err == ESP_OK) err = request("AT+SENSOR=1,1,2\r\n", "SENSOR", deadline);
    cJSON *info = err == ESP_OK && with_info ? model_info(deadline) : NULL;
    cJSON *event = NULL, *payload = NULL;
    /* One inference, results only: no image is transferred. */
    if (err == ESP_OK) {
        err = request("AT+INVOKE=1,0,1\r\n", "INVOKE", deadline);
        if (err == ESP_OK) err = wait_for("INVOKE", SSCMA_TYPE_EVENT, step_deadline(deadline), &event);
        if (err == ESP_ERR_NOT_ALLOWED) err = ESP_ERR_NOT_FOUND; /* rejected: no usable model */
    }
    if (err == ESP_OK) err = (payload = cJSON_CreateObject()) ? ESP_OK : ESP_ERR_NO_MEM;
    if (err == ESP_OK) {
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(info, "name"));
        if (name && *name) cJSON_AddStringToObject(payload, "model", name);
        err = add_results(payload, cJSON_GetObjectItemCaseSensitive(event, "data"),
                          cJSON_GetObjectItemCaseSensitive(info, "classes"));
    }
    if (err != ESP_OK) {
        cJSON_Delete(payload);
        payload = NULL;
    }
    cJSON_Delete(info);
    cJSON_Delete(event);
    sscma_rx_free(&s_rx);
    *out = payload;
    return err;
}

cJSON *grove_camera_detect(const char **error)
{
    if (!error) return NULL;
    *error = NULL;
    if (!take_camera(COMMAND_WAIT_MS)) {
        *error = "camera busy";
        return NULL;
    }
    int64_t started = esp_timer_get_time();
    int64_t deadline = started + DETECT_MS * 1000LL;
    cJSON *payload = NULL;
    bool retried = false;
    esp_err_t err = prepare();
    if (err == ESP_OK) {
        err = detect_once(deadline, true, &payload);
        /* On the BOX-3 about one run in ten lost a reply or hit an I2C error,
         * while the same commands over the Grove's USB never failed. Each
         * attempt starts with BREAK, so one more within the deadline is safe. */
        if ((err == ESP_ERR_TIMEOUT || err == ESP_FAIL || err == ESP_ERR_INVALID_RESPONSE)
            && deadline - esp_timer_get_time() >= RETRY_MIN_MS * 1000LL) {
            ESP_LOGW(TAG, "detection attempt failed (%s); retrying once", esp_err_to_name(err));
            retried = true;
            err = detect_once(deadline, true, &payload);
        }
    }
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "detection: %d result(s) in %lld ms%s",
                 (int)cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(payload, "count")),
                 (esp_timer_get_time() - started) / 1000, retried ? " after a retry" : "");
    } else {
        *error = err == ESP_ERR_TIMEOUT ? "Grove camera timed out; check its USB power and I2C wiring"
                 : err == ESP_ERR_NO_MEM ? "camera memory allocation failed"
                 : err == ESP_ERR_NOT_FOUND ? "Grove AI model did not run; flash a model to the Grove with SenseCraft AI"
                 : err == ESP_ERR_INVALID_RESPONSE ? "Grove returned an invalid detection result"
                                 : "Grove camera unavailable; check its USB power, SDA and SCL";
        ESP_LOGW(TAG, "detection failed: %s (%s)", *error, esp_err_to_name(err));
    }
    atomic_store(&s_busy, false);
    return payload;
}

esp_err_t grove_camera_presence(int *best_score)
{
    *best_score = 0;
    if (!take_camera(0)) return ESP_ERR_INVALID_STATE;
    cJSON *payload = NULL;
    esp_err_t err = prepare();
    /* No retry and no model description: the next check is seconds away. */
    if (err == ESP_OK) err = detect_once(esp_timer_get_time() + PRESENCE_MS * 1000LL, false, &payload);
    const cJSON *object;
    cJSON_ArrayForEach(object, cJSON_GetObjectItemCaseSensitive(payload, "objects")) {
        double score = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(object, "score"));
        if (score > *best_score) *best_score = (int)score;   /* NaN never is */
    }
    cJSON_Delete(payload);
    atomic_store(&s_busy, false);
    return err;
}

static void console_test(void *arg)
{
    (void)arg;
    char *image = NULL;
    const char *error = NULL;
    bool ok = grove_camera_capture(&image, &error);
    if (ok) printf("@camera {\"ok\":true,\"format\":\"jpeg-base64\",\"data_base64\":\"%s\"}\n", image);
    else printf("@camera {\"ok\":false,\"error\":\"%s\"}\n", error);
    fflush(stdout);
    free(image);
    atomic_store(&s_console_busy, false);
    vTaskDeleteWithCaps(NULL);
}

static void console_detect(void *arg)
{
    (void)arg;
    const char *error = NULL;
    cJSON *payload = grove_camera_detect(&error);
    char *json = payload ? cJSON_PrintUnformatted(payload) : NULL;
    if (json) printf("@camera_detect {\"ok\":true,\"payload\":%s}\n", json);
    else printf("@camera_detect {\"ok\":false,\"error\":\"%s\"}\n", error ? error : "out of memory");
    fflush(stdout);
    free(json);
    cJSON_Delete(payload);
    atomic_store(&s_console_busy, false);
    vTaskDeleteWithCaps(NULL);
}

bool grove_camera_console_command(const char *line)
{
    bool detect = !strcmp(line, "camera_detect");
    if (!detect && strcmp(line, "camera_test")) return false;
    const char *tag = detect ? "@camera_detect" : "@camera";
    if (atomic_exchange(&s_console_busy, true)) {
        printf("%s {\"ok\":false,\"error\":\"camera test busy\"}\n", tag);
    } else if (xTaskCreateWithCaps(detect ? console_detect : console_test, "grove_test", 8192,
                                  NULL, 4, NULL, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        atomic_store(&s_console_busy, false);
        printf("%s {\"ok\":false,\"error\":\"could not start camera test\"}\n", tag);
    }
    return true;
}
