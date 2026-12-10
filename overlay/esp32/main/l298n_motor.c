/* SPDX-License-Identifier: Apache-2.0 */
#include "l298n_motor.h"

#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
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
#define PWM_BIT 32U
#define MANUAL_BIT 64U
#if defined(CONFIG_BSP_DISPLAY_BRIGHTNESS_LEDC_CH) && (CONFIG_BSP_DISPLAY_BRIGHTNESS_LEDC_CH == 6 || CONFIG_BSP_DISPLAY_BRIGHTNESS_LEDC_CH == 7)
#error "Motor PWM channels conflict with the LCD backlight"
#endif
static const ledc_channel_t pwm_channels[] = {LEDC_CHANNEL_6, LEDC_CHANNEL_7};
static bool s_pwm_ready;
static atomic_uint s_duty[2];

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
static atomic_bool s_smooth, s_lease_required;
static atomic_uint s_goal_seq, s_goal_word, s_goal_at, s_lease_at;
static atomic_bool s_manual, s_manual_blocked;
static atomic_uint s_manual_seq, s_manual_word, s_manual_at, s_manual_direction;
static atomic_uint s_manual_epoch, s_manual_goal_epoch;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static esp_err_t set_enable(unsigned i, unsigned percent)
{
    esp_err_t err;
    if (!s_pwm_ready) err = gpio_set_level(channels[i].enable, percent != 0);
    else {
        err = ledc_set_duty(LEDC_LOW_SPEED_MODE, pwm_channels[i], percent * 1023 / 100);
        if (err == ESP_OK) err = ledc_update_duty(LEDC_LOW_SPEED_MODE, pwm_channels[i]);
    }
    if (err == ESP_OK) atomic_store(&s_duty[i], percent);
    return err;
}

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
        esp_err_t err = set_enable(i, 0);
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
        err = set_enable(i, 100);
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
        if ((word >> (i * 2)) & 3U) err = set_enable(i, 100);
    }
    if (err != ESP_OK) disable_bridge();
    return err;
}

static bool stopped_during(unsigned milliseconds)
{
    uint32_t bits = 0;
    return xTaskNotifyWait(0, UINT32_MAX, &bits, pdMS_TO_TICKS(milliseconds)) == pdTRUE;
}

static bool read_goal(unsigned *word, uint32_t *at)
{
    for (unsigned i = 0; i < 3; i++) {
        unsigned seq = atomic_load(&s_goal_seq);
        if (seq & 1) continue;
        *word = atomic_load(&s_goal_word); *at = atomic_load(&s_goal_at);
        if (seq == atomic_load(&s_goal_seq)) return true;
    }
    return false;
}

static unsigned approach_duty(unsigned current, unsigned target, unsigned step)
{
    return current < target ? (target - current > step ? current + step : target)
         : (current - target > step ? current - step : target);
}

typedef struct {
    unsigned direction;
    uint32_t last_ramp, blank_at, boost_at[2];
    bool blanking, boosting[2];
} manual_control_t;

