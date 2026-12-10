/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include <setjmp.h>
#include "person_follow.c"

static bool active, pulsing, reserved, create_fail, renew_lease, save_fail;
static bool stop_during_load;
static unsigned frame, pulses, mask, stop_at;
static unsigned goal_a, goal_b, moving_camera_reads;
static unsigned stop_goals;
static uint32_t goal_at;
static int64_t clock_us, camera_delay = 500000;
static const char *response;
static void (*worker)(void *);
static jmp_buf done;
static char stored[3][32];

int64_t esp_timer_get_time(void) { return clock_us; }
void vTaskDelay(unsigned ticks) { clock_us += ticks * 1000; }
void vTaskDeleteWithCaps(void *p) { (void)p; longjmp(done, 1); }
int xTaskCreateWithCaps(void (*f)(void *), const char *n, unsigned stack, void *a, unsigned prio, void *h, unsigned caps)
{
    (void)n; (void)stack; (void)a; (void)prio; (void)h; (void)caps;
    worker = f; return create_fail ? 0 : pdPASS;
}
bool l298n_motor_follow_active(void) { return active; }
bool l298n_motor_follow_pulsing(void) { return pulsing; }
esp_err_t l298n_motor_follow_begin(void) { if (reserved) return ESP_ERR_INVALID_STATE; reserved = active = true; return ESP_OK; }
void l298n_motor_follow_end(void) { reserved = active = pulsing = false; goal_a = goal_b = 0; }
esp_err_t l298n_motor_test_stop(void) { active = false; return ESP_OK; }
esp_err_t l298n_motor_follow_pulse(bool a, bool b)
{
    (void)a; (void)b; assert(!"Automatic following must use continuous PWM goals"); return ESP_FAIL;
}
void l298n_motor_follow_require_lease(bool required) { (void)required; }
void l298n_motor_follow_heartbeat(void) {}
bool l298n_motor_follow_stale(void) { return (goal_a || goal_b) && (uint32_t)(clock_us / 1000 - goal_at) > L298N_FOLLOW_FRESH_MS; }
unsigned l298n_motor_duty(unsigned i) { return !active || l298n_motor_follow_stale() ? 0 : i ? goal_b : goal_a; }
esp_err_t l298n_motor_follow_drive(unsigned a, unsigned b) {
    assert(active && lease_valid() && !atomic_load(&s_preview) && a <= 85 && b <= 85);
    goal_a = a; goal_b = b; goal_at = clock_us / 1000; pulsing = a || b;
    if (a || b) { pulses++; mask = (a ? 1 : 0) | (b ? 2 : 0); }
    else stop_goals++;
    return ESP_OK;
}
cJSON *grove_camera_detect(const char **error)
{
    if (pulsing) moving_camera_reads++; // Sampling must proceed while PWM is active.
    clock_us += camera_delay;
    if (renew_lease) person_follow_remote_heartbeat();
    if (++frame > 3) active = false;
    if (stop_at) person_follow_stop();
    *error = NULL; return response ? cJSON_Parse(response) : NULL;
}
// A linked ToF implementation must never be called by this controller.
esp_err_t distance_sensor_read(uint16_t *mm) { (void)mm; assert(!"ToF must not be used"); return ESP_FAIL; }
bool config_get_str(const char *key, char *out, size_t size)
{
    if (stop_during_load) { stop_during_load = false; person_follow_stop(); }
    for (int i = 0; i < 3; i++) if (!strcmp(key, profile_keys[i])) {
        if (!*stored[i] || strlen(stored[i]) >= size) return false;
        strcpy(out, stored[i]); return true;
    }
    assert(0); return false;
}
bool config_set_str(const char *key, const char *value)
{
    if (save_fail) return false;
    for (int i = 0; i < 3; i++) if (!strcmp(key, profile_keys[i])) { strcpy(stored[i], value); return true; }
    assert(0); return false;
}

