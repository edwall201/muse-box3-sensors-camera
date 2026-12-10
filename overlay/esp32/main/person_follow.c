/* SPDX-License-Identifier: Apache-2.0 */
#include "person_follow.h"

#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "cJSON.h"
#include "config_store.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "grove_camera.h"
#include "l298n_motor.h"

/* Camera sampling publishes goals; the motor task independently runs PWM,
 * acceleration limits and freshness/heartbeat watchdogs every 20 ms. */
#define STOP_MM 500
#define RESUME_MM 600
#define MAX_MM 5000
#define FRESH_MS 2000
#define MIN_SCORE 60
#define CENTRE_BAND 0.10
#define LEASE_MS 1500U

typedef enum { OFF, CHECKING, NO_PERSON, CAMERA_ERROR, RANGE_ERROR, STALE,
               HOLD, ACQUIRE, FORWARD, LEFT, RIGHT, MOTOR_ERROR, LINK_TIMEOUT, BOX_CLIPPED } follow_state_t;
static const char *const state_names[] = {"off", "checking", "no_person", "camera_error",
    "range_error", "stale", "hold", "acquiring", "forward", "left", "right", "motor_error", "link_timeout", "box_clipped"};
static atomic_bool s_running, s_enabled;
static atomic_bool s_network_lease;
static atomic_uint s_heartbeat_ms;
static atomic_int s_state, s_distance, s_x_percent;
static atomic_bool s_preview, s_calibration_loaded;
static atomic_uint s_stop_generation;
static atomic_uint s_k_micros[3]; // Zero means use the simulation's default.
static const char *const profile_names[] = {"face", "person", "human"};
static const char *const profile_keys[] = {"follow_k_face", "follow_k_person", "follow_k_human"};
// Publish a coherent cached frame without blocking the network task on I2C.
static atomic_uint s_sample_version, s_sample_width, s_sample_at;
static atomic_int s_sample_profile;
static atomic_bool s_sample_visible;
/* Change configuration only while the worker is absent. No NVS persistence. */
static bool s_a_left = true, s_mirror;
static char s_label[40]; // Empty = recognized person/face labels only.

typedef struct { unsigned hits; bool holding; } follow_control_t;
typedef struct { double x, width; int profile; bool visible, clipped; } camera_target_t;

static int profile_of(const char *label)
{
    for (int i = 0; i < 3; i++) if (label && !strcasecmp(label, profile_names[i])) return i;
    return 1; // An explicitly configured custom person label uses body geometry.
}

static double camera_k(int profile)
{
    unsigned saved = atomic_load(&s_k_micros[profile]);
    return saved ? saved / 1000000.0 : (profile == 0 ? 0.15 : 0.45) / (2 * tan(27 * 3.141592653589793 / 180));
}

static void load_calibration(void)
{
    if (atomic_load(&s_calibration_loaded)) return;
    for (int i = 0; i < 3; i++) {
        char text[32], *end;
        if (!config_get_str(profile_keys[i], text, sizeof(text))) continue;
        double k = strtod(text, &end);
        if (end != text && !*end && isfinite(k) && k >= 0.000001 && k <= 5)
            atomic_store(&s_k_micros[i], (unsigned)lround(k * 1000000));
    }
    atomic_store(&s_calibration_loaded, true);
}

static void cache_target(const camera_target_t *target)
{
    atomic_fetch_add(&s_sample_version, 1);
    atomic_store(&s_sample_width, target ? (unsigned)lround(target->width * 1000000) : 0);
    atomic_store(&s_sample_profile, target ? target->profile : 1);
    atomic_store(&s_sample_visible, target && target->visible);
    atomic_store(&s_sample_at, (uint32_t)(esp_timer_get_time() / 1000));
    atomic_fetch_add(&s_sample_version, 1);
}

