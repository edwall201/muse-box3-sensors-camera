// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>

/* A small web page on the home network: a photo on demand, a near-live view
 * (one photo after another, a few seconds each), presence with recent
 * arrivals and departures, and the sensor readings. It answers at
 * http://<BOX-3 address>/ with HTTP Basic authentication, user "box3" and a
 * password set on the USB console and kept in NVS:
 *   >web_password=<8-64 characters, no ':'>   starts it; empty stops it
 *   >web                                      prints the address
 * Plain HTTP: the password and photos cross the home network unencrypted,
 * so use it only on a network you trust. */
void web_console_start(void);

bool web_console_console_command(const char *line);
