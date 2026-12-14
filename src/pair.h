/* pair.h - BASIC PAIR / protocol frame 2A (CAPS3 0008): Bluetooth pairing window,
 * list, forget, passkey/PIN prompts (statuses 6-9), and found-device confirm
 * (status 10: PAIR YES bonds, PAIR NO skips that address and keeps scanning). */
#ifndef AVB_PAIR_H
#define AVB_PAIR_H
#include <stdint.h>

#define PAIR_ST_IDLE      0
#define PAIR_ST_LISTENING 1
#define PAIR_ST_PAIRED    2
#define PAIR_ST_TIMEOUT   3
#define PAIR_ST_NOBT      4
#define PAIR_ST_NOENT     5
#define PAIR_ST_PIN       6  /* type this code on the device (DisplayPinCode / DisplayPasskey) */
#define PAIR_ST_CONFIRM   7  /* numeric confirm: PAIR YES / PAIR NO */
#define PAIR_ST_NEEDPIN   8  /* device wants a host PIN: PAIR PIN n */
#define PAIR_ST_FAILED    9  /* pairing failed (rejected or auth error) */
#define PAIR_ST_FOUND    10  /* found a candidate: show the name, PAIR YES / PAIR NO */

/* Type filter bits for kind 00 (plain PAIR = any). Keyboard or mouse may both
 * be set for a combo device. */
#define PAIR_FILTER_KBD   0x01
#define PAIR_FILTER_MOUSE 0x02
#define PAIR_FILTER_PAD   0x04
#define PAIR_FILTER_KEYS  (PAIR_FILTER_KBD | PAIR_FILTER_MOUSE)
#define PAIR_FILTER_ANY   (PAIR_FILTER_KBD | PAIR_FILTER_MOUSE | PAIR_FILTER_PAD)

#define PAIR_WINDOW_SEC   60
#define PAIR_STICKY_HOLD_SEC 8  /* bare PAIR keeps reporting status 2 this long */
#define PAIR_NAME_CHARS   16
#define PAIR_MAX_DEV      64

void pair_init(void);
void pair_shutdown(void);

/* Bare PAIR / PAIR KEYBOARD / PAIR MOUSE / PAIR PAD / PAIR KEYS: open a 60 s
 * window when idle (or after a consumed result); if a window is open, only
 * report. Returns immediately: probe/load/start run on pair_thread. filter 0
 * is treated as ANY (and, while sticky status 2 is held, only reports 2).
 * A non-zero filter (KEYBOARD/MOUSE/PAD/KEYS) clears sticky 2 and opens.
 * *nw is 4, or 16 when status is 10 (name packed in the extra words).
 * Statuses 6-8 and 10 stay until resolved or the window ends. */
void pair_cmd(int16_t out[16], unsigned *nw, unsigned filter);

/* PAIR i: i 0 = summary (status, count, 0, 0) in the first four words, *nw = 4;
 * i 1-64 = one device, 16 words. REV-21: answered from an in-memory list the pair thread keeps fresh
 * (no bluetoothctl on the caller's thread; microseconds, not the 2.2 s it took live). */
void pair_list(unsigned i, int16_t out[16], unsigned *nw);

/* PAIR FORGET i (1-64). Four words: status, 0, count after, 0. REV-21: live, the answer comes at once and
 * the pair thread runs bluetoothctl remove afterwards (a failure is logged). */
void pair_forget(unsigned i, int16_t out[4]);

/* PAIR YES / PAIR NO: status 7 (numeric confirm) or status 10 (found name).
 * PAIR PIN n (status 8, n is 0-999999). Four words: the resulting status
 * (and seconds / digits when still in 6-8). */
void pair_yes(int16_t out[4]);
void pair_no(int16_t out[4]);
void pair_pin(unsigned long pin, int16_t out[4]);

/* Called when joy or hid claims an evdev node. If EVIOCGUNIQ or EVIOCGPHYS
 * matches the address offered by PAIR YES, publish status 2 and queue
 * background trust+connect. Safe to call from the joy/hid threads. */
void pair_hid_claimed(const char *uniq, const char *phys, const char *name);

/* REV-21: the HID devices changed (hidin add/remove): reload the paired-list cache soon. Safe anywhere. */
void pair_list_changed(void);

/* RESET line: close an open pairing window and drop sticky status.
 * Does not forget or disconnect already-paired devices (including the SHIELD).
 * REV-21: returns at once; the pair thread stops discovery, and a window start that is still in progress
 * sees the close and does not start (or stops) discovery. */
void pair_on_reset(void);

#endif