static bool calibration_sample(int *profile, unsigned *width)
{
    for (unsigned tries = 0; tries < 3; tries++) {
        unsigned version = atomic_load(&s_sample_version);
        if (version & 1) continue;
        *profile = atomic_load(&s_sample_profile);
        *width = atomic_load(&s_sample_width);
        bool visible = atomic_load(&s_sample_visible);
        uint32_t age = (uint32_t)(esp_timer_get_time() / 1000) - atomic_load(&s_sample_at);
        if (version == atomic_load(&s_sample_version))
            return *width && visible && age <= FRESH_MS && *profile >= 0 && *profile < 3;
    }
    return false;
}

static bool numeric(const cJSON *obj, const char *key, double *out)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsNumber(v) || !isfinite(v->valuedouble)) return false;
    *out = v->valuedouble;
    return true;
}

static bool person_label(const char *label)
{
    if (!label) return false;
    if (*s_label) return !strcasecmp(label, s_label);
    return !strcasecmp(label, "person") || !strcasecmp(label, "face") || !strcasecmp(label, "human");
}

/* Reject unknown pixel dimensions rather than assuming a 640x480 model.
 * The Grove normally supplies resolution and its driver normalizes boxes. */
static bool camera_target(const cJSON *payload, camera_target_t *target)
{
    const char *units = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(payload, "units"));
    if (!units || strcmp(units, "fraction")) return false;
    double best = -1;
    const cJSON *box;
    cJSON_ArrayForEach(box, cJSON_GetObjectItemCaseSensitive(payload, "objects")) {
        double score, centre, width, height, y;
        if (!person_label(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(box, "label")))
            || !numeric(box, "score", &score) || score < MIN_SCORE || score > 100
            || !numeric(box, "x", &centre) || centre < 0 || centre > 1
            || !numeric(box, "y", &y) || y < 0 || y > 1
            || !numeric(box, "w", &width) || width <= 0 || width > 1
            || !numeric(box, "h", &height) || height <= 0 || height > 1) continue;
        if (score > best) {
            best = score;
            target->x = s_mirror ? 1 - centre : centre;
            target->width = width;
            target->profile = profile_of(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(box, "label")));
            target->clipped = centre - width / 2 <= .005 || centre + width / 2 >= .995;
            target->visible = !target->clipped && y - height / 2 > .005 && y + height / 2 < .995;
        }
    }
    return best >= MIN_SCORE;
}

static unsigned camera_distance_mm(const camera_target_t *target)
{
    double mm = camera_k(target->profile) / target->width * 1000;
    return isfinite(mm) && mm > 0 && mm <= MAX_MM ? (unsigned)lround(mm) : 0;
}

static follow_state_t decide(follow_control_t *control, bool found, double x, unsigned mm, int64_t age_ms)
{
    if (age_ms < 0 || age_ms > FRESH_MS) { control->hits = 0; control->holding = true; return STALE; }
    if (!found) { control->hits = 0; control->holding = true; return NO_PERSON; }
    if (!mm || mm > MAX_MM) { control->hits = 0; control->holding = true; return RANGE_ERROR; }
    if (mm <= STOP_MM) control->holding = true;
    else if (mm >= RESUME_MM) control->holding = false;
    if (control->holding) { control->hits = 0; return HOLD; }
    if (control->hits < 2) control->hits++;
    if (control->hits < 2) return ACQUIRE;
    if (x < 0.5 - CENTRE_BAND) return LEFT;
    if (x > 0.5 + CENTRE_BAND) return RIGHT;
    return FORWARD;
}

static bool lease_valid(void)
{
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    return !atomic_load(&s_network_lease) || (uint32_t)(now - atomic_load(&s_heartbeat_ms)) <= LEASE_MS;
}
static bool enabled(void) { return atomic_load(&s_enabled) && lease_valid() && l298n_motor_follow_active(); }
bool person_follow_enabled(void) { return enabled(); }
bool person_follow_camera_in_use(void) { return atomic_load(&s_running); }
bool person_follow_remote_heartbeat(void)
{
    if (!atomic_load(&s_network_lease) || !enabled()) return false;
    atomic_store(&s_heartbeat_ms, (uint32_t)(esp_timer_get_time() / 1000));
    l298n_motor_follow_heartbeat();
    return true;
}

