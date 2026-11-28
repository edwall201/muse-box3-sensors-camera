// SPDX-License-Identifier: Apache-2.0
// Watches for people with the Grove's on-board model and reacts to arrivals.
#include "presence.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "grove_camera.h"
#include "muse_input.h"
#include "muse_menu.h"
#include "muse_state.h"
#include "muse_voice.h"
#include "muse_voice_call.h"
#include "notify.h"
#include "sdkconfig.h"

#define POLL_MS 2000
#define MIN_SCORE CONFIG_HOMEHUB_BOX3_PRESENCE_MIN_SCORE
#define ARRIVE_HITS 2     /* of the last ARRIVE_WINDOW checks */
#define ARRIVE_WINDOW 3
#define LEAVE_MS 30000
#define FAILURES_BEFORE_BACKOFF 3
#define BACKOFF_MAX_MS 60000
#define WAKE_SETTLE_MS 500

static const char *TAG = "link.presence";

typedef enum { PRESENCE_NONE, PRESENCE_ARRIVED, PRESENCE_LEFT } presence_event_t;

/* Times are esp_timer milliseconds; -1 is never. */
typedef struct {
    bool known;      /* at least one check succeeded */
    bool present;
    uint8_t recent;  /* one bit per recent check, newest lowest: 1 saw someone */
    int64_t seen_ms, arrived_ms, left_ms;
    int64_t quiet_from_ms;   /* leaving counts from the later of this and seen_ms */
} presence_state_t;

typedef enum { CAMERA_STARTING, CAMERA_OK, CAMERA_NOT_ANSWERING, CAMERA_PAUSED } camera_status_t;

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static presence_state_t s_state = { .seen_ms = -1, .arrived_ms = -1, .left_ms = -1, .quiet_from_ms = -1 };
static camera_status_t s_camera;
/* The latest arrivals and departures, oldest overwritten first. */
#define EVENTS_MAX 10
static struct { bool arrived; int64_t at_ms; } s_events[EVENTS_MAX];
static int s_event_count, s_event_next;
static int s_failures;
static bool s_paused;
static bool s_first_arrival = true;
#if CONFIG_HOMEHUB_BOX3_PRESENCE_GREET
static int64_t s_greeted_ms = -1;
#endif

static presence_event_t presence_update(presence_state_t *p, bool seen, int64_t now_ms)
{
    p->known = true;
    /* Faces score unevenly in dim light: two sightings in the last three
     * checks count, so one missed check does not hold an arrival back. */
    p->recent = (uint8_t)(((p->recent << 1) | seen) & ((1u << ARRIVE_WINDOW) - 1));
    if (seen) {
        p->seen_ms = now_ms;
        int hits = 0;
        for (uint8_t bits = p->recent; bits; bits >>= 1) hits += bits & 1;
        if (!p->present && hits >= ARRIVE_HITS) {
            p->present = true;
            p->recent = 0;
            p->arrived_ms = now_ms;
            return PRESENCE_ARRIVED;
        }
        return PRESENCE_NONE;
    }
    int64_t quiet_since = p->seen_ms > p->quiet_from_ms ? p->seen_ms : p->quiet_from_ms;
    if (p->present && now_ms - quiet_since >= LEAVE_MS) {
        p->present = false;
        p->left_ms = now_ms;
        return PRESENCE_LEFT;
    }
    return PRESENCE_NONE;
}

#if CONFIG_HOMEHUB_BOX3_PRESENCE_GREET
/* NULL when a call may start now, else why not. */
static const char *greeting_blocked(int64_t now_ms)
{
    if (s_greeted_ms >= 0
        && now_ms - s_greeted_ms < CONFIG_HOMEHUB_BOX3_PRESENCE_GREET_COOLDOWN_S * 1000LL) {
        return "greeted recently";
    }
    if (muse_voice_in_call()) return "a call is on";
    /* Offline, the tap would record a voice note instead of starting a call. */
    if (!muse_voice_call_ready()) return "Muse is not connected";
    if (muse_menu_is_open()) return "the menu is open";
    if (muse_state_mode(NULL) != MUSE_MODE_IDLE) return "Muse is busy";
    return NULL;
}
#endif

static void arrived(int64_t now_ms)
{
    bool first = s_first_arrival;
    s_first_arrival = false;
    if (muse_state_asleep()) {
        ESP_LOGI(TAG, "someone arrived: waking the screen");
        muse_state_set_asleep(false);
        vTaskDelay(pdMS_TO_TICKS(WAKE_SETTLE_MS));
        now_ms += WAKE_SETTLE_MS;
    } else {
        ESP_LOGI(TAG, "someone arrived");
        muse_state_poke();
    }
#if CONFIG_HOMEHUB_BOX3_PRESENCE_NOTIFY
    if (!first) notify_arrival();   /* its own task: never waits here */
#endif
#if CONFIG_HOMEHUB_BOX3_PRESENCE_GREET
    /* Whoever was already there when the BOX-3 started has not arrived. */
    const char *blocked = first ? "first check after start-up" : greeting_blocked(now_ms);
    if (blocked) {
        ESP_LOGI(TAG, "no greeting call: %s", blocked);
        return;
    }
    ESP_LOGI(TAG, "starting a greeting call");
    s_greeted_ms = now_ms;
    /* The same latched tap the call button and wake word use. */
    muse_input_touch_talk(true);
    muse_input_touch_talk(false);
#else
    (void)first;
    (void)now_ms;
#endif
}