static const char *centre = "{\"units\":\"fraction\",\"objects\":[{\"label\":\"person\",\"score\":80,\"x\":0.5,\"y\":0.5,\"w\":0.3,\"h\":0.5}]}";
static const char *left = "{\"units\":\"fraction\",\"objects\":[{\"label\":\"Face\",\"score\":80,\"x\":0.2,\"y\":0.5,\"w\":0.1,\"h\":0.2}]}";
static void finish(void) { if (!setjmp(done)) worker(NULL); assert(!active && !pulsing && !reserved && !atomic_load(&s_running)); }
static void run(bool network, bool preview)
{
    frame = pulses = moving_camera_reads = stop_goals = 0; clock_us = 0;
    assert((preview ? person_follow_preview_start() : person_follow_start(network)) == ESP_OK);
    finish();
}
static void preview_sample(int profile, double width, bool visible)
{
    clock_us = 0; pulses = 0;
    assert(person_follow_preview_start() == ESP_OK);
    camera_target_t target = {.x = .5, .width = width, .profile = profile, .visible = visible};
    cache_target(&target);
}
int main(void)
{
    assert(person_follow_console_command("follow") && !person_follow_enabled());
    assert(!person_follow_console_command("unrelated"));
    follow_control_t c = {.holding = true};
    assert(decide(&c, true, .5, 550, 0) == HOLD);
    assert(decide(&c, true, .5, 600, 0) == ACQUIRE);
    assert(decide(&c, true, .5, 600, 0) == FORWARD);
    assert(decide(&c, true, .2, 550, 0) == LEFT);
    assert(decide(&c, true, .8, 550, 0) == RIGHT);
    assert(decide(&c, true, .8, 500, 0) == HOLD);
    assert(decide(&c, true, .5, 599, 0) == HOLD);
    assert(decide(&c, true, .5, 700, 2001) == STALE);
    assert(decide(&c, false, .5, 700, 0) == NO_PERSON);
    assert(decide(&c, true, .5, 0, 0) == RANGE_ERROR);
    assert(decide(&c, true, .5, 5001, 0) == RANGE_ERROR);
    for (int profile = 0; profile < 3; profile++) {
        camera_target_t t = {.profile = profile, .width = camera_k(profile) / 2};
        assert(camera_distance_mm(&t) == 2000); // Face/body scaling matches simulation.
    }
    unsigned a, b;
    wheel_goals(.5, 600, &a, &b); assert(a == 65 && b == 65);
    wheel_goals(.5, 1600, &a, &b); assert(a == 85 && b == 85);
    wheel_goals(.6, 1000, &a, &b); assert(a == 73 && b == 50);
    wheel_goals(.4, 1000, &a, &b); assert(a == 50 && b == 73);
    wheel_goals(.8, 1000, &a, &b); assert(a == 73 && b == 0);
    wheel_goals(.2, 1000, &a, &b); assert(a == 0 && b == 73);
    const char *bad[] = {
        "{\"units\":\"pixels\",\"objects\":[{\"label\":\"person\",\"score\":80,\"x\":320}]}",
        "{\"units\":\"fraction\",\"objects\":[{\"label\":\"dog\",\"score\":99,\"x\":0.5,\"y\":0.5,\"w\":0.2,\"h\":0.5}]}",
        "{\"units\":\"fraction\",\"objects\":[{\"label\":\"person\",\"score\":59,\"x\":0.5,\"y\":0.5,\"w\":0.2,\"h\":0.5}]}",
        "{\"units\":\"fraction\",\"objects\":[{\"label\":\"person\",\"score\":99,\"x\":1.1,\"y\":0.5,\"w\":0.2,\"h\":0.5}]}",
        "{\"units\":\"fraction\",\"objects\":[{\"label\":\"person\",\"score\":99,\"x\":0.5,\"y\":0.5,\"w\":0,\"h\":0.5}]}"};
    camera_target_t target;
    for (unsigned i = 0; i < sizeof(bad)/sizeof(bad[0]); i++) {
        cJSON *p = cJSON_Parse(bad[i]); assert(!camera_target(p, &target)); cJSON_Delete(p);
    }
    response = centre; run(false, false); assert(pulses == 2 && mask == 3 && moving_camera_reads > 0);
    response = left; run(false, false); assert(pulses == 2 && mask == 2);
    person_follow_console_command("follow_a_left=0"); run(false, false); assert(mask == 1);
    person_follow_console_command("follow_mirror=1"); run(false, false); assert(mask == 2);
    person_follow_console_command("follow_a_left=1"); person_follow_console_command("follow_mirror=0");
    response = "{\"units\":\"fraction\",\"objects\":[{\"label\":\"person\",\"score\":80,\"x\":0.5,\"y\":0.5,\"w\":0.94,\"h\":1}]}";
    run(false, false); assert(!pulses && atomic_load(&s_distance) < 500);
    response = "{\"units\":\"fraction\",\"objects\":[{\"label\":\"person\",\"score\":80,\"x\":0.9,\"y\":0.5,\"w\":0.3,\"h\":0.5}]}";
    run(false, false); assert(!pulses && atomic_load(&s_state) == MOTOR_ERROR); // final fixture disables motor session
    response = NULL; run(false, false); assert(!pulses && stop_goals);
    response = bad[1]; run(false, false); assert(!pulses);
    response = centre; camera_delay = 2100000; run(false, false); assert(!pulses);
    camera_delay = 1600000; run(false, false); assert(!pulses);
    camera_delay = 500000; stop_at = 1; run(false, false); assert(!pulses); stop_at = 0;
    renew_lease = true; run(true, false); assert(pulses == 2);
    run(true, true); assert(!pulses); // Preview never drives, even when the person is far away.
    renew_lease = false; camera_delay = 1600000;
    run(true, false); assert(!pulses && atomic_load(&s_state) == LINK_TIMEOUT);
    assert(!person_follow_remote_heartbeat()); camera_delay = 500000;
    const char *error = NULL;
    preview_sample(1, .2, true);
    cJSON *status = person_follow_status();
    assert(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(status, "calibration_ready"))); cJSON_Delete(status);
    assert(person_follow_calibrate(2, &error) == ESP_OK && !error && !pulses); finish();
    assert(fabs(camera_k(1) - .4) < 1e-8 && *stored[1] && !*stored[0] && !*stored[2]);
    preview_sample(0, .1, true);
    assert(person_follow_calibrate(1.2, &error) == ESP_OK); finish();
    assert(fabs(camera_k(0) - .12) < 1e-8 && fabs(camera_k(1) - .4) < 1e-8);
    atomic_store(&s_calibration_loaded, false);
    for (int i = 0; i < 3; i++) atomic_store(&s_k_micros[i], 0);
    load_calibration(); assert(fabs(camera_k(1) - .4) < 1e-8 && fabs(camera_k(0) - .12) < 1e-8);
    preview_sample(1, .2, false);
    assert(person_follow_calibrate(2, &error) != ESP_OK && error); finish();
    preview_sample(1, .2, true); clock_us += 2100000;
    assert(person_follow_calibrate(2, &error) != ESP_OK); person_follow_stop(); finish();
    preview_sample(1, .2, true); save_fail = true;
    assert(person_follow_calibrate(3, &error) != ESP_OK); finish(); save_fail = false;
    assert(fabs(camera_k(1) - .4) < 1e-8);
    reserved = true; assert(person_follow_start(false) != ESP_OK && !atomic_load(&s_running)); reserved = false;
    create_fail = true; assert(person_follow_start(false) != ESP_OK && !reserved && !atomic_load(&s_running)); create_fail = false;
    atomic_store(&s_calibration_loaded, false); stop_during_load = true;
    assert(person_follow_start(false) != ESP_OK && !reserved && !atomic_load(&s_running));
    puts("PASS camera-only following, per-label calibration, preview, clipping, deadlines and no ToF calls");
}
