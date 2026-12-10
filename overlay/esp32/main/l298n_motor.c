/* SPDX-License-Identifier: Apache-2.0 */
#include "l298n_motor.h"

#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "sdkconfig.h"

#define IN1 CONFIG_HOMEHUB_BOX3_L298N_IN1_GPIO
#define IN2 CONFIG_HOMEHUB_BOX3_L298N_IN2_GPIO
#define ENA CONFIG_HOMEHUB_BOX3_L298N_ENA_GPIO
#if CONFIG_HOMEHUB_BOX3_L298N_CHANNEL_B
#define IN3 CONFIG_HOMEHUB_BOX3_L298N_IN3_GPIO
#define IN4 CONFIG_HOMEHUB_BOX3_L298N_IN4_GPIO
#define ENB CONFIG_HOMEHUB_BOX3_L298N_ENB_GPIO
#if CONFIG_HOMEHUB_BOX3_L298N_INVERT_B
#define B_INVERTED true
#else
#define B_INVERTED false
#endif
#endif
#define START_BIT 1U
#define STOP_BIT 2U
#define PULSE_BIT 4U
#define RELEASE_BIT 8U
#define REMOTE_BIT 16U

typedef struct { int first, second, enable; bool inverted; } motor_channel_t;
static const motor_channel_t channels[] = {
    {IN1, IN2, ENA, false},
#if CONFIG_HOMEHUB_BOX3_L298N_CHANNEL_B
    {IN3, IN4, ENB, B_INVERTED},
#endif
};
#define CHANNEL_COUNT (sizeof(channels) / sizeof(channels[0]))

static const char *TAG = "link.l298n";
static TaskHandle_t s_task;
static atomic_bool s_ready, s_busy;
static atomic_bool s_follow, s_cancelled, s_pulsing;
static atomic_uint s_mask;
static atomic_uint s_remote_word;
static atomic_bool s_remote;

static bool available_pin(int pin)
{
    // Free PMOD2 pins and PMOD1 IO1. Do not enable the dock SD interface.
    return pin == 9 || pin == 10 || pin == 11 || pin == 12 || pin == 14 || pin == 42;
}

static esp_err_t disable_bridge(void)
{
    // Disable every bridge before touching any direction input. Attempt all
    // writes even after a failure; low enables give a free-running/coast stop.
    esp_err_t result = ESP_OK;
    for (unsigned i = 0; i < CHANNEL_COUNT; i++) {
        esp_err_t err = gpio_set_level(channels[i].enable, 0);
        if (result == ESP_OK) result = err;
    }
    for (unsigned i = 0; i < CHANNEL_COUNT; i++) {
        esp_err_t first = gpio_set_level(channels[i].first, 0);
        esp_err_t second = gpio_set_level(channels[i].second, 0);
        if (result == ESP_OK) result = first != ESP_OK ? first : second;
    }
    return result;
}

static esp_err_t drive_mask(bool forward, unsigned mask)
{
    esp_err_t err = disable_bridge();
    for (unsigned i = 0; i < CHANNEL_COUNT && err == ESP_OK; i++) {
        if (!(mask & (1U << i))) continue;
        bool direction = forward != channels[i].inverted;
        err = gpio_set_level(channels[i].first, direction ? 1 : 0);
        if (err == ESP_OK) err = gpio_set_level(channels[i].second, direction ? 0 : 1);
    }
    for (unsigned i = 0; i < CHANNEL_COUNT && err == ESP_OK; i++) {
        if (!(mask & (1U << i))) continue;
        err = gpio_set_level(channels[i].enable, 1);
    }
    if (err != ESP_OK) disable_bridge();
    return err;
}

static esp_err_t drive(bool forward) { return drive_mask(forward, (1U << CHANNEL_COUNT) - 1); }

static esp_err_t drive_remote(unsigned word)
{
    esp_err_t err = disable_bridge();
    for (unsigned i = 0; i < CHANNEL_COUNT && err == ESP_OK; i++) {
        unsigned direction = (word >> (i * 2)) & 3U;
        if (!direction) continue;
        bool forward = (direction == 1) != channels[i].inverted;
        err = gpio_set_level(channels[i].first, forward ? 1 : 0);
        if (err == ESP_OK) err = gpio_set_level(channels[i].second, forward ? 0 : 1);
    }
    for (unsigned i = 0; i < CHANNEL_COUNT && err == ESP_OK; i++) {
        if ((word >> (i * 2)) & 3U) err = gpio_set_level(channels[i].enable, 1);
    }
    if (err != ESP_OK) disable_bridge();
    return err;
}

