# Meteor Defender

CoCo 1 32K BASIC game, 38400-baud mirror helper, native 1920x1080 HDMI.

## Install and play

Install METEOR.ZIP assets once on the Pi with `sudo bash install.sh`. It checks
SHA256SUMS, backs up replaced files and copies only this game's files to
/sbdata; no service restart. Bank42 and music202 are reserved by this demo.
The disk builder preserves MIRROR.BAS, MIRROR.BIN and MIRTEST.BAS unchanged.

```basic
DRIVE0,"M1R32"
RUN"MIRROR"
```

At OK, `RUN"METEOR"`. SPACE starts. Hold A/D to steer, release to stop.
Hold SPACE to fire again after the current laser ends. Q stops game audio
and returns to the text mirror. R retries at game over. Three misses end a
game; each hit gives10 points and each100 raises the wave (maximum9).
Q is the clean exit. After BREAK, `PRINT #-2,"STOP"` stops game audio.

The demo routes audio to HDMI and sets music volume to5/15; it does not
restore previous routing or volume. It requires a1080p display for the full
playfield. Artwork/audio stay on the Pi; the BASIC file is about2.6KB.

## Continuous animation

The Pi runs asteroid, laser and ship paths every display tick. BASIC sends
paths when objects spawn or steering changes, rather than short stepped
moves. WH/HT queries use actual renderer positions and pixel collisions.
A/D/SPACE/Q/R use KEYBUF bit tests at $0153/$0156/$0159/$0154. No INKEY$
or direct PIA writes occur in the BASIC game. On Color BASIC1.2, the quick
no-keys shortcut leaves KEYBUF stale after the final key is released. Before
PEEK, EXEC calls the full ROM keyboard routine via the $A000 vector, skipping
a recognized shortcut if present and checking the entry instruction. The
1.0/1.1/1.2/1.3 ROM entry layouts were inspected; hardware qualification is
still with the user's current ROM. The serial helper is unchanged; current METKEY input routine is described below.

Steering is checked between queries, after shooting/spawning, and during
score updates. Query results are saved before steering can issue another
serial command, preserving collision and position answers. Scores update only changed digit frames; shields update
only on damage. Digit extraction uses strings to avoid BASIC exponentiation
rounding. The title/game-over CLOCK keepalive remains once per second.

Rendering is continuous at the Pi's refresh rate; BASIC input/collision
polling is slower. This is still a small interpreted BASIC demonstration,
not a full 60Hz game simulation. Physical keyboard feel remains a hardware
acceptance test.

## Build and tests

Generate assets with `python3 games/meteor/make_assets.py OUTPUT` (Pillow;
macOS Arial Bold rasterizes labels). Build with
`python3 games/meteor/build_disk.py ORIGINAL_M1R32.DSK OUTPUT_M1R32.DSK`.
Run `python3 games/meteor/package.py WORKDIR` after placing the disk and
generated assets there. No ROMs or font files are distributed. Original
generated artwork/audio: CC0; code: GPL-2.0-or-later.

`test_rom.py WORKDIR/fire fire` and `test_rom.py WORKDIR/idle idle` use
user-supplied XRoar and ROM paths in the script, with M1R32.DSK in WORKDIR.
They run actual ECB1.0/32K BASIC, script control results, validate every
command with the production parser, and provide explicit WHERE/HIT fixtures.
They cover continuous steering/release, firing/hits/scoring, shield loss,
game over, ten-second waiting screens, and clean mirror return. They do not
claim to test physical key presses or live Pi collision timing.

`test_idle_mode.py` tests the production serial mode state machine.
`test_scene.c` uses the actual renderer and assets:600 uninterrupted asteroid
ticks with no new commands, ship motion/release, and real pixel collision.
Build it from the repository root:

```sh
cc -O2 -Iavbvideo $(pkg-config --cflags sdl2 libpng) \
 games/meteor/test_scene.c avbvideo/assets.c avbvideo/scene.c \
 avbvideo/collide.c avbvideo/vdraw.c avbvideo/picimg.c \
 src/pic.c src/vproto.c -o /tmp/meteor-scene \
 $(pkg-config --libs sdl2 libpng) -lm
/tmp/meteor-scene WORKDIR/assets/video
```

## Keyboard-buffer regression

