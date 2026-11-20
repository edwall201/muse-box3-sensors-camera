// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include "cJSON.h"

#define BOX3_DEVICE_MODEL_ID "muse-gadget-espressif-box-3"
#define BOX3_DEVICE_MODEL_NAME "Espressif ESP32-S3-BOX-3"

#ifdef __cplusplus
extern "C" {
#endif
cJSON *box3_device_guide_command(void);
bool box3_device_console_command(const char *line);
#ifdef __cplusplus
}
#endif