static bool stopped_during(unsigned milliseconds)
{
    uint32_t bits = 0;
    return xTaskNotifyWait(0, UINT32_MAX, &bits, pdMS_TO_TICKS(milliseconds)) == pdTRUE;
}

static void motor_worker(void *unused)
{
    (void)unused;
    for (;;) {
        uint32_t bits = 0;
        xTaskNotifyWait(0, UINT32_MAX, &bits, portMAX_DELAY);
        if (bits & REMOTE_BIT) {
            unsigned word = atomic_load(&s_remote_word);
            // Each request finishes before another can reserve the motors.
            // Keep both sides off before any forward/reverse transition.
            bool cancelled = (bits & STOP_BIT) || atomic_load(&s_cancelled);
            if (!cancelled) cancelled = stopped_during(20);
            if (!cancelled && !atomic_load(&s_cancelled) && drive_remote(word) == ESP_OK)
                stopped_during(word >> 4);
            disable_bridge();
            atomic_store(&s_remote, false);
            atomic_store(&s_busy, false);
            continue;
        }
        if (atomic_load(&s_follow)) {
            esp_err_t err = ESP_OK;
            if ((bits & PULSE_BIT) && !(bits & (STOP_BIT | RELEASE_BIT)) && !atomic_load(&s_cancelled)) {
                err = drive_mask(true, atomic_load(&s_mask));
                if (err == ESP_OK) {
                    uint32_t during = 0;
                    xTaskNotifyWait(0, UINT32_MAX, &during, pdMS_TO_TICKS(60));
                    bits |= during;
                }
            }
            esp_err_t off = disable_bridge();
            if (err != ESP_OK || off != ESP_OK) atomic_store(&s_cancelled, true);
            atomic_store(&s_pulsing, false);
            if (bits & RELEASE_BIT) {
                atomic_store(&s_follow, false);
                atomic_store(&s_busy, false);
            }
            continue;
        }
        if (!(bits & START_BIT)) continue;
        bool cancelled = (bits & STOP_BIT) != 0;
        esp_err_t err = ESP_OK;
        if (!cancelled) {
            err = drive(true);
            if (err == ESP_OK) cancelled = stopped_during(1000);
        }
        esp_err_t off = disable_bridge();
        if (err == ESP_OK) err = off;
        if (err == ESP_OK && !cancelled) cancelled = stopped_during(100);
        if (err == ESP_OK && !cancelled) {
            err = drive(false);
            if (err == ESP_OK) cancelled = stopped_during(1000);
        }
        off = disable_bridge();
        if (err == ESP_OK) err = off;
        // No logging while the bridge is energized: a slow USB reader must
        // not extend the commanded one-second movement interval.
        if (err == ESP_OK) {
            printf("@motor {\"ok\":true,\"state\":\"%s\"}\n", cancelled ? "cancelled" : "stopped");
        } else {
            printf("@motor {\"ok\":false,\"error\":\"GPIO operation failed\"}\n");
        }
        atomic_store(&s_busy, false);
    }
}

