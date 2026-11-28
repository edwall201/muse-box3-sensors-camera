/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include "presence.c"

static int64_t now_ms;
static bool in_call, menu_open, asleep, seen_next, offline;
static int score_seen = 80;   /* the score a sighting reports */
static muse_mode_t mode_now = MUSE_MODE_IDLE;
static esp_err_t camera_err = ESP_OK;
static int checks, wakes, pokes, downs, ups, task_fail, arrivals, pushes;
#if NOTIFY
void notify_arrival(void) { pushes++; }
#endif
static void (*task_fn)(void *);

int64_t esp_timer_get_time(void) { return now_ms * 1000; }
void vTaskDelay(unsigned ms) { now_ms += ms; }
const char *esp_err_to_name(esp_err_t err) { (void)err; return "fake"; }
int xTaskCreateWithCaps(void (*fn)(void *), const char *name, unsigned stack, void *arg,
                        int priority, void *handle, unsigned caps) {
    assert(!strcmp(name, "presence") && stack == 6144 && !arg && priority == 2 && !handle);
    assert(caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    task_fn = fn;
    return task_fail ? 0 : pdPASS;
}
esp_err_t grove_camera_presence(int *best_score) {
    checks++;
    *best_score = camera_err == ESP_OK && seen_next ? score_seen : 0;
    return camera_err;
}
bool muse_voice_in_call(void) { return in_call; }
bool muse_menu_is_open(void) { return menu_open; }
bool muse_voice_call_ready(void) { return !offline; }
muse_mode_t muse_state_mode(float *secs) { (void)secs; return mode_now; }
bool muse_state_asleep(void) { return asleep; }
void muse_state_set_asleep(bool value) { assert(!value); asleep = false; wakes++; }
void muse_state_poke(void) { pokes++; }
void muse_input_touch_talk(bool down) {
    if (down) { assert(downs == ups); downs++; }
    else { assert(downs == ups + 1); ups++; }
}

static int poll(bool seen) {
    seen_next = seen;
    int wait = presence_poll();
    now_ms += wait;
    return wait;
}
static cJSON *read_payload(void) {
    cJSON *result = presence_command();
    assert(result && cJSON_IsTrue(cJSON_GetObjectItem(result, "ok")));
    cJSON *payload = cJSON_DetachItemFromObject(result, "payload");
    cJSON_Delete(result);
    assert(payload);
    return payload;
}
static const char *camera_text(void) {
    static char text[32];
    cJSON *payload = read_payload();
    snprintf(text, sizeof(text), "%s", cJSON_GetStringValue(cJSON_GetObjectItem(payload, "camera")));
    cJSON_Delete(payload);
    return text;
}
static double number(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_GetObjectItem(o, key);
    assert(cJSON_IsNumber(v));
    return v->valuedouble;
}
/* Present until nobody has been seen for LEAVE_MS. */
static void leave(void) {
    int64_t last_seen = s_state.seen_ms;
    while (s_state.present) poll(false);
    assert(s_state.left_ms - last_seen >= LEAVE_MS && s_state.left_ms - last_seen < LEAVE_MS + 2000);
}
static void arrive(void) {
    arrivals++;
    poll(true);
    assert(!s_state.present); /* one sighting is not an arrival */
    poll(true);
    assert(s_state.present);
}

int main(void) {
    task_fail = 1; presence_start(); assert(task_fn); task_fail = 0;
    presence_start();

    cJSON *payload = read_payload();
    assert(cJSON_IsNull(cJSON_GetObjectItem(payload, "present")));
    assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(payload, "camera")), "starting"));
    assert(cJSON_IsNull(cJSON_GetObjectItem(payload, "last_seen_s")));
    cJSON_Delete(payload);

    /* A single sighting between misses never arrives. */
    poll(true); poll(false); poll(false); poll(true); poll(false); poll(false);
    assert(!s_state.present && wakes == 0);
    payload = read_payload();
    assert(cJSON_IsFalse(cJSON_GetObjectItem(payload, "present")));
    assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(payload, "camera")), "ok"));
    cJSON_Delete(payload);

    /* Below the threshold, sightings do not count. */
    score_seen = MIN_SCORE - 1;
    for (int i = 0; i < 5; i++) poll(true);
    assert(!s_state.present);
    score_seen = MIN_SCORE;

    /* First arrival after start-up, two in three checks: wakes the screen, never calls. */
    asleep = true;
    arrivals++;
    poll(true); poll(false);
    assert(!s_state.present);
    poll(true);
    assert(s_state.present);
    assert(wakes == 1 && downs == 0);
    now_ms += 5000;
    payload = read_payload();
    assert(cJSON_IsTrue(cJSON_GetObjectItem(payload, "present")));
    assert(number(payload, "arrived_s") >= 5 && number(payload, "last_seen_s") >= 5);
    assert(cJSON_IsNull(cJSON_GetObjectItem(payload, "last_left_s")));
    cJSON_Delete(payload);

    leave();
    payload = read_payload();
    assert(cJSON_IsFalse(cJSON_GetObjectItem(payload, "present")));
    assert(cJSON_IsNull(cJSON_GetObjectItem(payload, "arrived_s")));
    assert(number(payload, "last_left_s") == POLL_MS / 1000); /* poll() then waits */
    cJSON_Delete(payload);

    /* A later arrival, asleep: wakes, then greets with one tap. */
    asleep = true;
    arrive();
    assert(wakes == 2);
    assert(downs == GREET && ups == GREET);

    /* Awake: pokes instead of waking; within the cooldown, no second call. */
    leave();
    arrive();
    assert(wakes == 2 && pokes == 1 && downs == GREET);