void person_follow_stop(void)
{
    atomic_fetch_add(&s_stop_generation, 1);
    atomic_store(&s_enabled, false);
    l298n_motor_test_stop();
    // Release motor ownership without waiting for an in-flight camera request.
    // The old sensor task checks enabled() before publishing another PWM goal.
    l298n_motor_follow_end();
    atomic_store(&s_state, OFF);
}

cJSON *person_follow_status(void)
{
    cJSON *status = cJSON_CreateObject();
    if (!status) return NULL;
    cJSON_AddBoolToObject(status, "enabled", enabled());
    cJSON_AddBoolToObject(status, "running", atomic_load(&s_running));
    int state = atomic_load(&s_state);
    if (enabled() && !atomic_load(&s_preview) && l298n_motor_follow_stale() &&
        (state == FORWARD || state == LEFT || state == RIGHT)) state = STALE;
    cJSON_AddStringToObject(status, "state", state_names[state]);
    cJSON_AddNumberToObject(status, "distance_mm", atomic_load(&s_distance));
    cJSON_AddNumberToObject(status, "x_percent", atomic_load(&s_x_percent));
    int profile = 1; unsigned width = 0;
    bool ready = calibration_sample(&profile, &width);
    bool preview = enabled() && atomic_load(&s_preview);
    cJSON_AddBoolToObject(status, "preview", preview);
    cJSON_AddStringToObject(status, "distance_source", "camera_box");
    if (width && profile >= 0 && profile < 3) {
        cJSON_AddStringToObject(status, "box_label", profile_names[profile]);
        cJSON_AddNumberToObject(status, "box_width", width / 1000000.0);
        cJSON_AddBoolToObject(status, "calibrated", atomic_load(&s_k_micros[profile]) != 0);
    }
    cJSON_AddBoolToObject(status, "calibration_ready", preview && ready);
    cJSON_AddStringToObject(status, "motor_control", "pwm");
    cJSON_AddNumberToObject(status, "pwm_hz", L298N_PWM_HZ);
    cJSON_AddNumberToObject(status, "startup_boost_ms", L298N_FOLLOW_START_MS);
    cJSON_AddNumberToObject(status, "control_period_ms", 20);
    cJSON_AddNumberToObject(status, "camera_timeout_ms", L298N_FOLLOW_FRESH_MS);
    cJSON_AddNumberToObject(status, "pwm_left", l298n_motor_duty(s_a_left ? 0 : 1));
    cJSON_AddNumberToObject(status, "pwm_right", l298n_motor_duty(s_a_left ? 1 : 0));
    return status;
}

static void wheel_goals(double x, unsigned mm, unsigned *left, unsigned *right)
{
    unsigned extra = mm > RESUME_MM ? mm - RESUME_MM : 0;
    if (extra > 1000) extra = 1000;
    // Initial open-loop range: 65% near the hold band, up to 85% at distance.
    // These are duty percentages, not calibrated wheel speeds.
    double base = 65 + extra * .02;
    double turn = fabs(x - .5) < .04 ? 0 : (x - .5) / .3;
    if (turn < -1) turn = -1;
    if (turn > 1) turn = 1;
    *left = (unsigned)lround(base * (turn < 0 ? 1 + turn : 1));
    *right = (unsigned)lround(base * (turn > 0 ? 1 - turn : 1));
    // Avoid commanding a weak, stalled inner wheel during moderate turns.
    // A full turn can still stop one side completely.
    if (*left && *left < 50) *left = 50;
    if (*right && *right < 50) *right = 50;
}

