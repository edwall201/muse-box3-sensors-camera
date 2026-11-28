// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>

#include "cJSON.h"
#include "esp_err.h"

/* Grove Vision AI V2, XIAO 3.3V-side D4/SDA -> GPIO39,
 * D5/SCL -> GPIO21, GND -> GND. Both boards are USB powered.
 * Do not connect the Grove connector's 5V-side signals to ESP32 GPIOs. */
bool grove_camera_capture(char **jpeg_base64, const char **error);

/* Run the model flashed on the Grove once and return its results only,
 * no image: {"model", "count", "units", "objects": [{"label", "score", "x",
 * "y", "w", "h"}], optional "points" and "classifications", "inference_ms"}.
 * x and y are the box centre; units is "fraction" of the frame when the Grove
 * reports its resolution, else "pixels". The caller owns the result; NULL
 * with *error set on failure. */
cJSON *grove_camera_detect(const char **error);

/* For a background presence check: one detection without the model
 * description or a retry. *seen is true when any object scores at least
 * min_score (0-100). Never waits for the camera: ESP_ERR_INVALID_STATE while a
 * capture or detection holds it. The two commands above wait up to 5 seconds
 * for a presence check to finish before reporting "camera busy". */
esp_err_t grove_camera_presence(int min_score, bool *seen);

/* Optional USB diagnostics, asynchronous: >camera_test returns one photo,
 * >camera_detect one detection result. */
bool grove_camera_console_command(const char *line);