#if GREET
    leave();
    now_ms += 31 * 60000LL;   /* past the cooldown */
    mode_now = MUSE_MODE_IDLE + 1; arrive(); assert(downs == 1);   /* Muse busy */
    mode_now = MUSE_MODE_IDLE; leave();
    menu_open = true; arrive(); assert(downs == 1);
    menu_open = false; leave();
    offline = true; arrive(); assert(downs == 1);   /* would record a note */
    offline = false; leave();
    arrive(); assert(downs == 2 && ups == 2);
#endif

    /* Calls pause the checks; a long call is not time away. */
    in_call = true;
    int before = checks;
    for (int i = 0; i < 60; i++) assert(poll(true) == POLL_MS);
    assert(checks == before && s_state.present);
    assert(!strcmp(camera_text(), "paused during a call"));
    in_call = false;
    int64_t resumed = now_ms;
    while (s_state.present) poll(false);
    assert(now_ms - resumed >= LEAVE_MS);

    /* A command holding the camera skips a check without counting a failure. */
    camera_err = ESP_ERR_INVALID_STATE;
    assert(poll(true) == POLL_MS && s_failures == 0);
    /* An unanswering Grove backs off to once a minute, then recovers. */
    camera_err = ESP_FAIL;
    int waits[] = { 2000, 2000, 4000, 8000, 16000, 32000, 60000, 60000 };
    for (unsigned i = 0; i < sizeof(waits) / sizeof(waits[0]); i++) assert(poll(true) == waits[i]);
    for (int i = 0; i < 100; i++) assert(poll(true) == BACKOFF_MAX_MS);
    assert(!strcmp(camera_text(), "not answering") && !s_state.present);
    camera_err = ESP_OK;
    assert(poll(false) == POLL_MS && s_failures == 0);
    assert(!strcmp(camera_text(), "ok"));

    /* The recent events: newest first, at most 10, the last one a departure. */
    payload = read_payload();
    cJSON *events = cJSON_GetObjectItem(payload, "events");
    int listed = cJSON_GetArraySize(events);
    assert(listed >= 6 && listed <= 10);
    assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetArrayItem(events, 0), "event")), "left"));
    for (int i = 1; i < listed; i++) {
        assert(number(cJSON_GetArrayItem(events, i), "s") >= number(cJSON_GetArrayItem(events, i - 1), "s"));
    }
    cJSON_Delete(payload);

    /* Every arrival but the start-up one pushes, whatever the greeting did. */
    assert(pushes == (NOTIFY ? arrivals - 1 : 0));
    assert(!presence_console_command("presence_x"));
    assert(presence_console_command("presence"));
    return 0;
}