static bool manual_tick(manual_control_t *control)
{
    uint32_t now = now_ms(), at = 0;
    unsigned word = 0, epoch = 0;
    bool valid = false;
    for (unsigned i = 0; i < 3; i++) {
        unsigned seq = atomic_load(&s_manual_seq);
        if (seq & 1) continue;
        word = atomic_load(&s_manual_word); at = atomic_load(&s_manual_at);
        epoch = atomic_load(&s_manual_goal_epoch);
        if (seq == atomic_load(&s_manual_seq)) { valid = true; break; }
    }
    // An explicit zero command already acknowledged its stop. Do not turn
    // that normal release into a timeout latch merely because STOP invalidated
    // the old goal's epoch. USB STOP still keeps its own latch set.
    if (atomic_load(&s_cancelled)) goto stop;
    if (!valid || epoch != atomic_load(&s_manual_epoch) || (uint32_t)(now - at) > L298N_REMOTE_FRESH_MS) {
        atomic_store(&s_manual_blocked, true);
        atomic_store(&s_cancelled, true);
    }
    if (atomic_load(&s_cancelled)) goto stop;
    unsigned wanted = word & 15U;
    uint32_t elapsed = now - control->last_ramp;
    if (elapsed > 100) elapsed = 100;
    unsigned step = elapsed / 10;
    if (step) control->last_ramp = now;

    if (wanted != control->direction) {
        // Finish decelerating both sides before touching any direction pin.
        control->boosting[0] = control->boosting[1] = false;
        if (l298n_motor_duty(0) || l298n_motor_duty(1)) {
            if (!step) return true;
            for (unsigned i = 0; i < CHANNEL_COUNT; i++)
                if (set_enable(i, approach_duty(l298n_motor_duty(i), 0, step)) != ESP_OK) goto fault;
            if (l298n_motor_duty(0) || l298n_motor_duty(1)) return true;
        }
        if (!control->blanking) {
            if (disable_bridge() != ESP_OK) goto fault;
            control->direction = 0; atomic_store(&s_manual_direction, 0);
            control->blanking = true; control->blank_at = now;
            return true;
        }
        if ((uint32_t)(now - control->blank_at) < 20) return true;
        for (unsigned i = 0; i < CHANNEL_COUNT; i++) {
            unsigned direction = (wanted >> (i * 2)) & 3U;
            bool forward = (direction == 1) != channels[i].inverted;
            if (gpio_set_level(channels[i].first, direction && forward) != ESP_OK ||
                gpio_set_level(channels[i].second, direction && !forward) != ESP_OK) goto fault;
        }
        control->direction = wanted; atomic_store(&s_manual_direction, wanted);
        control->blanking = false; control->last_ramp = now;
        return true;
    }
    if (!step) return true;
    unsigned target = word >> 4;
    for (unsigned i = 0; i < CHANNEL_COUNT; i++) {
        bool moving = ((wanted >> (i * 2)) & 3U) != 0;
        unsigned current = l298n_motor_duty(i), duty = 0;
        if (moving) {
            if (!current && !control->boosting[i]) { control->boosting[i] = true; control->boost_at[i] = now; }
            if (control->boosting[i] && (uint32_t)(now - control->boost_at[i]) >= L298N_FOLLOW_START_MS)
                control->boosting[i] = false;
            duty = control->boosting[i] ? 100 : approach_duty(current, target, step);
        }
        if (set_enable(i, duty) != ESP_OK) goto fault;
    }
    return true;
fault:
    atomic_store(&s_manual_blocked, true);
    atomic_store(&s_cancelled, true);
stop:
    atomic_fetch_add(&s_manual_epoch, 1); // Invalidate a producer racing this stop.
    if (disable_bridge() != ESP_OK) atomic_store(&s_manual_blocked, true);
    atomic_store(&s_manual_direction, 0);
    memset(control, 0, sizeof(*control));
    return false;
}

/* This loop never calls camera, I2C, HTTP, NVS or logging. PWM continues
 * while the sensor task is blocked, but its freshness/lease clocks do not. */
static void smooth_tick(bool *directions_set, uint32_t *last_ramp)
{
    // Owned only by the motor worker. Refreshing a camera goal must never
    // restart or extend a wheel's startup boost.
    static bool boosting[2];
    static uint32_t boost_at[2];
    uint32_t now = now_ms(), at = 0;
    unsigned goal = 0;
    bool lease_lost = atomic_load(&s_lease_required) && (uint32_t)(now - atomic_load(&s_lease_at)) > 1500;
    if (lease_lost) atomic_store(&s_cancelled, true);
    bool valid = read_goal(&goal, &at) && (uint32_t)(now - at) <= L298N_FOLLOW_FRESH_MS;
    if (!valid || !goal || atomic_load(&s_cancelled)) {
        if (*directions_set || l298n_motor_duty(0) || l298n_motor_duty(1)) {
            if (disable_bridge() != ESP_OK) atomic_store(&s_cancelled, true);
        }
        *directions_set = false; *last_ramp = now;
        boosting[0] = boosting[1] = false;
        return; // Stop conditions bypass the acceleration ramp.
    }
    if (!*directions_set) {
        esp_err_t err = disable_bridge();
        for (unsigned i = 0; i < CHANNEL_COUNT && err == ESP_OK; i++) {
            err = gpio_set_level(channels[i].first, !channels[i].inverted);
            if (err == ESP_OK) err = gpio_set_level(channels[i].second, channels[i].inverted);
        }
        if (err != ESP_OK) { disable_bridge(); atomic_store(&s_cancelled, true); return; }
        *directions_set = true;
        *last_ramp = now;
        return; // Start at zero; the first acceleration step is on the next tick.
    }
    uint32_t elapsed = now - *last_ramp;
    if (elapsed < 10) return;
    if (elapsed > 100) elapsed = 100; // A scheduler pause must not cause a large speed jump.
    unsigned step = elapsed / 10; // At most 100 percentage points per second.
    *last_ramp = now;
    for (unsigned i = 0; i < CHANNEL_COUNT; i++) {
        unsigned target = (goal >> (i * 7)) & 127;
        unsigned current = l298n_motor_duty(i), duty;
        if (!target) {
            boosting[i] = false;
            duty = 0;
        } else {
            if (!current && !boosting[i]) { boosting[i] = true; boost_at[i] = now; }
            if (boosting[i] && (uint32_t)(now - boost_at[i]) >= L298N_FOLLOW_START_MS)
                boosting[i] = false;
            duty = boosting[i] ? 100 : approach_duty(current, target, step);
        }
        if (set_enable(i, duty) != ESP_OK) {
            disable_bridge(); atomic_store(&s_cancelled, true); break;
        }
    }
}

