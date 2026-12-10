/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include <setjmp.h>
#include "l298n_motor.c"

static int levels[49], configs, create_fail, config_fail, calls;
static unsigned requested_mask, cancel_action;
static unsigned elapsed, pending, waits, cancel_wait, fail_enable, fail_channel;
static unsigned enables[CHANNEL_COUNT], began[CHANNEL_COUNT][2], ended[CHANNEL_COUNT][2];
static void (*worker)(void *);
static jmp_buf worker_idle;
static int pwm_gpio[8];
static int pwm_timer_fail;
int64_t esp_timer_get_time(void) { return (int64_t)elapsed * 1000; }
int ledc_timer_config(const ledc_timer_config_t *c) {
    assert(c->timer_num == 2 && c->freq_hz == 20000 && c->duty_resolution == 10); return pwm_timer_fail ? ESP_FAIL : ESP_OK;
}
int ledc_channel_config(const ledc_channel_config_t *c) {
    assert(c->channel >= 6 && c->channel <= 7 && c->timer_sel == 2 && c->duty == 0);
    pwm_gpio[c->channel] = c->gpio_num; return ESP_OK;
}
int ledc_set_duty(int mode, int channel, uint32_t duty) {
    assert(mode == 0 && channel >= 6 && channel <= 7 && duty <= 1023);
    return gpio_set_level(pwm_gpio[channel], duty != 0);
}
int ledc_update_duty(int mode, int channel) { assert(mode == 0 && channel >= 6 && channel <= 7); return ESP_OK; }
#if REMOTE_TEST
static int remote_a, remote_b;
#endif

int gpio_set_level(int pin, uint32_t value)
{
    calls++;
    unsigned index = 0;
    while (index < CHANNEL_COUNT && pin != channels[index].first && pin != channels[index].second
           && pin != channels[index].enable) index++;
    assert(index < CHANNEL_COUNT);
    const motor_channel_t channel = channels[index];
    if (pin == channel.enable && value) {
        if (index == fail_channel && fail_enable && enables[index] + 1 == fail_enable) {
            fail_enable = 0; return ESP_FAIL;
        }
        assert(levels[channel.enable] == 0 && enables[index] < 2);
        // All direction signals must be set before either side is enabled.
        for (unsigned i = 0; i < CHANNEL_COUNT; i++) {
#if REMOTE_TEST
            int direction = i ? remote_b : remote_a;
            assert(levels[channels[i].first] == (direction ? ((direction > 0) != channels[i].inverted) : 0));
            assert(levels[channels[i].second] == (direction ? ((direction < 0) != channels[i].inverted) : 0));
#else
            if (FOLLOW_TEST && !(requested_mask & (1U << i))) {
                assert(!levels[channels[i].first] && !levels[channels[i].second]);
                continue;
            }
            bool direction = (FOLLOW_TEST || enables[index] == 0) != channels[i].inverted;
            assert(levels[channels[i].first] == (direction ? 1 : 0));
            assert(levels[channels[i].second] == (direction ? 0 : 1));
#endif
        }
        began[index][enables[index]++] = elapsed;
    }
    if (pin == channel.enable && !value && levels[pin] == 1) ended[index][enables[index] - 1] = elapsed;
    if (pin != channel.enable) {
        for (unsigned i = 0; i < CHANNEL_COUNT; i++) assert(levels[channels[i].enable] != 1);
    }
    levels[pin] = (int)value;
    return ESP_OK;
}

int gpio_config(const gpio_config_t *config)
{
    configs++;
    uint64_t mask = 0;
    for (unsigned i = 0; i < CHANNEL_COUNT; i++) {
        assert(levels[channels[i].enable] == 0);
        mask |= (1ULL << channels[i].first) | (1ULL << channels[i].second) | (1ULL << channels[i].enable);
    }
    assert(config->pin_bit_mask == mask);
    return config_fail ? ESP_FAIL : ESP_OK;
}

int xTaskCreateWithCaps(void (*function)(void *), const char *name, unsigned stack,
                        void *argument, unsigned priority, TaskHandle_t *handle, unsigned caps)
{
    (void)name; (void)stack; (void)argument; (void)priority; (void)caps;
    if (create_fail) return pdFALSE;
    worker = function;
    *handle = (void *)1;
    return pdPASS;
}

