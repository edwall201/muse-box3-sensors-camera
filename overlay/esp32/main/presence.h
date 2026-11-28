// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>

#include "cJSON.h"

/* Background presence watch with the model flashed on the Grove Vision AI V2.
 * Every 2 seconds, outside calls, one detection runs; someone has arrived
 * after two of the last three checks see an object scoring at least
 * CONFIG_HOMEHUB_BOX3_PRESENCE_MIN_SCORE (60), and has left
 * after 30 seconds without one. On arrival the screen wakes and, with
 * CONFIG_HOMEHUB_BOX3_PRESENCE_GREET, an idle home screen starts a Muse call
 * (at most once per cooldown; never for the first arrival after start-up). */
void presence_start(void);

/* The current state: {"camera", "present", "arrived_s", "last_seen_s",
 * "last_left_s", "events": [{"event": "arrived"|"left", "s"}]}, newest event
 * first, up to 10; times are seconds ago, null when unknown. */
cJSON *presence_status(void);

/* presence.read: {"ok": true, "payload": presence_status()}. */
cJSON *presence_command(void);

/* ">presence" on the USB console prints "@presence {...}" with the same payload. */
bool presence_console_command(const char *line);
