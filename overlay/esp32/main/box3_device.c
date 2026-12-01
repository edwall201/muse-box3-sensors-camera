// SPDX-License-Identifier: Apache-2.0
#include "sdkconfig.h"
#include "box3_device.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if CONFIG_HOMEHUB_DHT_SENSOR
#include "dht_sensor.h"
#endif

/* Backport the upstream protocols/DEVICE.md identity/guide contract for
 * this board without pulling unrelated SDK changes into its firmware. */
static const char s_guide[] =
    "# Espressif ESP32-S3-BOX-3\n\n"
    "This is an ESP32-S3 gadget with a 320x240 touchscreen, microphones and a speaker. "
    "The touchscreen shows Muse's avatar, captions, replies and settings. "
    "The hardware mute control mutes the microphones.\n\n"
#if CONFIG_HOMEHUB_BOX3_GROVE_CAMERA
    "An external Grove Vision AI V2 with an OV5647 camera is attached. "
    "camera.capture takes a new 640x480 JPEG photo on demand and returns "
    "format jpeg-base64 with data_base64 containing the image. "
    "For each request to look at the current scene, call camera.capture again "
    "and wait for its successful result before describing the scene. "
    "A new voice call does not make an earlier photo current. "
    "If capture fails, report the failure; never substitute a previous photo. "
    "camera.detect runs the Grove's own AI model instead and returns only labels, "
    "0-100 scores and box positions, no photo; use it first, as it is faster, to check "
    "whether anyone is there or how many people or other model classes are present. "
#if CONFIG_HOMEHUB_BOX3_PRESENCE
    "presence.read instantly says whether someone is there and since when (checked every 2 s). "
#endif
    "The camera uses its own USB power and I2C on GPIO39 (SDA) and GPIO21 (SCL). "
    "There is no continuous camera stream. A missing camera returns an error.\n\n"
#endif
#if CONFIG_HOMEHUB_DHT_SENSOR
    "An external DHT11 on GPIO13 measures ambient temperature and relative humidity. "
    "sensors.read returns current cached temperature in celsius and humidity in "
    "percent_rh, each with value, unit and age_s. Samples refresh every 5 seconds "
    "and expire after 30 seconds. An unavailable sensor returns no_readings; "
    "no measurement is invented.\n\n"
#endif
#if CONFIG_MUSE_REALTIME_VOICE
    "A short BOOT/CONFIG press starts a voice call; another press ends it. "
    "Holding BOOT/CONFIG sends a voice note.\n\n"
#endif
#if CONFIG_HOMEHUB_BOX3_CALL_BUTTON
    "An external button on GPIO41 also starts or ends a call from the home screen. "
    "When the screen is asleep, the first press wakes it.\n\n"
#endif
#if CONFIG_HOMEHUB_BOX3_WAKE_WORD
    "Saying \"Hey Muse\" near the gadget also starts a call from the home screen.\n\n"
#endif
    "Commands listed in this device's registration describe the features in this build. "
    "If it lists device.discover, that command scans its local network. "
    "The RESET button or reconnecting USB restarts the gadget.\n";

_Static_assert(sizeof(s_guide) <= 2049, "BOX-3 guide exceeds the upstream 2048-byte limit");

cJSON *box3_device_guide_command(void)
{
    cJSON *result = cJSON_CreateObject();
    if (!result) return NULL;
    cJSON *payload = cJSON_AddObjectToObject(result, "payload");
    if (!payload || !cJSON_AddBoolToObject(result, "ok", true)
        || !cJSON_AddStringToObject(payload, "format", "markdown")
        || !cJSON_AddStringToObject(payload, "guide", s_guide)) {
        cJSON_Delete(result);
        return NULL;
    }
    return result;
}

bool box3_device_console_command(const char *line)
{
    if (strcmp(line, "device_test")) return false;
    cJSON *root = cJSON_CreateObject();
    if (!root) {
        printf("@device {\"ok\":false,\"error\":\"out of memory\"}\n");
        return true;
    }
    cJSON_AddStringToObject(root, "device_family", "gadget");
    cJSON_AddStringToObject(root, "model_id", BOX3_DEVICE_MODEL_ID);
    cJSON_AddBoolToObject(root, "device.guide", true);
#if CONFIG_HOMEHUB_BOX3_GROVE_CAMERA
    cJSON_AddBoolToObject(root, "camera.capture", true);
    cJSON_AddBoolToObject(root, "camera.detect", true);
#endif
#if CONFIG_HOMEHUB_BOX3_PRESENCE
    cJSON_AddBoolToObject(root, "presence.read", true);
#endif
#if CONFIG_HOMEHUB_BOX3_LIGHT
    cJSON_AddBoolToObject(root, "light.set", true);
#endif
#if CONFIG_HOMEHUB_DHT_SENSOR
    cJSON *readings = dht_sensor_command();
    if (readings) cJSON_AddItemToObject(root, "sensors.read", readings);
#endif
    char *json = cJSON_PrintUnformatted(root);
    printf("@device %s\n", json ? json : "{\"ok\":false,\"error\":\"out of memory\"}");
    free(json);
    cJSON_Delete(root);
    fflush(stdout);
    return true;
}