int xTaskNotify(TaskHandle_t handle, uint32_t bits, int action)
{
    assert(handle == (void *)1 && action == eSetBits);
    pending |= bits;
    return pdPASS;
}

int xTaskNotifyWait(uint32_t entry, uint32_t exit, uint32_t *bits, unsigned timeout)
{
    assert(entry == 0 && exit == UINT32_MAX);
    if (timeout == portMAX_DELAY) {
        if (!pending) longjmp(worker_idle, 1);
    } else {
        waits++;
        if (waits == cancel_wait) {
            elapsed += timeout / 2;
            if (FOLLOW_TEST && cancel_action == 2) l298n_motor_follow_end();
            else if (FOLLOW_TEST) l298n_motor_test_stop();
            else pending |= STOP_BIT;
        } else if (!pending) elapsed += timeout;
    }
    *bits = pending;
    pending = 0;
    return *bits ? pdTRUE : pdFALSE;
}

static void run_worker(void)
{
    if (!setjmp(worker_idle)) worker(NULL);
    for (unsigned i = 0; i < CHANNEL_COUNT; i++) {
        assert(levels[channels[i].enable] == 0 && levels[channels[i].first] == 0 && levels[channels[i].second] == 0);
    }
    assert(l298n_motor_busy() == (FOLLOW_TEST && atomic_load(&s_follow)));
}

static void reset_cycle(void)
{
    elapsed = pending = waits = cancel_wait = fail_enable = fail_channel = 0;
    memset(enables, 0, sizeof(enables));
    memset(began, 0, sizeof(began));
    memset(ended, 0, sizeof(ended));
}

