/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include <setjmp.h>
#include "l298n_motor.c"

enum scenario { HOLD, SPEED, REVERSE, STOP_BOOST, LOST, LATE, PWM_ERROR, STOP_BEFORE_START, STOP_EPOCH, USB_STOP };
static enum scenario scenario;
static unsigned clock_ms, pending, next_command, first_off, first_on, both_off_at, direction_writes;
static unsigned raw[8], previous[8], pwm_gpio[8];
static uint64_t clock_base;
static int gpio[49], wanted_a, wanted_b, fail_channel;
static bool saw_reverse;
static void (*task_fn)(void *);
static jmp_buf idle;

int64_t esp_timer_get_time(void) { return (int64_t)(clock_base + clock_ms) * 1000; }
int gpio_config(const gpio_config_t *c) { (void)c; return ESP_OK; }
int gpio_set_level(int pin, uint32_t value)
{
    if (pin != ENA && pin != ENB) {
        assert(!raw[6] && !raw[7]); // Both bridges must be off for any direction change.
        direction_writes++;
    }
    gpio[pin] = value; return ESP_OK;
}
int ledc_timer_config(const ledc_timer_config_t *c)
{
    assert(c->timer_num == 2 && c->freq_hz == 20000 && c->duty_resolution == 10); return ESP_OK;
}
int ledc_channel_config(const ledc_channel_config_t *c)
{
    assert(c->channel >= 6 && c->channel <= 7 && c->timer_sel == 2 && !c->duty);
    pwm_gpio[c->channel] = c->gpio_num; return ESP_OK;
}
int ledc_set_duty(int mode, int channel, uint32_t duty)
{
    assert(!mode && channel >= 6 && channel <= 7 && duty <= 1023);
    if (duty && scenario == PWM_ERROR && fail_channel == channel && clock_ms >= 100) return ESP_FAIL;
    if (duty) {
        unsigned i = channel - 6;
        unsigned dir = (atomic_load(&s_manual_direction) >> (i * 2)) & 3U;
        assert(dir == 1 || dir == 2);
        bool forward = (dir == 1) != channels[i].inverted;
        assert(gpio[channels[i].first] == forward && gpio[channels[i].second] == !forward);
        if (!first_on) first_on = clock_ms;
        if (!raw[channel]) {
            assert(duty == 1023); // Full duty only when starting a stopped wheel.
            if (first_off) assert(clock_ms - both_off_at >= 20);
        } else if (duty > raw[channel]) assert(duty - raw[channel] <= 22);
        if (scenario == HOLD && clock_ms >= 500) {
            assert(duty == 82 * 1023 / 100);
            assert(!first_off); // Refreshes do not cause gaps or repeated boosts.
        }
        if (scenario == SPEED && clock_ms >= 500 && clock_ms < 800) assert(duty == 65 * 1023 / 100);
        if (scenario == SPEED && clock_ms >= 1200) assert(duty == 1023);
        if (scenario == REVERSE && dir == 2) saw_reverse = true;
    }
    previous[channel] = raw[channel]; raw[channel] = duty;
    if (!duty && previous[channel] && !first_off) first_off = clock_ms;
    if (!raw[6] && !raw[7]) both_off_at = clock_ms;
    return ESP_OK;
}
int ledc_update_duty(int mode, int channel) { assert(!mode && channel >= 6 && channel <= 7); return ESP_OK; }
int xTaskCreateWithCaps(void (*fn)(void *), const char *n, unsigned stack, void *arg,
                        unsigned priority, TaskHandle_t *out, unsigned caps)
{
    (void)n; (void)stack; (void)arg; (void)priority; (void)caps;
    task_fn = fn; *out = (void *)1; return pdPASS;
}
int xTaskNotify(TaskHandle_t task, uint32_t bits, int action)
{
    assert(task == (void *)1 && action == eSetBits); pending |= bits; return pdPASS;
}
int xTaskNotifyWait(uint32_t entry, uint32_t exit, uint32_t *bits, unsigned timeout)
{
    assert(!entry && exit == UINT32_MAX);
    if (timeout == portMAX_DELAY) {
        if (!pending) longjmp(idle, 1);
    } else {
        assert(timeout == 20);
        if (!pending) clock_ms += timeout;
        if ((scenario == HOLD || scenario == SPEED || scenario == REVERSE) && clock_ms >= next_command) {
            int a = scenario == REVERSE && clock_ms >= 600 ? -1 : wanted_a;
            int b = scenario == REVERSE && clock_ms >= 600 ? -1 : wanted_b;
            unsigned speed = scenario == SPEED ? (clock_ms < 800 ? 20 : 100) : 60;
            assert(l298n_motor_remote_drive(a, b, speed) == ESP_OK);
            next_command += 100;
        }
        if (scenario == LATE && clock_ms >= 520)
            assert(l298n_motor_remote_drive(1, 1, 60) == ESP_ERR_INVALID_STATE);
        if (scenario == USB_STOP && clock_ms >= 80) assert(l298n_motor_test_stop() == ESP_OK);
        unsigned end = scenario == REVERSE ? 2200 : 1800;
        if (((scenario == HOLD || scenario == SPEED || scenario == REVERSE) && clock_ms >= end) ||
            (scenario == STOP_BOOST && clock_ms >= 80) ||
            (scenario == STOP_BEFORE_START && clock_ms >= 20))
            assert(l298n_motor_remote_drive(0, 0, 60) == ESP_OK);
        assert(clock_ms <= 2240);
    }
    *bits = pending; pending = 0;
    return *bits ? pdTRUE : pdFALSE;
}
static void run_task(void) { if (!setjmp(idle)) task_fn(NULL); }
static void run(enum scenario which, uint64_t base)
{
    scenario = which; clock_base = base; clock_ms = pending = 0; next_command = 100;
    first_off = first_on = both_off_at = direction_writes = 0; saw_reverse = false;
    assert(l298n_motor_remote_drive(0, 0, 60) == ESP_OK);
    assert(l298n_motor_remote_drive(wanted_a, wanted_b, which == SPEED ? 20 : 60) == ESP_OK);
    // A concurrent stop can happen after the producer checked availability.
    // Its old published goal must remain invalid even if cancellation was reset.
    if (which == STOP_EPOCH) atomic_fetch_add(&s_manual_epoch, 1);
    assert(l298n_motor_test_start() == ESP_ERR_INVALID_STATE);
    assert(l298n_motor_follow_begin() == ESP_ERR_INVALID_STATE);
    assert(l298n_motor_remote_pulse(1, 1, 60) == ESP_ERR_INVALID_STATE);
    run_task();
    assert(!raw[6] && !raw[7] && !l298n_motor_busy() && !atomic_load(&s_manual));
    assert(!l298n_motor_remote_duty(0) && !l298n_motor_remote_duty(1));
    if (which == HOLD || which == SPEED || which == REVERSE || which == STOP_BOOST || which == STOP_BEFORE_START) {
        assert(!atomic_load(&s_manual_blocked)); // Normal release needs no extra re-arm handshake.
        assert(l298n_motor_remote_drive(wanted_a, wanted_b, 60) == ESP_OK);
        assert(l298n_motor_remote_drive(0, 0, 60) == ESP_OK);
        run_task(); // The next press is accepted; stop it before it can energize.
    }
    if (which == HOLD || which == SPEED) assert(first_off == 1800 && first_on == 40);
    if (which == REVERSE) assert(saw_reverse && first_off >= 1400);
    if (which == LOST || which == LATE) assert(first_off == 520);
    if (which == STOP_BOOST || which == USB_STOP) assert(first_on == 40 && first_off == 80);
    if (which == STOP_BEFORE_START) assert(!first_on && !first_off);
    if (which == STOP_EPOCH) assert(!first_on && !first_off);
    if (which == PWM_ERROR) assert(first_off == 100);
    if (which == LOST || which == LATE || which == PWM_ERROR || which == STOP_EPOCH || which == USB_STOP) {
        assert(l298n_motor_remote_drive(1, 1, 60) == ESP_ERR_INVALID_STATE);
        assert(!pending); // No late command can re-arm an expired session.
    }
}
int main(void)
{
    assert(l298n_motor_remote_drive(1, 1, 60) == ESP_ERR_INVALID_STATE);
    assert(l298n_motor_init() == ESP_OK);
    assert(l298n_motor_remote_drive(2, 1, 60) == ESP_ERR_INVALID_ARG);
    assert(l298n_motor_remote_drive(1, 1, 19) == ESP_ERR_INVALID_ARG);
    assert(l298n_motor_remote_drive(1, 1, 101) == ESP_ERR_INVALID_ARG);
    for (wanted_a = -1; wanted_a <= 1; wanted_a++)
        for (wanted_b = -1; wanted_b <= 1; wanted_b++)
            if (wanted_a || wanted_b) run(HOLD, 0);
    wanted_a = wanted_b = 1;
    run(SPEED, 0); run(REVERSE, 0); run(STOP_BOOST, 0); run(STOP_BEFORE_START, 0);
    run(STOP_EPOCH, 0);
    run(USB_STOP, 0);
    run(LOST, 0); run(LATE, 0);
    fail_channel = 6; run(PWM_ERROR, 0);
    fail_channel = 7; run(PWM_ERROR, 0);
    run(LOST, UINT32_MAX - 100ULL);
    assert(l298n_motor_remote_drive(0, 0, 60) == ESP_OK);
    assert(l298n_motor_follow_begin() == ESP_OK);
    assert(l298n_motor_remote_drive(1, 1, 60) == ESP_ERR_INVALID_STATE);
    l298n_motor_follow_end(); run_task(); assert(!l298n_motor_busy());
    puts("PASS continuous manual PWM, all directions, speed ramp, reversal dead time, STOP, watchdog, late commands and faults");
}
