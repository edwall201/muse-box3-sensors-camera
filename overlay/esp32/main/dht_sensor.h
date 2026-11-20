/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include "cJSON.h"

/* Poll the external DHT11 on BOX-3 PMOD2 IO1 (GPIO13) in the background. */
void dht_sensor_init(void);
cJSON *dht_sensor_command(void);
