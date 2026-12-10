/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include "light.c"

/* Fake GPIO: the configured pin, its level and the order of calls. */
static int level = -1, configured_pin = -1, config_fail, set_fail, set_before_config;
int gpio_set_level(int pin, uint32_t value) {
    assert(pin == 38);
    if (set_fail) return ESP_FAIL;
    if (configured_pin < 0) set_before_config = 1;
    level = (int)value;
    return ESP_OK;
}
int gpio_config(const gpio_config_t *cfg) {
    assert(cfg->pin_bit_mask == 1ULL << 38 && cfg->mode == GPIO_MODE_OUTPUT);
    if (config_fail) return ESP_FAIL;
    configured_pin = 38;
    return ESP_OK;
}

#if CONFIG_HOMEHUB_BOX3_LIGHT_ACTIVE_LOW
#define ON_LEVEL 0
#define OFF_LEVEL 1
#else
#define ON_LEVEL 1
#define OFF_LEVEL 0
#endif

static cJSON *params(const char *json) { return cJSON_Parse(json); }

static void expect_state(cJSON *result, bool on) {
    assert(result && cJSON_IsTrue(cJSON_GetObjectItem(result, "ok")));
    cJSON *payload = cJSON_GetObjectItem(result, "payload");
    assert(cJSON_IsBool(cJSON_GetObjectItem(payload, "on")));
    assert(cJSON_IsTrue(cJSON_GetObjectItem(payload, "on")) == on);
    assert(cJSON_GetObjectItem(payload, "gpio")->valueint == 38);
    cJSON_Delete(result);
}

static void expect_error(cJSON *result, const char *code) {
    assert(result && cJSON_IsFalse(cJSON_GetObjectItem(result, "ok")));
    assert(!strcmp(cJSON_GetObjectItem(cJSON_GetObjectItem(result, "error"), "code")->valuestring, code));
    cJSON_Delete(result);
}

int main(void) {
    /* Before init nothing switches, and a failed GPIO setup stays unusable. */
    assert(!light_set(true) && level == -1);
    config_fail = 1;
    light_init();
    assert(!light_set(true));
    expect_error(light_set_command(params("{\"on\":true}")), "light_unavailable");
    config_fail = 0;

    /* Init drives the off level before the pin becomes an output. */
    light_init();
    assert(set_before_config && configured_pin == 38 && level == OFF_LEVEL && !light_is_on());
    expect_state(light_read_command(), false);

    /* light.set takes a boolean "on". */
    cJSON *p = params("{\"on\":true}");
    expect_state(light_set_command(p), true);
    cJSON_Delete(p);
    assert(level == ON_LEVEL && light_is_on());
    p = params("{\"on\":false}");
    expect_state(light_set_command(p), false);
    cJSON_Delete(p);
    assert(level == OFF_LEVEL && !light_is_on());

    const char *bad[] = { "{}", "{\"on\":\"on\"}", "{\"on\":1}", "{\"On\":true}", "{\"on\":null}" };
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        p = params(bad[i]);
        expect_error(light_set_command(p), "invalid_params");
        cJSON_Delete(p);
    }
    expect_error(light_set_command(NULL), "invalid_params");
    assert(level == OFF_LEVEL && !light_is_on());

    /* A GPIO error is reported and does not change the recorded state. */
    set_fail = 1;
    p = params("{\"on\":true}");
    expect_error(light_set_command(p), "light_unavailable");
    cJSON_Delete(p);
    assert(!light_is_on());
    set_fail = 0;

    /* The USB console. */
    assert(light_console_command("light=on") && light_is_on() && level == ON_LEVEL);
    assert(light_console_command("light") && light_is_on());
    assert(light_console_command("light=off") && !light_is_on() && level == OFF_LEVEL);
    assert(!light_console_command("light=dim") && !light_console_command("lights"));
    assert(!light_is_on());
    return 0;
}