static void motor_worker(void *unused)
{
    (void)unused;
    bool directions_set = false;
    uint32_t last_ramp = now_ms();
    manual_control_t manual = {0};
    for (;;) {
        uint32_t bits = 0;
        bool watching = atomic_load(&s_manual) ||
            (atomic_load(&s_follow) && atomic_load(&s_smooth) && !atomic_load(&s_cancelled));
        xTaskNotifyWait(0, UINT32_MAX, &bits, watching ? pdMS_TO_TICKS(20) : portMAX_DELAY);
        if (atomic_load(&s_manual)) {
            if (bits & STOP_BIT) atomic_store(&s_cancelled, true);
            if (!manual_tick(&manual)) {
                atomic_store(&s_manual, false);
                atomic_store(&s_busy, false);
            }
            continue;
        }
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
            if (bits & STOP_BIT) atomic_store(&s_cancelled, true);
            if (atomic_load(&s_smooth)) {
                smooth_tick(&directions_set, &last_ramp);
                if (bits & RELEASE_BIT) {
                    disable_bridge(); directions_set = false;
                    atomic_store(&s_smooth, false);
                    atomic_store(&s_follow, false);
                    atomic_store(&s_busy, false);
                }
                continue;
            }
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
                directions_set = false;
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
    const ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = LEDC_TIMER_2, .freq_hz = L298N_PWM_HZ, .clk_cfg = LEDC_AUTO_CLK,
    };
    err = ledc_timer_config(&timer);
    for (unsigned i = 0; i < CHANNEL_COUNT && err == ESP_OK; i++) {
        const ledc_channel_config_t pwm = {
            .gpio_num = channels[i].enable, .speed_mode = LEDC_LOW_SPEED_MODE,
            .channel = pwm_channels[i], .intr_type = LEDC_INTR_DISABLE,
            .timer_sel = LEDC_TIMER_2, .duty = 0, .hpoint = 0,
        };
        err = ledc_channel_config(&pwm);
    }
    if (err != ESP_OK) { disable_bridge(); return err; }
    s_pwm_ready = true;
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
    atomic_fetch_add(&s_manual_epoch, 1);
    if (atomic_load(&s_manual)) atomic_store(&s_manual_blocked, true);
    atomic_store(&s_cancelled, true);
    return xTaskNotify(s_task, STOP_BIT, eSetBits) == pdPASS ? ESP_OK : ESP_FAIL;
}

bool l298n_motor_busy(void) { return atomic_load(&s_busy); }

int l298n_motor_remote_duty(unsigned channel)
{
    if (channel >= CHANNEL_COUNT || !atomic_load(&s_manual)) return 0;
    unsigned direction = (atomic_load(&s_manual_direction) >> (channel * 2)) & 3U;
    int duty = (int)l298n_motor_duty(channel);
    return direction == 1 ? duty : direction == 2 ? -duty : 0;
}

