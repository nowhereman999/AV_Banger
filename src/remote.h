/* remote.h - BASIC REMOTE / RM, protocol frame 2F (CAPS3 0040).
 * Presses from a BLE remote-style pad (arrow keys + Select/OK/Enter, no
 * QWERTY letters, no analog stick). Implemented in src/joy_linux.c, which
 * already claims those devices as JOY pads. GPL-2.0-or-later. */
#ifndef AVB_REMOTE_H
#define AVB_REMOTE_H
#include <stdint.h>

#define REMOTE_QMAX 32

/* REMOTE: out = linux KEY_* code (0 if empty), remaining, 0, connected remotes.
 * Presses only (evdev value 1); auto-repeat and releases are ignored.
 * Queue length 32, drop oldest. 0 connected remotes => 0 0 0 0. */
void remote_read(int16_t out[4]);

#endif
