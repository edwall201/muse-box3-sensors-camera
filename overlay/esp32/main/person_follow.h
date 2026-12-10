/* SPDX-License-Identifier: Apache-2.0 */
#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "cJSON.h"
/* Explicit start only. Network starts require a heartbeat every 1500 ms;
 * expired heartbeats never restart the controller. USB starts are standalone. */
esp_err_t person_follow_start(bool network_lease);
esp_err_t person_follow_preview_start(void);
esp_err_t person_follow_calibrate(double distance_m, const char **error);
void person_follow_stop(void);
bool person_follow_enabled(void);
bool person_follow_remote_heartbeat(void);
bool person_follow_camera_in_use(void);
cJSON *person_follow_status(void);
/* Opt-in USB controller; never starts motion at boot. */
bool person_follow_console_command(const char *line);
