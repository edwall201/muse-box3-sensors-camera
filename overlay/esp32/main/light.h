/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <stdbool.h>
#include "cJSON.h"

/* External light on one GPIO, PMOD1 IO7 (GPIO38) by default: an LED through a
 * series resistor, or the input of a relay module that switches the lamp. The
 * pin only signals; it never powers the lamp. The light is off at start-up. */
void light_init(void);
bool light_is_on(void);
/* Returns false before light_init() or when the GPIO cannot be driven. */
bool light_set(bool on);

/* light.read: {"ok": true, "payload": {"on": bool, "gpio": n}}. */
cJSON *light_read_command(void);
/* light.set: requires {"on": bool}; answers like light.read, or with
 * {"ok": false, "error": {code, message}} for a missing or non-boolean "on". */
cJSON *light_set_command(const cJSON *params);
/* >light, >light=on, >light=off on the USB console; prints @light {...}. */
bool light_console_command(const char *line);
