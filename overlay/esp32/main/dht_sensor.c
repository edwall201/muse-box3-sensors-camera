/* SPDX-License-Identifier: Apache-2.0 */
/* BOX-3 pin reference: espressif/esp-bsp, bsp/esp-box-3/include/bsp/esp-box-3.h:
 * BSP_PMOD2_IO1 = GPIO13. This is not used by the Muse display/audio/USB.
 * Protocol and checksum are handled by esp-idf-lib/dht 1.2.0 (BSD-3-Clause).
 * Wire VCC to 3V3, GND to GND, DATA to GPIO13, with DATA pulled up to 3V3.
 */
#include "dht_sensor.h"
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include "dht.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// ---- Cached readings (host-tested) -----------------------------------------
#define DHT_STALE_US (30LL * 1000000)

typedef struct {
    bool valid;
    float temperature;
    float humidity;
    int64_t at_us;
} dht_sample_t;

static bool dht_sample_valid(float temperature, float humidity)
{
    return isfinite(temperature) && isfinite(humidity)
           && temperature >= -40.0f && temperature <= 125.0f
           && humidity >= 0.0f && humidity <= 100.0f;
}

static cJSON *dht_readings_result(const dht_sample_t *sample, int64_t now_us)
{
    cJSON *result = cJSON_CreateObject();
    if (!result) return NULL;
    int64_t age_us = now_us - sample->at_us;
    if (!sample->valid || age_us < 0 || age_us > DHT_STALE_US
        || !dht_sample_valid(sample->temperature, sample->humidity)) {
        cJSON_AddBoolToObject(result, "ok", false);
        cJSON *error = cJSON_AddObjectToObject(result, "error");
        cJSON_AddStringToObject(error, "code", "no_readings");
        cJSON_AddStringToObject(error, "message",
            "No recent DHT11 readings. Check 3V3, GND, DATA on GPIO13, "
            "and a DATA pull-up to 3V3; wait at least 5 seconds after connecting.");
        return result;
    }
    cJSON_AddBoolToObject(result, "ok", true);
    cJSON *payload = cJSON_AddObjectToObject(result, "payload");
    const char *names[] = {"temperature", "humidity"};
    const char *units[] = {"celsius", "percent_rh"};
    const float values[] = {sample->temperature, sample->humidity};
    for (int i = 0; i < 2; i++) {
        cJSON *reading = cJSON_AddObjectToObject(payload, names[i]);
        cJSON_AddNumberToObject(reading, "value", roundf(values[i] * 10.0f) / 10.0f);
        cJSON_AddStringToObject(reading, "unit", units[i]);
        cJSON_AddNumberToObject(reading, "age_s", (double)(age_us / 1000000));
    }
    return result;
}

// ---- Background driver -----------------------------------------------------
#define DHT_GPIO GPIO_NUM_13
#define DHT_POLL_MS 5000
static const char *TAG = "link.dht";
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static dht_sample_t s_sample;
static bool s_started;

static void dht_task(void *arg)
{
    (void)arg;
    bool failing = false;
    bool have_reading = false;
    /* Let the sensor finish its power-on interval. */
    vTaskDelay(pdMS_TO_TICKS(2000));
    for (;;) {
        float humidity = NAN, temperature = NAN;
        esp_err_t err = dht_read_float_data(DHT_TYPE_DHT11, DHT_GPIO,
                                            &humidity, &temperature);
        if (err == ESP_OK && dht_sample_valid(temperature, humidity)) {
            dht_sample_t sample = {true, temperature, humidity, esp_timer_get_time()};
            taskENTER_CRITICAL(&s_lock);
            s_sample = sample;
            taskEXIT_CRITICAL(&s_lock);
            if (!have_reading || failing) {
                ESP_LOGI(TAG, "DHT11 readings: %.1f C, %.1f %%RH", temperature, humidity);
            }
            have_reading = true;
            failing = false;
        } else if (!failing) {
            ESP_LOGW(TAG, "DHT11 unavailable on GPIO13 (%s); check wiring; retrying every 5s",
                     err == ESP_OK ? "invalid reading" : esp_err_to_name(err));
            failing = true;
        }
        vTaskDelay(pdMS_TO_TICKS(DHT_POLL_MS));
    }
}

void dht_sensor_init(void)
{
    if (s_started) return;
    const gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << DHT_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    esp_err_t err = gpio_config(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "DHT11 GPIO setup failed: %s", esp_err_to_name(err));
        return;
    }
    if (xTaskCreate(dht_task, "dht_sensor", 3072, NULL, 1, NULL) != pdPASS) {
        ESP_LOGE(TAG, "DHT11 polling task could not start");
        return;
    }
    s_started = true;
    ESP_LOGI(TAG, "DHT11 enabled: DATA GPIO13 (PMOD2 IO1), VCC 3V3; sensors.read ready");
}

cJSON *dht_sensor_command(void)
{
    dht_sample_t snapshot;
    taskENTER_CRITICAL(&s_lock);
    snapshot = s_sample;
    taskEXIT_CRITICAL(&s_lock);
    return dht_readings_result(&snapshot, esp_timer_get_time());
}
