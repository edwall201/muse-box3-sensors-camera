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
/* Continuous manual control. Refresh held directions before 500 ms expires.
 * Speed level 20..100 maps to 65..100% running duty, with a 100 ms startup
 * boost. Reversals ramp to zero, then leave both bridges off for 20 ms.
 * Zero/zero stops immediately and acknowledges a previous timeout/fault;
 * a timed-out session rejects further motion until this stop is received. */
#define L298N_REMOTE_FRESH_MS 500U
esp_err_t l298n_motor_remote_drive(int channel_a, int channel_b, unsigned speed);
int l298n_motor_remote_duty(unsigned channel);
/* Exclusive following session; manual tests are rejected until end completes.
 * Stop cancels the session; end releases its reservation. The bounded pulse API
 * is retained for diagnostics; automatic following uses the PWM goals below. */
esp_err_t l298n_motor_follow_begin(void);
esp_err_t l298n_motor_follow_pulse(bool channel_a, bool channel_b);
bool l298n_motor_follow_active(void);
bool l298n_motor_follow_pulsing(void);
/* Forward-only automatic PWM goals, 0..85 percent per side. Each wheel gets
 * a bounded 100 ms full-duty boost when starting, then slews to its goal.
 * A zero goal stops that wheel immediately. A dedicated 20 ms loop stops
 * independently if no camera goal arrives for 1500 ms. */
#define L298N_FOLLOW_FRESH_MS 1500U
#define L298N_PWM_HZ 20000U
#define L298N_FOLLOW_MAX_DUTY 85U
#define L298N_FOLLOW_START_MS 100U
esp_err_t l298n_motor_follow_drive(unsigned channel_a_percent, unsigned channel_b_percent);
void l298n_motor_follow_require_lease(bool required);
void l298n_motor_follow_heartbeat(void);
bool l298n_motor_follow_stale(void);
unsigned l298n_motor_duty(unsigned channel);
void l298n_motor_follow_end(void);
/* USB: >motor, >motor_test, >motor_stop. Replies use @motor JSON. */
bool l298n_motor_console_command(const char *line);

#ifdef __cplusplus
}
#endif