int main(void)
{
    (void)requested_mask;
#if BAD_PINS
    assert(l298n_motor_init() == ESP_ERR_INVALID_ARG && calls == 0);
#elif REMOTE_TEST
    assert(l298n_motor_remote_pulse(1, 1, 60) == ESP_ERR_INVALID_STATE);
    l298n_motor_start();
    assert(l298n_motor_remote_pulse(2, 1, 60) == ESP_ERR_INVALID_ARG);
    assert(l298n_motor_remote_pulse(1, 1, 61) == ESP_ERR_INVALID_ARG);
    assert(l298n_motor_remote_pulse(1, 1, 0) == ESP_ERR_INVALID_ARG);
    for (remote_a = -1; remote_a <= 1; remote_a++) {
        for (remote_b = -1; remote_b <= 1; remote_b++) {
            if (!remote_a && !remote_b) continue;
            for (unsigned cancel = 0; cancel <= 2; cancel++) {
                reset_cycle();
                assert(l298n_motor_remote_pulse(remote_a, remote_b, 60) == ESP_OK);
                assert(l298n_motor_test_start() == ESP_ERR_INVALID_STATE);
                assert(l298n_motor_follow_begin() == ESP_ERR_INVALID_STATE);
                assert(l298n_motor_remote_pulse(1, 1, 60) == ESP_OK); // No queued pulse.
                cancel_wait = cancel;
                run_worker();
                assert(!l298n_motor_busy());
                for (unsigned i = 0; i < CHANNEL_COUNT; i++) {
                    int direction = i ? remote_b : remote_a;
                    assert(enables[i] == (cancel != 1 && direction != 0));
                    if (enables[i]) assert(ended[i][0] - began[i][0] == (cancel == 2 ? 30 : 60));
                }
            }
        }
    }
    reset_cycle(); remote_a = remote_b = 1;
    assert(l298n_motor_remote_pulse(1, 1, 60) == ESP_OK);
    assert(l298n_motor_remote_pulse(0, 0, 60) == ESP_OK);
    run_worker(); assert(!enables[0] && !enables[1]);
    assert(l298n_motor_follow_begin() == ESP_OK);
    assert(l298n_motor_remote_pulse(1, 1, 60) == ESP_ERR_INVALID_STATE);
    l298n_motor_follow_end(); run_worker();
#elif FOLLOW_TEST
    l298n_motor_start();
    for (requested_mask = 1; requested_mask <= 3; requested_mask++) {
        for (cancel_action = 0; cancel_action <= 2; cancel_action++) {
            reset_cycle();
            assert(l298n_motor_follow_begin() == ESP_OK);
            assert(l298n_motor_test_start() == ESP_ERR_INVALID_STATE);
            assert(l298n_motor_follow_begin() == ESP_ERR_INVALID_STATE);
            assert(l298n_motor_follow_pulse(requested_mask & 1, requested_mask & 2) == ESP_OK);
            assert(l298n_motor_follow_pulse(true, true) == ESP_ERR_INVALID_STATE);
            if (cancel_action) cancel_wait = 1;
            run_worker();
            for (unsigned i = 0; i < CHANNEL_COUNT; i++) {
                assert(enables[i] == !!(requested_mask & (1U << i)));
                if (enables[i]) assert(ended[i][0] == (cancel_action ? 30 : 60));
            }
            if (cancel_action) assert(!l298n_motor_follow_active());
            l298n_motor_follow_end(); run_worker(); assert(!l298n_motor_busy());
        }
    }
    reset_cycle();
    assert(l298n_motor_follow_begin() == ESP_OK);
    assert(l298n_motor_follow_pulse(true, true) == ESP_OK);
    l298n_motor_test_stop(); run_worker();
    assert(!enables[0] && !enables[1]);
    l298n_motor_follow_end(); run_worker();
    for (unsigned channel = 0; channel < CHANNEL_COUNT; channel++) {
        reset_cycle(); requested_mask = 3; fail_channel = channel; fail_enable = 1;
        assert(l298n_motor_follow_begin() == ESP_OK);
        assert(l298n_motor_follow_pulse(true, true) == ESP_OK);
        run_worker(); assert(!l298n_motor_follow_active());
        l298n_motor_follow_end(); run_worker();
    }
#elif ON_BOOT
    l298n_motor_start();
    assert(l298n_motor_busy() && pending == START_BIT);
    run_worker();
    assert(elapsed == 2100);
    for (unsigned i = 0; i < CHANNEL_COUNT; i++) {
        assert(enables[i] == 2 && ended[i][0] - began[i][0] == 1000 && ended[i][1] - began[i][1] == 1000);
    }
    assert(!pending); // One cycle, never a repeating startup loop.
#else
    assert(l298n_motor_test_start() == ESP_ERR_INVALID_STATE);
    assert(l298n_motor_test_stop() == ESP_ERR_INVALID_STATE);
    config_fail = 1;
    assert(l298n_motor_init() == ESP_FAIL && levels[ENA] == 0);
    config_fail = 0; pwm_timer_fail = 1;
    assert(l298n_motor_init() == ESP_FAIL && !atomic_load(&s_ready) && levels[ENA] == 0);
    pwm_timer_fail = 0; create_fail = 1;
    assert(l298n_motor_init() == ESP_ERR_NO_MEM && levels[ENA] == 0);
    create_fail = 0;
    l298n_motor_start();
    assert(atomic_load(&s_ready) && levels[ENA] == 0);
    assert(!l298n_motor_busy() && !pending); // Default startup never moves.
    assert(l298n_motor_init() == ESP_OK);
    assert(l298n_motor_console_command("motor_test"));
    assert(l298n_motor_test_start() == ESP_ERR_INVALID_STATE); // No overlap.
    run_worker();
    for (unsigned i = 0; i < CHANNEL_COUNT; i++) {
        assert(enables[i] == 2 && began[i][0] == 0 && ended[i][0] == 1000);
        assert(began[i][1] == 1100 && ended[i][1] == 2100);
    }
    assert(elapsed == 2100);

    // Stop requests before start and during either direction/dead time.
    for (unsigned position = 0; position <= 3; position++) {
        reset_cycle();
        assert(l298n_motor_test_start() == ESP_OK);
        if (!position) assert(l298n_motor_test_stop() == ESP_OK);
        else cancel_wait = position;
        run_worker();
        for (unsigned i = 0; i < CHANNEL_COUNT; i++) assert(enables[i] == (position == 0 ? 0 : position == 3 ? 2 : 1));
    }
    for (unsigned channel = 0; channel < CHANNEL_COUNT; channel++) {
        for (unsigned position = 1; position <= 2; position++) {
            reset_cycle(); fail_channel = channel; fail_enable = position;
            assert(l298n_motor_test_start() == ESP_OK);
            run_worker();
            assert(enables[channel] == position - 1);
        }
    }
    assert(l298n_motor_console_command("motor") && l298n_motor_console_command("motor_stop"));
    assert(!l298n_motor_console_command("motor=forward"));
#endif
    puts("PASS L298N initialization, timing, direction ordering, cancellation and GPIO errors");
}