esp_err_t l298n_motor_init(void)
{
    if (atomic_load(&s_ready)) return ESP_OK;
    uint64_t pins = 0;
    for (unsigned i = 0; i < CHANNEL_COUNT; i++) {
        const int signals[] = {channels[i].first, channels[i].second, channels[i].enable};
        for (unsigned j = 0; j < 3; j++) {
            if (!available_pin(signals[j]) || (pins & (1ULL << signals[j]))) return ESP_ERR_INVALID_ARG;
            pins |= 1ULL << signals[j];
        }
    }
    esp_err_t err = disable_bridge();
    const gpio_config_t config = {
        .pin_bit_mask = pins,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    if (err == ESP_OK) err = gpio_config(&config);
    if (err == ESP_OK) err = disable_bridge();
    if (err != ESP_OK) { disable_bridge(); return err; }
    if (xTaskCreateWithCaps(motor_worker, "l298n_test", 4096, NULL, 4, &s_task,
                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        disable_bridge();
        return ESP_ERR_NO_MEM;
    }
    atomic_store(&s_ready, true);
    ESP_LOGI(TAG, "ready, %u channel(s) disabled; >motor_test runs one cycle", (unsigned)CHANNEL_COUNT);
    return ESP_OK;
}

esp_err_t l298n_motor_test_start(void)
{
    if (!atomic_load(&s_ready) || atomic_exchange(&s_busy, true)) return ESP_ERR_INVALID_STATE;
    if (xTaskNotify(s_task, START_BIT, eSetBits) != pdPASS) {
        atomic_store(&s_busy, false);
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t l298n_motor_test_stop(void)
{
    if (!atomic_load(&s_ready)) return ESP_ERR_INVALID_STATE;
    if (!atomic_load(&s_busy)) return ESP_OK;
    atomic_store(&s_cancelled, true);
    return xTaskNotify(s_task, STOP_BIT, eSetBits) == pdPASS ? ESP_OK : ESP_FAIL;
}

bool l298n_motor_busy(void) { return atomic_load(&s_busy); }

esp_err_t l298n_motor_remote_pulse(int a, int b, unsigned milliseconds)
{
    if (a < -1 || a > 1 || b < -1 || b > 1 || milliseconds < 1 || milliseconds > 60)
        return ESP_ERR_INVALID_ARG;
    if (!a && !b) return l298n_motor_test_stop();
    if (CHANNEL_COUNT != 2 || !atomic_load(&s_ready))
        return ESP_ERR_INVALID_STATE;
    // Touch/gamepad changes can arrive before the current short pulse ends.
    // Accept a manual refresh without queueing another movement. The app
    // repeats its current input; STOP always interrupts the current pulse.
    if (atomic_exchange(&s_busy, true))
        return atomic_load(&s_remote) ? ESP_OK : ESP_ERR_INVALID_STATE;
    atomic_store(&s_remote, true);
    atomic_store(&s_cancelled, false);
    atomic_store(&s_remote_word, (milliseconds << 4) | (a > 0 ? 1U : a < 0 ? 2U : 0)
                                | (b > 0 ? 4U : b < 0 ? 8U : 0));
    if (xTaskNotify(s_task, REMOTE_BIT, eSetBits) != pdPASS) {
        atomic_store(&s_remote, false);
        atomic_store(&s_busy, false);
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t l298n_motor_follow_begin(void)
{
    if (CHANNEL_COUNT != 2 || !atomic_load(&s_ready) || atomic_exchange(&s_busy, true)) return ESP_ERR_INVALID_STATE;
    atomic_store(&s_cancelled, false);
    atomic_store(&s_follow, true);
    return ESP_OK;
}

bool l298n_motor_follow_active(void) { return atomic_load(&s_follow) && !atomic_load(&s_cancelled); }
bool l298n_motor_follow_pulsing(void) { return atomic_load(&s_pulsing); }

esp_err_t l298n_motor_follow_pulse(bool a, bool b)
{
    if (!l298n_motor_follow_active() || (!a && !b) || atomic_exchange(&s_pulsing, true)) return ESP_ERR_INVALID_STATE;
    atomic_store(&s_mask, (a ? 1U : 0) | (b ? 2U : 0));
    if (xTaskNotify(s_task, PULSE_BIT, eSetBits) != pdPASS) {
        atomic_store(&s_pulsing, false);
        atomic_store(&s_cancelled, true);
        return ESP_FAIL;
    }
    return ESP_OK;
}

void l298n_motor_follow_end(void)
{
    if (atomic_load(&s_follow)) {
        atomic_store(&s_cancelled, true);
        xTaskNotify(s_task, RELEASE_BIT | STOP_BIT, eSetBits);
    }
}

void l298n_motor_start(void)
{
    esp_err_t err = l298n_motor_init();
#if CONFIG_HOMEHUB_BOX3_L298N_TEST_ON_BOOT
    if (err == ESP_OK) err = l298n_motor_test_start();
#endif
    if (err != ESP_OK) ESP_LOGE(TAG, "initialization/test start failed (%d)", (int)err);
}

bool l298n_motor_console_command(const char *line)
{
    esp_err_t err = ESP_OK;
    if (!strcmp(line, "motor_test")) err = l298n_motor_test_start();
    else if (!strcmp(line, "motor_stop")) err = l298n_motor_test_stop();
    else if (strcmp(line, "motor")) return false;
    if (err == ESP_OK) {
        printf("@motor {\"ok\":true,\"ready\":%s,\"busy\":%s,\"channels\":%u,\"in1\":%d,\"in2\":%d,\"ena\":%d"
#if CONFIG_HOMEHUB_BOX3_L298N_CHANNEL_B
               ",\"in3\":%d,\"in4\":%d,\"enb\":%d,\"invert_b\":%s"
#endif
               "}\n",
               atomic_load(&s_ready) ? "true" : "false", l298n_motor_busy() ? "true" : "false",
               (unsigned)CHANNEL_COUNT, IN1, IN2, ENA
#if CONFIG_HOMEHUB_BOX3_L298N_CHANNEL_B
               , IN3, IN4, ENB, B_INVERTED ? "true" : "false"
#endif
        );
    } else {
        printf("@motor {\"ok\":false,\"error\":\"motor unavailable, busy, or task notification failed\"}\n");
    }
    return true;
}