/* One check; returns the milliseconds until the next. */
static int presence_poll(void)
{
    int64_t now_ms = esp_timer_get_time() / 1000;
    if (muse_voice_in_call()) {
        if (!s_paused) ESP_LOGI(TAG, "paused during the call");
        s_paused = true;
        s_camera = CAMERA_PAUSED;
        return POLL_MS;
    }
    if (s_paused) {
        s_paused = false;
        taskENTER_CRITICAL(&s_lock);
        s_state.recent = 0;
        s_state.quiet_from_ms = now_ms;   /* a long call is not time away */
        taskEXIT_CRITICAL(&s_lock);
    }
    int score = 0;
    esp_err_t err = grove_camera_presence(&score);
    if (err == ESP_ERR_INVALID_STATE) return POLL_MS;   /* a command has the camera */
    if (err != ESP_OK) {
        if (++s_failures == FAILURES_BEFORE_BACKOFF) {
            ESP_LOGW(TAG, "the Grove is not answering (%s); checking less often", esp_err_to_name(err));
        }
        s_camera = CAMERA_NOT_ANSWERING;
        if (s_failures < FAILURES_BEFORE_BACKOFF) return POLL_MS;
        int doublings = s_failures - FAILURES_BEFORE_BACKOFF + 1;   /* 4 s, 8 s, ... 60 s */
        if (doublings > 5) return BACKOFF_MAX_MS;
        int wait = POLL_MS << doublings;
        return wait < BACKOFF_MAX_MS ? wait : BACKOFF_MAX_MS;
    }
    if (s_failures >= FAILURES_BEFORE_BACKOFF) ESP_LOGI(TAG, "the Grove is answering again");
    s_failures = 0;
    s_camera = CAMERA_OK;
    taskENTER_CRITICAL(&s_lock);
    presence_event_t event = presence_update(&s_state, score >= MIN_SCORE, now_ms);
    if (event != PRESENCE_NONE) {
        s_events[s_event_next].arrived = event == PRESENCE_ARRIVED;
        s_events[s_event_next].at_ms = now_ms;
        s_event_next = (s_event_next + 1) % EVENTS_MAX;
        if (s_event_count < EVENTS_MAX) s_event_count++;
    }
    taskEXIT_CRITICAL(&s_lock);
    if (event == PRESENCE_ARRIVED) {
        ESP_LOGI(TAG, "arrival seen with score %d (threshold %d)", score, MIN_SCORE);
        arrived(now_ms);
    }
    else if (event == PRESENCE_LEFT) ESP_LOGI(TAG, "nobody seen for %d s: left", LEAVE_MS / 1000);
    return POLL_MS;
}

static void presence_task(void *arg)
{
    (void)arg;
    for (;;) {
        int wait_ms = presence_poll();
        vTaskDelay(pdMS_TO_TICKS(wait_ms));
    }
}

void presence_start(void)
{
    if (xTaskCreateWithCaps(presence_task, "presence", 6144, NULL, 2, NULL,
                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGE(TAG, "could not start the presence watch");
        return;
    }
    ESP_LOGI(TAG, "watching for people every %d s (score >= %d)", POLL_MS / 1000, MIN_SCORE);
}

static void add_seconds_ago(cJSON *payload, const char *key, int64_t at_ms, int64_t now_ms)
{
    if (at_ms < 0) cJSON_AddNullToObject(payload, key);
    else cJSON_AddNumberToObject(payload, key, (double)((now_ms - at_ms) / 1000));
}

cJSON *presence_status(void)
{
    int64_t now_ms = esp_timer_get_time() / 1000;
    taskENTER_CRITICAL(&s_lock);
    presence_state_t state = s_state;
    camera_status_t camera = s_camera;
    int count = s_event_count, next = s_event_next;
    struct { bool arrived; int64_t at_ms; } events[EVENTS_MAX];
    for (int i = 0; i < count; i++) {
        int at = (next - 1 - i + EVENTS_MAX) % EVENTS_MAX;   /* newest first */
        events[i].arrived = s_events[at].arrived;
        events[i].at_ms = s_events[at].at_ms;
    }
    taskEXIT_CRITICAL(&s_lock);
    cJSON *payload = cJSON_CreateObject();
    if (!payload) return NULL;
    static const char *const names[] = { "starting", "ok", "not answering", "paused during a call" };
    cJSON_AddStringToObject(payload, "camera", names[camera]);
    if (state.known) cJSON_AddBoolToObject(payload, "present", state.present);
    else cJSON_AddNullToObject(payload, "present");
    add_seconds_ago(payload, "arrived_s", state.present ? state.arrived_ms : -1, now_ms);
    add_seconds_ago(payload, "last_seen_s", state.seen_ms, now_ms);
    add_seconds_ago(payload, "last_left_s", state.left_ms, now_ms);
    cJSON *list = cJSON_AddArrayToObject(payload, "events");
    for (int i = 0; list && i < count; i++) {
        cJSON *item = cJSON_CreateObject();
        if (!item) break;
        cJSON_AddStringToObject(item, "event", events[i].arrived ? "arrived" : "left");
        add_seconds_ago(item, "s", events[i].at_ms, now_ms);
        cJSON_AddItemToArray(list, item);
    }
    return payload;
}

cJSON *presence_command(void)
{
    cJSON *payload = presence_status();
    cJSON *result = payload ? cJSON_CreateObject() : NULL;
    if (!result) {
        cJSON_Delete(payload);
        return NULL;
    }
    cJSON_AddBoolToObject(result, "ok", true);
    cJSON_AddItemToObject(result, "payload", payload);
    return result;
}

bool presence_console_command(const char *line)
{
    if (strcmp(line, "presence") != 0) return false;
    cJSON *payload = presence_status();
    char *text = payload ? cJSON_PrintUnformatted(payload) : NULL;
    printf("@presence %s\n", text ? text : "{\"error\":\"out of memory\"}");
    free(text);
    cJSON_Delete(payload);
    return true;
}
