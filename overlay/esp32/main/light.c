/* SPDX-License-Identifier: Apache-2.0 */
/* Pin source: espressif/esp-bsp bsp/esp-box-3/include/bsp/esp-box-3.h:
 * PMOD1 IO7 = GPIO38, not used by the BOX-3 profile, the Grove camera
 * (GPIO39/21), the DHT11 (GPIO13) or the call button (GPIO41).
 */
#include "light.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_log.h"
#include "sdkconfig.h"

#define LIGHT_GPIO CONFIG_HOMEHUB_BOX3_LIGHT_GPIO
#if CONFIG_HOMEHUB_BOX3_LIGHT_ACTIVE_LOW
#define LEVEL(on) ((on) ? 0 : 1)
#else
#define LEVEL(on) ((on) ? 1 : 0)
#endif

static const char *TAG = "link.light";
static atomic_bool s_ready;
static atomic_bool s_on;

void light_init(void)
{
    if (atomic_load(&s_ready)) return;
    /* Set the off level before the pin becomes an output, so the light never
     * flashes on at start-up. */
    gpio_set_level(LIGHT_GPIO, LEVEL(false));
    const gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << LIGHT_GPIO,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    if (gpio_config(&cfg) != ESP_OK || gpio_set_level(LIGHT_GPIO, LEVEL(false)) != ESP_OK) {
        ESP_LOGW(TAG, "GPIO%d could not be set up; light.set will fail", LIGHT_GPIO);
        return;
    }
    atomic_store(&s_on, false);
    atomic_store(&s_ready, true);
    ESP_LOGI(TAG, "light on GPIO%d (%s), off; light.set ready", LIGHT_GPIO,
             LEVEL(true) ? "high = on" : "low = on");
}

bool light_is_on(void)
{
    return atomic_load(&s_on);
}

bool light_set(bool on)
{
    if (!atomic_load(&s_ready) || gpio_set_level(LIGHT_GPIO, LEVEL(on)) != ESP_OK) return false;
    if (atomic_exchange(&s_on, on) != on) ESP_LOGI(TAG, "light %s", on ? "on" : "off");
    return true;
}

static cJSON *state(void)
{
    cJSON *result = cJSON_CreateObject();
    cJSON *payload = result ? cJSON_AddObjectToObject(result, "payload") : NULL;
    if (!payload || !cJSON_AddBoolToObject(result, "ok", true)
        || !cJSON_AddBoolToObject(payload, "on", light_is_on())
        || !cJSON_AddNumberToObject(payload, "gpio", LIGHT_GPIO)) {
        cJSON_Delete(result);
        return NULL;
    }
    return result;
}

static cJSON *failure(const char *code, const char *message)
{
    cJSON *result = cJSON_CreateObject();
    cJSON *error = result ? cJSON_AddObjectToObject(result, "error") : NULL;
    if (!error || !cJSON_AddBoolToObject(result, "ok", false)
        || !cJSON_AddStringToObject(error, "code", code)
        || !cJSON_AddStringToObject(error, "message", message)) {
        cJSON_Delete(result);
        return NULL;
    }
    return result;
}

cJSON *light_read_command(void)
{
    return state();
}

cJSON *light_set_command(const cJSON *params)
{
    const cJSON *on = params ? cJSON_GetObjectItemCaseSensitive(params, "on") : NULL;
    if (!cJSON_IsBool(on)) {
        return failure("invalid_params", "on is required: true to switch the light on, false for off");
    }
    if (!light_set(cJSON_IsTrue(on))) {
        return failure("light_unavailable", "the light's GPIO could not be switched");
    }
    return state();
}

bool light_console_command(const char *line)
{
    bool ok = true;
    if (!strcmp(line, "light=on")) {
        ok = light_set(true);
    } else if (!strcmp(line, "light=off")) {
        ok = light_set(false);
    } else if (strcmp(line, "light")) {
        return false;
    }
    if (ok) {
        printf("@light {\"ok\":true,\"on\":%s,\"gpio\":%d}\n", light_is_on() ? "true" : "false", LIGHT_GPIO);
    } else {
        printf("@light {\"ok\":false,\"error\":\"GPIO%d could not be switched\"}\n", LIGHT_GPIO);
    }
    fflush(stdout);
    return true;
}
