/* hidin.h - BASIC KEY / MOUSE, protocol frame 2E (CAPS3 0020).
 * Bluetooth (or USB) keyboards and mice via evdev. GPL-2.0-or-later. */
#ifndef AVB_HIDIN_H
#define AVB_HIDIN_H
#include <stdint.h>

#define HIDIN_QMAX 32

void hidin_init(void);                 /* AVB_HID=off: never; AVB_HID_DIR moves the evdev folder */
void hidin_shutdown(void);

/* Word 3 of every KEY and MOUSE answer (REV-21, 1 Dec 2026; was always 0, so old programs are unaffected):
 * bit 0 a keyboard is connected, bit 1 a mouse is connected. Capabilities and bus, any brand: USB and
 * Bluetooth only (not the Pi's vc4-hdmi CEC input); a keyboard+mouse node without LEDs (MX Master 3)
 * counts as a mouse only. */
#define HIDIN_HAVE_KBD   0x0001
#define HIDIN_HAVE_MOUSE 0x0002

/* KEY: out = code (CoCo ASCII, 0 if empty), remaining, modifiers, connected flags.
 * Modifiers: bit 0 Shift, 1 Ctrl, 2 Alt, 3 Caps Lock (held/state). */
void hidin_key(int16_t out[4]);

/* MOUSE (1 Dec 2026 layout; a deliberate breaking renumber before release):
 *   HIDIN_MOUSE_255    bare MOUSE   x y 0-255 (clamped), buttons, flags
 *   HIDIN_MOUSE_63     MOUSE 0      x y 0-63, buttons, flags (the old bare MOUSE)
 *   HIDIN_MOUSE_CENTER MOUSE 1      recenter (128,128 = 32,32), clear deltas, reply like HIDIN_MOUSE_255
 *   HIDIN_MOUSE_DELTA  MOUSE 2      dx dy since the last delta read (signed, then cleared), buttons, flags
 * Buttons: bit 0 left, 1 right, 2 middle. The position is one value 0-510 (evdev REL units): 0-255 is
 * half of it, 0-63 an eighth, so the full travel is the same and 128 lines up with 32. */
/* Word 3 of every mouse answer is the connected flags (HIDIN_HAVE_*). */
enum { HIDIN_MOUSE_255 = 0, HIDIN_MOUSE_63 = 1, HIDIN_MOUSE_CENTER = 2, HIDIN_MOUSE_DELTA = 3 };
void hidin_mouse(unsigned part, int16_t out[4]);

#endif
