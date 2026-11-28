// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>

/* Phone push notifications through ntfy (https://ntfy.sh, or a self-hosted
 * server). Subscribe to a topic in the ntfy app, then set the same topic on
 * the USB console; it is kept in NVS, never in the firmware or the repo:
 *   >notify_topic=<topic>    1-64 of A-Z a-z 0-9 _ -; empty turns pushes off
 *   >notify_server=<url>     https:// server, default https://ntfy.sh
 *   >notify_photo=1          attach a fresh camera photo (0 turns it off)
 *   >notify_test             send one push now
 *   >notify                  print the settings and the last result
 * A topic works like a password: anyone who knows it can read the pushes. */

/* Someone arrived: one push, sent from its own task so the caller never
 * waits. Ignored with no topic, within a minute of the last push, while one
 * is being sent, or when memory is short of the control link's reserve. */
void notify_arrival(void);

bool notify_console_command(const char *line);