`prepare_key_test.py XROAR_SOURCE WORKDIR/xroar-keys` builds a local test
binary with timed physical key presses (source restored afterward). Run
`test_rom.py WORKDIR/keys keys`. Unlike the scripted control fixtures, this
uses actual keyboard matrix presses, the ROM scan, KEYBUF and the game's
real input routine. It tests title SPACE, D+SPACE, releasing D with SPACE
still held, A+SPACE, releasing both together, and Q. Both releases must
produce STOP PATH. The PEEK-only version failed the final-key-release case;
the ROM-refresh version passes. A test-only final snapshot trap ends the run.

## Realistic sprites and firing checks (7 December 2026)

Ship/meteor frames now use a metallic interceptor and cratered rocky asteroids.
The generated source was packed into the existing four 128x128 cells with alpha;
frame numbers, laser/explosion frames and bank42 layout stay compatible. The title
and game-over images use the same new ship. See art/README.md for provenance.

The main loop checks firing between the HIT, laser-position and meteor-position
queries instead of waiting for all three. A detected SPACE press is latched until
one laser can fire; only one laser is active. This preserves short presses that
were observed by the scanner; it cannot recover a key press entirely inside a
blocking query. Duplicate scans immediately before returning to the main input
check were removed. Serial speed remains38400 and CPU speed is unchanged.
This improves scheduling but does not promise immediate arcade response from
interpreted BASIC. Physical response and the previously reported intermittent
FC error still require hardware retesting; no serial timing fix is claimed here.

In one real-time emulator comparison with physical D+SPACE pressed at14s,
the laser command arrived at14.491s before and14.253s after (about0.49s to0.25s).
This is one controlled input sequence with fixture replies, not a worst-case
hardware guarantee. Fire is prioritized before a steering command. Real Pi
query latency and physical CoCo response still need user verification.

## Native input and realistic effects (7 December 2026)

METKEY.BIN is a358-byte game-only6809 routine. BASIC reserves the workspace below
the $6F00 mirror. METKEY is limited to384 bytes at $6D00..$6E7F, leaving
$6E80..$6EFF for the guarded-speed prefix. BASIC loads METKEY and patches its
keyboard call to the validated full ROM scan. USR1(0) reads A/D/SPACE/Q/R; USR1(1) also
steers; USR1(2) may fire a queued shot. Bit32 reports a shot sent. All output uses
the existing ROM output hook and mirror helper. Baud38400, CPU clock, daemon and
renderer are unchanged. The routine restores the printer device after commands.

This avoids BASIC command construction and key decoding. BASIC still handles
hits, scoring, shields and game flow. One laser is active at a time; a detected
press queues while it flies. Invalid ship-position replies do not launch a shot.
Q exits cleanly. METEOR reloads METKEY each run. The disk builder compiles keys.asm;
run build_keys.py after assembler edits to synchronize BASIC addresses. The game
archive includes METKEY.BIN and its source. Keep METKEY.BIN with METEOR.BAS.

Real-key tests pass with Color BASIC1.1,1.2,1.3 and ECB1.0/32K, including combined
keys, release, positions80/896/1712/1920, unavailable(-32768) position, Q and restored
printer device. The bas10.rom emulator attempt never reached serial startup, so
that ROM is not qualified. In one timed comparison after startup, firing fell
313ms to169ms, right steering496ms to51ms, and left steering256ms to49ms. Fixture
replies were used; these are not hardware latency guarantees.

Frames4..8 show hot impact, rocky fragments and fading smoke; frame9 is transparent
so explosions disappear. Frame10 is a narrow glowing projectile. Actual renderer
collision tests pass with a27-frame hit window. Other artwork and audio stay intact.

## Optional Fast BASIC

With the updated M1R32 helper, run `RUN"FAST"` after MIRROR and before METEOR.
`RUN"NORMAL"` selects the original clock behavior. Serial stays38400 and Pi paths
stay at the same speed; ROM BASIC work accelerates. See
[guarded Fast BASIC](../../docs/FAST_BASIC12.md). Q/BREAK retain the selected mode.

Hardware feedback, 7–8 December 2026: game runs/looks better with native input;
CoCo 1 Fast BASIC passed MIRTEST 100, Meteor felt only modestly faster and was
acceptable, and BREAK during Meteor in Fast mode returned cleanly to the text mirror
with `LIST` and `MIRTEST` option 1 PASS 100. Keep normal default and Fast optional.
