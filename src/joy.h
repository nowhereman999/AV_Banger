/* 1.4 USB gamepads for BASIC JOY / protocol frame 1A (CAPS2 8000). SPDX-License-Identifier: GPL-2.0-or-later
 * The Pi reads Linux evdev gamepads (src/joy_linux.c); the travel host uses SDL game controllers
 * (tools/avb_host/joy_sdl.c). Both fill the same four signed words. */
#ifndef AVB_JOY_H
#define AVB_JOY_H
#include <stdint.h>
#define JOY_MAX 4
void joy_init(void);              /* start looking for pads (AVB_JOY=off: never) */
void joy_shutdown(void);
/* pad n (0-3), part 0: x y buttons dpad; 1: rx ry ltrigger rtrigger; 2: pads count 0 0.
 * Sticks -127..127 (up / left negative), triggers 0-255, buttons bit 0 A/south .. bit 14 right stick click
 * (or the joystick's trigger button 0 .. button 15), dpad 1 up 2 down 4 left 8 right.
 * REV-13 part 3 (the speed rides in bits 8-15 of `part`, 0 = 8): dx dy (steps -speed..speed: stick with a dead zone, d-pad = a full
 * step), buttons pressed since the last part-3 read (cleared by it), buttons held.
 * Returns 1 when filled; 0 = no pad n (out = 8000 0000 0000 0000, as for an unanswered question). */
int  joy_read(unsigned n, unsigned part, int16_t out[4]);
unsigned joy_count(void);
#endif