static void follow_worker(void *unused)
{
    (void)unused;
    follow_control_t control = {.holding = true};
    uint32_t last_target_ms = 0;
    bool had_target = false;
    while (enabled()) {
        // Camera I/O can block; PWM and its watchdog run in another task.
        const char *error = NULL;
        int64_t began = esp_timer_get_time();
        cJSON *payload = grove_camera_detect(&error);
        camera_target_t target = {0};
        bool found = payload && camera_target(payload, &target);
        bool camera_ok = payload != NULL;
        cJSON_Delete(payload);
        if (!enabled()) break;
        cache_target(found ? &target : NULL);
        unsigned mm = found && !target.clipped ? camera_distance_mm(&target) : 0;
        atomic_store(&s_distance, mm);
        atomic_store(&s_x_percent, found ? (int)(target.x * 100) : -1);
        uint32_t at = (uint32_t)(esp_timer_get_time() / 1000);
        if (had_target && (uint32_t)(at - last_target_ms) > L298N_FOLLOW_FRESH_MS) {
            control.hits = 0; control.holding = true;
        }
        if (found && mm) { had_target = true; last_target_ms = at; }
        follow_state_t state;
        if (!camera_ok) { state = CAMERA_ERROR; control.hits = 0; control.holding = true; }
        else if (found && target.clipped) { state = BOX_CLIPPED; control.hits = 0; control.holding = true; }
        else state = decide(&control, found, target.x, mm, (esp_timer_get_time() - began) / 1000);
        atomic_store(&s_state, state);
        if (!atomic_load(&s_preview)) {
            unsigned left = 0, right = 0;
            if (state == FORWARD || state == LEFT || state == RIGHT) wheel_goals(target.x, mm, &left, &right);
            if (l298n_motor_follow_drive(s_a_left ? left : right, s_a_left ? right : left) != ESP_OK) {
                atomic_store(&s_state, MOTOR_ERROR);
                break;
            }
        }
        // Yield briefly, then sample again independently of motor timing.
        vTaskDelay(pdMS_TO_TICKS(20) + 1);
    }
    if (!atomic_load(&s_enabled)) atomic_store(&s_state, OFF);
    else if (!lease_valid()) atomic_store(&s_state, LINK_TIMEOUT);
    else if (!l298n_motor_follow_active()) atomic_store(&s_state, MOTOR_ERROR);
    l298n_motor_follow_end();
    atomic_store(&s_enabled, false);
    atomic_store(&s_running, false);
    vTaskDeleteWithCaps(NULL);
}

