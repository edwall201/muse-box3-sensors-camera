/* SPDX-License-Identifier: Apache-2.0 */
/* Pin source: espressif/esp-bsp bsp/esp-box-3/include/bsp/esp-box-3.h:
 * PMOD1 IO8 = GPIO41, also the optional dock I2C SDA. The BOX-3 Muse
 * profile does not enable that dock bus. Do not share it with dock I2C.
 */
#include "call_button.h"
#include <stdbool.h>
#include <stdint.h>
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"
#include "muse_input.h"
#include "muse_menu.h"

// ---- Debounce (host-tested) -------------------------------------------------
#define CALL_DEBOUNCE_MS 40
typedef struct {
    bool initialized;
    bool raw;
    bool stable;
    bool armed;
    int64_t changed_ms;
} call_button_state_t;

/* One event per physical press, including a long hold. A button held at
 * boot must be released before it can activate a call. */
static bool call_button_update(call_button_state_t *s, bool pressed, int64_t now_ms)
{
    if (!s->initialized) {
        *s = (call_button_state_t){true, pressed, pressed, !pressed, now_ms};
        return false;
    }
    if (pressed != s->raw) {
        s->raw = pressed;
        s->changed_ms = now_ms;
    }
    if (s->raw == s->stable || now_ms - s->changed_ms < CALL_DEBOUNCE_MS) {
        return false;
    }
    s->stable = s->raw;
    if (!s->stable) {
        s->armed = true;
        return false;
    }
    bool fire = s->armed;
    s->armed = false;
    return fire;
}

// ---- GPIO adapter ----------------------------------------------------------
#define CALL_GPIO GPIO_NUM_41
static const char *TAG = "link.call_button";
static TimerHandle_t s_timer;
static call_button_state_t s_button;

static void poll_button(TimerHandle_t timer)
{
    (void)timer;
    if (!call_button_update(&s_button, gpio_get_level(CALL_GPIO) == 0,
                            esp_timer_get_time() / 1000)) {
        return;
    }
    /* Do not select an item in the settings menu or interfere with a held
     * BOOT button. On the home screen, use the SDK's supported latched
     * press/release gesture: its existing input/voice tasks own call setup,
     * cancellation and hang-up. No network or audio work runs on this timer.
     * Both edges are posted immediately, so a physical long hold cannot
     * turn this dedicated call button into a voice-note recorder. */
    if (muse_menu_is_open() || gpio_get_level(GPIO_NUM_0) == 0) return;
    muse_input_touch_talk(true);
    muse_input_touch_talk(false);
}

void call_button_init(void)
{
    if (s_timer) return;
    const gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << CALL_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    esp_err_t err = gpio_config(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "GPIO41 setup failed: %s", esp_err_to_name(err));
        return;
    }
    s_timer = xTimerCreate("call_button", pdMS_TO_TICKS(20), pdTRUE, NULL, poll_button);
    if (!s_timer || xTimerStart(s_timer, 0) != pdPASS) {
        if (s_timer) xTimerDelete(s_timer, 0);
        s_timer = NULL;
        ESP_LOGE(TAG, "call button timer could not start");
        return;
    }
    ESP_LOGI(TAG, "GPIO41 call button enabled (PMOD1 IO8 to GND, internal pull-up)");
}
