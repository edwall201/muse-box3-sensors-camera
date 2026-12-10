/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include <setjmp.h>
#include "l298n_motor.c"

enum scenario { CAMERA_BLOCKED, HEALTHY, STOP_NOW, LOST_APP, PWM_ERROR, STOP_BOOST, ZERO_BOOST, ONE_STOP };
static enum scenario scenario;
static unsigned clock_ms, pending, next_frame, next_heartbeat, transitions, timer_configs, pwm_configs;
static unsigned direction_writes, first_direction_writes, first_off, positive_updates;
static unsigned raw[8], previous[8];
static uint64_t clock_base;
static int gpio[49], pwm_gpio[8], fail_channel;
static void (*task_fn)(void *);
static jmp_buf idle;

int64_t esp_timer_get_time(void) { return (int64_t)(clock_base + clock_ms) * 1000; }
int gpio_config(const gpio_config_t *c) { (void)c; return ESP_OK; }
int gpio_set_level(int pin, uint32_t value)
{
    if (pin != ENA && pin != ENB) {
        assert(!raw[6] && !raw[7]); // Never change direction with a powered bridge.
        direction_writes++;
    }
    gpio[pin] = value; return ESP_OK;
}
int ledc_timer_config(const ledc_timer_config_t *c)
{
    assert(c->speed_mode == 0 && c->timer_num == 2 && c->freq_hz == 20000 && c->duty_resolution == 10);
    timer_configs++; return ESP_OK;
}
int ledc_channel_config(const ledc_channel_config_t *c)
{
    assert(c->channel >= 6 && c->channel <= 7 && c->timer_sel == 2 && !c->duty);
    assert(c->gpio_num == (c->channel == 6 ? ENA : ENB));
    pwm_gpio[c->channel] = c->gpio_num; pwm_configs++; return ESP_OK;
}
int ledc_set_duty(int mode, int channel, uint32_t duty)
{
    assert(mode == 0 && channel >= 6 && channel <= 7 && duty <= 1023);
    if (duty && scenario == PWM_ERROR && channel == fail_channel && clock_ms >= 100) return ESP_FAIL;
    if (duty) {
        for (unsigned i = 0; i < CHANNEL_COUNT; i++) {
            assert(gpio[channels[i].first] == !channels[i].inverted);
            assert(gpio[channels[i].second] == channels[i].inverted);
        }
        if (!first_direction_writes) first_direction_writes = direction_writes;
        if (scenario == HEALTHY) assert(direction_writes == first_direction_writes);
        if (!raw[channel]) transitions++;
        // Only a stopped wheel may jump to full duty. Subsequent increases
        // slew by at most 2 percentage points per 20 ms tick.
        if (!raw[channel]) assert(duty == 1023);
        else if (duty > raw[channel]) assert(duty - raw[channel] <= 22);
        if (scenario == HEALTHY && clock_ms >= 20 && clock_ms < 120) assert(duty == 1023);
        if (scenario == HEALTHY && clock_ms == 120) assert(duty < 1023);
        if (scenario == HEALTHY && clock_ms >= 500) assert(duty <= 85 * 1023 / 100);
        positive_updates++;
    }
    previous[channel] = raw[channel]; raw[channel] = duty;
    gpio[pwm_gpio[channel]] = duty != 0;
    if (!duty && previous[channel] && !first_off) first_off = clock_ms;
    return ESP_OK;
}
int ledc_update_duty(int mode, int channel) { assert(!mode && channel >= 6 && channel <= 7); return ESP_OK; }
int xTaskCreateWithCaps(void (*fn)(void *), const char *n, unsigned stack, void *arg,
                        unsigned priority, TaskHandle_t *out, unsigned caps)
{
    (void)n; (void)stack; (void)arg; (void)priority; (void)caps;
    task_fn = fn; *out = (void *)1; return pdPASS;
}
int xTaskNotify(TaskHandle_t handle, uint32_t bits, int action)
{
    assert(handle == (void *)1 && action == eSetBits); pending |= bits; return pdPASS;
}
int xTaskNotifyWait(uint32_t entry, uint32_t exit, uint32_t *bits, unsigned timeout)
{
    assert(!entry && exit == UINT32_MAX);
    if (timeout == portMAX_DELAY) {
        if (!pending) longjmp(idle, 1);
    } else {
        assert(timeout == 20); // Actual motor control keeps running without camera calls.
        if (!pending) clock_ms += timeout;
        if (scenario == HEALTHY && clock_ms >= 600 && clock_ms < 2000)
            assert(raw[6] && raw[7]); // No stop/read/pulse gaps between camera updates.
        if (scenario == HEALTHY && clock_ms >= next_heartbeat) {
            l298n_motor_follow_heartbeat(); next_heartbeat += 200;
        }
        if (scenario == HEALTHY && clock_ms < 200)
            assert(l298n_motor_follow_drive(85, 85) == ESP_OK); // Refresh cannot extend boost.
        if ((scenario == HEALTHY || scenario == LOST_APP) && clock_ms >= next_frame && l298n_motor_follow_active()) {
            unsigned a = scenario == HEALTHY && clock_ms >= 800 && clock_ms < 1200 ? 30 : 60;
            unsigned b = scenario == HEALTHY && clock_ms >= 1200 && clock_ms < 1600 ? 30 : 60;
            assert(l298n_motor_follow_drive(a, b) == ESP_OK); next_frame += 400;
        }
        if (scenario == STOP_NOW && clock_ms >= 300) l298n_motor_test_stop();
        if (scenario == STOP_BOOST && clock_ms >= 60) l298n_motor_test_stop();
        if (scenario == ZERO_BOOST && clock_ms >= 60 && clock_ms < 200)
            assert(l298n_motor_follow_drive(0, 0) == ESP_OK);
        if (scenario == ZERO_BOOST && clock_ms >= 200) l298n_motor_follow_end();
        if (scenario == ONE_STOP && clock_ms >= 60 && clock_ms < 200) {
            if (clock_ms >= 80) assert(!raw[6] && raw[7]);
            assert(l298n_motor_follow_drive(0, 85) == ESP_OK);
        }
        if (scenario == ONE_STOP && clock_ms >= 200) l298n_motor_follow_end();
        if ((scenario == CAMERA_BLOCKED || scenario == HEALTHY) && clock_ms >= 2200) l298n_motor_follow_end();
        assert(clock_ms <= 2240); // A broken watchdog or task loop must fail deterministically.
    }
    *bits = pending; pending = 0;
    return *bits ? pdTRUE : pdFALSE;
}
static void run_task(void) { if (!setjmp(idle)) task_fn(NULL); }
static void run(enum scenario which, uint64_t base)
{
    scenario = which; clock_base = base; clock_ms = pending = 0;
    next_frame = 400; next_heartbeat = 200;
    transitions = first_off = direction_writes = first_direction_writes = positive_updates = 0;
    assert(l298n_motor_follow_begin() == ESP_OK);
    l298n_motor_follow_require_lease(which == HEALTHY || which == LOST_APP);
    assert(l298n_motor_follow_drive(86, 10) == ESP_ERR_INVALID_ARG);
    assert(l298n_motor_follow_drive(10, 86) == ESP_ERR_INVALID_ARG);
    assert(l298n_motor_follow_drive(85, 85) == ESP_OK);
    assert(l298n_motor_remote_pulse(1, 1, 60) == ESP_ERR_INVALID_STATE);
    run_task();
    assert(!raw[6] && !raw[7] && !l298n_motor_duty(0) && !l298n_motor_duty(1));
    if (which == CAMERA_BLOCKED || which == LOST_APP) assert(first_off > 1500 && first_off <= 1520);
    if (which == HEALTHY) assert(first_off == 2200 && transitions == 2 && positive_updates > 100);
    if (which == STOP_NOW) assert(first_off >= 300 && first_off <= 320);
    if (which == STOP_BOOST || which == ZERO_BOOST || which == ONE_STOP) assert(first_off == 60);
    if (which == PWM_ERROR) assert(first_off >= 100 && first_off <= 120);
    if (which == LOST_APP || which == STOP_NOW || which == STOP_BOOST || which == PWM_ERROR) {
        assert(!l298n_motor_follow_active());
        l298n_motor_follow_heartbeat(); // A late heartbeat does not re-arm a stopped session.
        assert(l298n_motor_follow_drive(60, 60) == ESP_ERR_INVALID_STATE);
    }
    l298n_motor_follow_end(); run_task(); assert(!l298n_motor_busy());
}
int main(void)
{
    assert(l298n_motor_init() == ESP_OK);
    assert(timer_configs == 1 && pwm_configs == 2 && !raw[6] && !raw[7]);
    run(CAMERA_BLOCKED, 0);
    run(HEALTHY, 0);
    run(STOP_NOW, 0);
    run(STOP_BOOST, 0);
    run(ZERO_BOOST, 0);
    run(ONE_STOP, 0);
    run(LOST_APP, 0);
    fail_channel = 6; run(PWM_ERROR, 0);
    fail_channel = 7; run(PWM_ERROR, 0);
    run(CAMERA_BLOCKED, UINT32_MAX - 500ULL); // Watchdogs survive the millisecond clock wrapping.
    puts("PASS startup boost, continuous PWM, slew limits, independent watchdogs, STOP during boost, GPIO failure and clock wrap");
}