static esp_err_t start_session(bool network_lease, bool preview)
{
    unsigned generation = atomic_load(&s_stop_generation);
    bool expected = false;
    if (!atomic_compare_exchange_strong(&s_running, &expected, true)) {
        if (network_lease && preview == atomic_load(&s_preview) && person_follow_remote_heartbeat()) return ESP_OK;
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = l298n_motor_follow_begin();
    if (err != ESP_OK && network_lease) {
        l298n_motor_test_stop();
        // A manual pulse is at most 60 ms. Never wait for camera/I2C here.
        for (unsigned i = 0; i < 10 && err != ESP_OK; i++) {
            vTaskDelay(pdMS_TO_TICKS(10) + 1);
            err = l298n_motor_follow_begin();
        }
    }
    if (err != ESP_OK) { atomic_store(&s_running, false); return err; }
    load_calibration();
    atomic_store(&s_state, CHECKING);
    atomic_store(&s_distance, 0);
    atomic_store(&s_x_percent, -1);
    atomic_store(&s_network_lease, network_lease);
    atomic_store(&s_preview, preview);
    cache_target(NULL);
    atomic_store(&s_heartbeat_ms, (uint32_t)(esp_timer_get_time() / 1000));
    l298n_motor_follow_require_lease(network_lease);
    atomic_store(&s_enabled, true);
    atomic_store(&s_running, true);
    if (generation != atomic_load(&s_stop_generation)) {
        atomic_store(&s_enabled, false);
        l298n_motor_follow_end();
        atomic_store(&s_running, false);
        return ESP_ERR_INVALID_STATE;
    }
    if (xTaskCreateWithCaps(follow_worker, "person_follow", 8192, NULL, 4, NULL,
                           MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        atomic_store(&s_running, false);
        atomic_store(&s_enabled, false);
        atomic_store(&s_state, OFF);
        l298n_motor_follow_end();
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t person_follow_start(bool network_lease) { return start_session(network_lease, false); }
esp_err_t person_follow_preview_start(void) { return start_session(true, true); }

esp_err_t person_follow_calibrate(double distance_m, const char **error)
{
    *error = NULL;
    if (!enabled() || !atomic_load(&s_preview)) { *error = "Start motor-off Preview before calibrating"; return ESP_ERR_INVALID_STATE; }
    int profile; unsigned width;
    bool valid = calibration_sample(&profile, &width);
    person_follow_stop(); // Saving calibration can never trigger movement.
    if (!valid) { *error = "Calibration needs a fresh, fully visible box"; return ESP_ERR_INVALID_STATE; }
    double k = distance_m * width / 1000000.0;
    if (!isfinite(distance_m) || distance_m < .25 || distance_m > 5 || k < .000001 || k > 5) {
        *error = "Use a measured distance from 0.25 to 5 m"; return ESP_ERR_INVALID_STATE;
    }
    char text[32]; snprintf(text, sizeof(text), "%.6f", k);
    if (!config_set_str(profile_keys[profile], text)) { *error = "Could not save camera calibration"; return ESP_FAIL; }
    atomic_store(&s_k_micros[profile], (unsigned)lround(k * 1000000));
    return ESP_OK;
}

bool person_follow_console_command(const char *line)
{
    bool recognized = !strcmp(line, "follow") || !strcmp(line, "follow_start")
        || !strcmp(line, "follow_stop") || !strcmp(line, "motor_stop")
        || !strncmp(line, "follow_label=", 13) || !strncmp(line, "follow_a_left=", 14)
        || !strncmp(line, "follow_mirror=", 14);
    if (!recognized) return false;
    const char *error = NULL;
    if (!strcmp(line, "follow_stop") || !strcmp(line, "motor_stop")) {
        person_follow_stop();
        if (!strcmp(line, "motor_stop")) return false; // Preserve @motor reply too.
    } else if (!strcmp(line, "follow_start")) {
        if (person_follow_start(false) != ESP_OK) error = "motor busy, unavailable, or task could not start";
    } else if (strcmp(line, "follow")) {
        if (atomic_load(&s_running)) error = "stop following before changing configuration";
        else if (!strncmp(line, "follow_label=", 13)) {
            const char *label = line + 13;
            if (strlen(label) >= sizeof(s_label)) error = "label too long";
            else strcpy(s_label, label);
        } else {
            const char *value = line + 14;
            if (strcmp(value, "0") && strcmp(value, "1")) error = "expected 0 or 1";
            else if (!strncmp(line, "follow_a_left=", 14)) s_a_left = *value == '1';
            else s_mirror = *value == '1';
        }
    }
    printf("@follow {\"ok\":%s,\"enabled\":%s,\"running\":%s,\"state\":\"%s\",\"distance_mm\":%d,"
           "\"x_percent\":%d,\"distance_source\":\"camera_box\",\"stop_mm\":500,\"resume_mm\":600,\"a_left\":%s,\"mirror\":%s%s%s%s}\n",
           error ? "false" : "true", enabled() ? "true" : "false", atomic_load(&s_running) ? "true" : "false",
           state_names[atomic_load(&s_state)], atomic_load(&s_distance), atomic_load(&s_x_percent),
           s_a_left ? "true" : "false", s_mirror ? "true" : "false",
           error ? ",\"error\":\"" : "", error ? error : "", error ? "\"" : "");
    return true;
}
