// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>

/* Grove Vision AI V2, XIAO 3.3V-side D4/SDA -> GPIO39,
 * D5/SCL -> GPIO21, GND -> GND. Both boards are USB powered.
 * Do not connect the Grove connector's 5V-side signals to ESP32 GPIOs. */
bool grove_camera_capture(char **jpeg_base64, const char **error);

/* Optional USB diagnostic, asynchronous: >camera_test returns one photo. */
bool grove_camera_console_command(const char *line);