esp_err_t l298n_motor_remote_drive(int a, int b, unsigned speed)
{
    unsigned epoch = atomic_load(&s_manual_epoch);
    if (a < -1 || a > 1 || b < -1 || b > 1 || speed < 20 || speed > 100)
        return ESP_ERR_INVALID_ARG;
    if (!atomic_load(&s_ready) || CHANNEL_COUNT != 2) return ESP_ERR_INVALID_STATE;
    if (!a && !b) {
        esp_err_t err = l298n_motor_test_stop();
        atomic_store(&s_manual_blocked, false);
        return err;
    }
    if (atomic_load(&s_manual_blocked)) return ESP_ERR_INVALID_STATE;
    if (atomic_exchange(&s_busy, true)) {
        if (!atomic_load(&s_manual) || atomic_load(&s_cancelled)) return ESP_ERR_INVALID_STATE;
        // A command delayed past expiry cannot revive a previous held button.
        if ((uint32_t)(now_ms() - atomic_load(&s_manual_at)) > L298N_REMOTE_FRESH_MS) {
            atomic_store(&s_manual_blocked, true);
            l298n_motor_test_stop();
            return ESP_ERR_INVALID_STATE;
        }
    } else atomic_store(&s_cancelled, false);
    unsigned duty = 65 + (speed - 20) * 35 / 80;
    unsigned word = (duty << 4) | (a > 0 ? 1U : a < 0 ? 2U : 0) | (b > 0 ? 4U : b < 0 ? 8U : 0);
    atomic_fetch_add(&s_manual_seq, 1);
    atomic_store(&s_manual_word, word); atomic_store(&s_manual_at, now_ms());
    atomic_store(&s_manual_goal_epoch, epoch);
    atomic_fetch_add(&s_manual_seq, 1);
    atomic_store(&s_manual, true);
    if (xTaskNotify(s_task, MANUAL_BIT, eSetBits) != pdPASS) {
        atomic_store(&s_cancelled, true); atomic_store(&s_manual_blocked, true);
        return ESP_FAIL;
    }
    return ESP_OK;
}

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
    atomic_store(&s_smooth, false);
    atomic_store(&s_goal_word, 0);
    atomic_store(&s_lease_required, false);
    atomic_store(&s_follow, true);
    return ESP_OK;
}

bool l298n_motor_follow_active(void) { return atomic_load(&s_follow) && !atomic_load(&s_cancelled); }
bool l298n_motor_follow_pulsing(void) { return atomic_load(&s_pulsing); }
unsigned l298n_motor_duty(unsigned channel) { return channel < CHANNEL_COUNT ? atomic_load(&s_duty[channel]) : 0; }
void l298n_motor_follow_require_lease(bool required) {
    atomic_store(&s_lease_at, now_ms()); atomic_store(&s_lease_required, required);
}
void l298n_motor_follow_heartbeat(void) { atomic_store(&s_lease_at, now_ms()); }
bool l298n_motor_follow_stale(void) {
    return atomic_load(&s_smooth) && atomic_load(&s_goal_word) &&
        (uint32_t)(now_ms() - atomic_load(&s_goal_at)) > L298N_FOLLOW_FRESH_MS;
}
esp_err_t l298n_motor_follow_drive(unsigned a, unsigned b)
{
    if (a > L298N_FOLLOW_MAX_DUTY || b > L298N_FOLLOW_MAX_DUTY) return ESP_ERR_INVALID_ARG;
    if (!l298n_motor_follow_active()) return ESP_ERR_INVALID_STATE;
    atomic_fetch_add(&s_goal_seq, 1);
    atomic_store(&s_goal_word, a | (b << 7));
    atomic_store(&s_goal_at, now_ms());
    atomic_fetch_add(&s_goal_seq, 1);
    atomic_store(&s_smooth, true);
    if (xTaskNotify(s_task, PWM_BIT, eSetBits) != pdPASS) {
        atomic_store(&s_cancelled, true); return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t l298n_motor_follow_pulse(bool a, bool b)
{
    if (!l298n_motor_follow_active() || atomic_load(&s_smooth) || (!a && !b) || atomic_exchange(&s_pulsing, true)) return ESP_ERR_INVALID_STATE;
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
               ",\"pwm_hz\":%u,\"pwm_a\":%u,\"pwm_b\":%u}\n",
               atomic_load(&s_ready) ? "true" : "false", l298n_motor_busy() ? "true" : "false",
               (unsigned)CHANNEL_COUNT, IN1, IN2, ENA
#if CONFIG_HOMEHUB_BOX3_L298N_CHANNEL_B
               , IN3, IN4, ENB, B_INVERTED ? "true" : "false"
#endif
               , L298N_PWM_HZ, l298n_motor_duty(0), l298n_motor_duty(1)
        );
    } else {
        printf("@motor {\"ok\":false,\"error\":\"motor unavailable, busy, or task notification failed\"}\n");
    }
    return true;
}
