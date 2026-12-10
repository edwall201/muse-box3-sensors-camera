/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize L298N channel A and optional B, disabled. Call once at startup.
 * Remove the enabled channels' ENA/ENB jumpers; wire enables to their GPIOs. */
esp_err_t l298n_motor_init(void);
/* Application hook: initialize, optionally run once when TEST_ON_BOOT is set. */
void l298n_motor_start(void);
/* Nonblocking, both channels together: forward 1 s, disabled 100 ms, backward 1 s,
 * then disabled until another explicit request. Busy requests are rejected. */
esp_err_t l298n_motor_test_start(void);
/* Interrupt the worker's current wait and request a disabled bridge. */
esp_err_t l298n_motor_test_stop(void);
bool l298n_motor_busy(void);
/* Manual A/B direction (-1, 0, +1), bounded to 1..60 ms. No queued moves.
 * Both zero requests an immediate stop. Refreshes during a manual pulse
 * are accepted without queueing motion; a new pulse requires idle motors.
 * Each pulse expires in the motor task even if Wi-Fi/camera requests block. */
esp_err_t l298n_motor_remote_pulse(int channel_a, int channel_b, unsigned milliseconds);
/* Exclusive following session; manual tests are rejected until end completes.
 * Pulses are forward-only per channel and expire in the motor worker, independent
 * of camera/I2C latency. Stop cancels the session; end releases its reservation. */
esp_err_t l298n_motor_follow_begin(void);
esp_err_t l298n_motor_follow_pulse(bool channel_a, bool channel_b);
bool l298n_motor_follow_active(void);
bool l298n_motor_follow_pulsing(void);
void l298n_motor_follow_end(void);
/* USB: >motor, >motor_test, >motor_stop. Replies use @motor JSON. */
bool l298n_motor_console_command(const char *line);

#ifdef __cplusplus
}
#endif
