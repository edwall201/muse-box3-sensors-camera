/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "call_button.c"

static int pin41 = 1, boot = 1, down_count, up_count, timer_fail, gpio_fail;
static bool menu_open;
static int64_t now_ms;
static gpio_config_t last_config;
int gpio_get_level(int pin) { return pin == 41 ? pin41 : boot; }
int gpio_config(const gpio_config_t *cfg) { last_config = *cfg; return gpio_fail; }
int64_t esp_timer_get_time(void) { return now_ms * 1000; }
const char *esp_err_to_name(int error) { (void)error; return "fake error"; }
bool muse_menu_is_open(void) { return menu_open; }
void muse_input_touch_talk(bool down) {
    if (down) { assert(down_count == up_count); down_count++; }
    else { assert(down_count == up_count + 1); up_count++; }
}
TimerHandle_t xTimerCreate(const char *name, unsigned period, int repeat,
                          void *id, void (*callback)(TimerHandle_t)) {
    (void)name; (void)id;
    assert(period == 20 && repeat && callback == poll_button);
    return timer_fail ? NULL : (void *)1;
}
int xTimerStart(TimerHandle_t timer, unsigned wait) { (void)timer; (void)wait; return 1; }
int xTimerDelete(TimerHandle_t timer, unsigned wait) { (void)timer; (void)wait; return 1; }

static void poll_at(int64_t at, int level) { now_ms = at; pin41 = level; poll_button(NULL); }
static void reset(int initial_level) {
    s_timer = NULL; memset(&s_button, 0, sizeof(s_button));
    down_count = up_count = timer_fail = gpio_fail = 0;
    pin41 = initial_level; boot = 1; menu_open = false; now_ms = 0;
    call_button_init();
    assert(last_config.mode == GPIO_MODE_INPUT);
    assert(last_config.pull_up_en == GPIO_PULLUP_ENABLE);
    assert(last_config.pin_bit_mask == (1ULL << 41));
    poll_at(0, initial_level);
}

int main(void) {
    reset(1);
    poll_at(10, 0); poll_at(20, 1); poll_at(30, 0); poll_at(60, 0);
    assert(down_count == 0);
    poll_at(70, 0); assert(down_count == 1 && up_count == 1);
    for (int i = 80; i < 2000; i += 20) poll_at(i, 0);
    assert(down_count == 1); /* long hold cannot record or retrigger */
    poll_at(2000, 1); poll_at(2040, 1);
    poll_at(2060, 0); poll_at(2100, 0);
    assert(down_count == 2 && up_count == 2);

    reset(0); /* held at startup must not place a call */
    poll_at(500, 0); assert(down_count == 0);
    poll_at(600, 1); poll_at(640, 1);
    poll_at(700, 0); poll_at(740, 0); assert(down_count == 1);

    reset(1); menu_open = true;
    poll_at(20, 0); poll_at(60, 0); assert(down_count == 0);
    menu_open = false; poll_at(100, 0); assert(down_count == 0);
    poll_at(120, 1); poll_at(160, 1); poll_at(180, 0); poll_at(220, 0);
    assert(down_count == 1); /* no unintended settings selection */

    reset(1); boot = 0;
    poll_at(20, 0); poll_at(60, 0); assert(down_count == 0);
    boot = 1; poll_at(100, 0); assert(down_count == 0);
    poll_at(120, 1); poll_at(160, 1); poll_at(180, 0); poll_at(220, 0);
    assert(down_count == 1);

    s_timer = NULL; timer_fail = 1; call_button_init(); assert(!s_timer);
    puts("PASS GPIO41: wiring, debounce, one latched gesture per hold, boot-held, menu and BOOT guards, timer failure");
    return 0;
}
