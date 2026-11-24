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

static const char *TAG = "link.grove.camera";
static i2c_bus_handle_t s_bus;
static i2c_bus_device_handle_t s_dev;
static atomic_bool s_busy;
static atomic_bool s_console_busy;
static sscma_rx_t s_rx = { .max = RX_MAX };

static void gap(void)
{
    vTaskDelay(pdMS_TO_TICKS(2) + 1);
}

static esp_err_t prepare(void)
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

static esp_err_t wait_for(const char *name, int type, int64_t deadline, cJSON **out)
{
    *out = NULL;
    while (esp_timer_get_time() < deadline) {
        char *raw;
        while ((raw = sscma_rx_next(&s_rx))) {
            cJSON *json = cJSON_Parse(raw);
            const char *got = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(json, "name"));
            if (got && strcmp(got, name) == 0 && number_is(json, "type", type)) {
                if (!number_is(json, "code", 0)) {
                    ESP_LOGW(TAG, "%s returned an error", name);
                    cJSON_Delete(json);
                    return ESP_FAIL;
                }
                *out = json;
                return ESP_OK;
            }
            cJSON_Delete(json);
        }
        esp_err_t err = receive();
        if (err != ESP_OK) return err;
    }
    return ESP_ERR_TIMEOUT;
}

static esp_err_t request(const char *at, const char *name, int64_t deadline)
{
    if (esp_timer_get_time() >= deadline) return ESP_ERR_TIMEOUT;
    esp_err_t err = command(at);
    if (err != ESP_OK) return err;
    cJSON *reply = NULL;
    int64_t short_deadline = esp_timer_get_time() + 4000000;
    err = wait_for(name, SSCMA_TYPE_RESPONSE,
                   short_deadline < deadline ? short_deadline : deadline, &reply);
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
    if (atomic_exchange(&s_busy, true)) {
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

bool grove_camera_console_command(const char *line)
{
    if (strcmp(line, "camera_test")) return false;
    if (atomic_exchange(&s_console_busy, true)) {
        printf("@camera {\"ok\":false,\"error\":\"camera test busy\"}\n");
    } else if (xTaskCreateWithCaps(console_test, "grove_test", 8192, NULL, 4, NULL,
                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        atomic_store(&s_console_busy, false);
        printf("@camera {\"ok\":false,\"error\":\"could not start camera test\"}\n");
    }
    return true;
}
