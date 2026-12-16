# AV_Banger video

Start avbangerd with `-X 1 -v on` to enable the local graphics bus. Video defaults
to off. The daemon consumes graphics payloads in either mode so pixel data cannot
trigger audio effects. The CoCo checks VERSION minor ≥4 and CAPS2 bit 0 before
sending; poll bit 1 for the renderer. Query and command layouts are in VIDEO_PLAN.md.

## Returning from the Linux maintenance console

On RC5 images, a protocol CAPS2 query or VRESET requests the HDMI graphics
screen again. The root-owned console helper switches to tty1 and starts the
renderer if needed; audio is not restarted. Normal sprite/tile updates do not
switch consoles, so Ctrl+Alt+F2 can still be used while a game runs.

Renderer startup is asynchronous. Machine-code clients should retry CAPS2
until bits 0 and 1 are both set, with a finite timeout (COCOWAR now retries for
about 11 seconds). Do not send the scene until readiness is confirmed. This
also handles starting the game while the renderer is cold. If it never becomes
ready, report video unavailable rather than hanging. Isolated test rings,
macOS, and video-off configurations do not request Linux console changes.

The daemon sends a nonblocking, rate-limited one-byte request to the fixed
`/run/avb-display/request.sock`. The console helper checks the sender's Linux
credentials against the avb service account. No shell command or path travels
through this interface; it only restores graphics. The helper is included in
both the image and update package. No general sudo permission is required.

## Renderer not attaching (CAPS2 bit 0002 clear)

The daemon and renderer share the POSIX shared-memory ring `/dev/shm/avbvideo`. Both services run as
a regular user, and systemd-logind's default `RemoveIPC=yes` deletes that user's shared memory when
their last login (ssh) session ends. A renderer started after that (HDMI plugged in late, a restart)
used to find no ring and draw nothing. Two changes address this issue.

* the daemon checks once a second and re-publishes the ring under the same name if it was removed
  (log: `video: shared-memory ring was removed (logind RemoveIPC?); re-published it, renderer will
  reattach`); a renderer on the old ring sees its heartbeat stop and reattaches within about 2 s;
* `deploy/video/90-avbanger-keep-ipc.conf` in `/etc/systemd/logind.conf.d/` (`RemoveIPC=no`, reboot),
  installed by `deploy/video/install.sh --apply`.

## Phase 0 checks

Run `python3 tools/test_vproto.py` and `python3 tools/test_video_link.py` on macOS
or Linux. Rev should run the existing silent Linux daemon suites with ALSA null and
both video settings. Production installation and Pi performance are separate tests.

## Phase 1 on the Mac or Linux

Build the renderer with `make avbvideo`. It uses SDL2 and libpng discovered through
pkg-config. The headless checks also use Python and Pillow. Run:

```sh
python3 tools/test_video_shapes.py
python3 tools/test_video_golden.py
python3 tools/test_video_bus.py
python3 tools/test_hdmi_cursor.py
python3 coco/test_sbcompat.py
python3 coco/test_video_driver.py     # requires lwasm and the MC6809 Python module
```

Once the renderer is installed on a test Pi, mount `coco/AVBBASIC.DSK` on the
CoCo and type `RUN "AVBVIDEO"` to show the demo.

The golden check takes the PRINT lines from `coco/basic/AVBVIDEO.BAS`, encodes
them with the daemon's BASIC parser, runs the renderer and compares every RGB
pixel with `testassets/video/golden/demo.png`. The same suite also loads
`testassets/video/001/` (sheet 0) and checks `golden/sprite.png`, plus MOVE
arrival and an ANIM step, and loads `testassets/video/002/` to check `golden/scroll.png` plus MAP,
SCROLL (jump and glide), TILE, SCROLLV, CAMERA (follow and edge clamp) and MAP 255. The distributed bank 0 contains an original shield.
Do not overwrite `/sbdata/video/000`.

To render your own command sequence, make a text file containing one decimal
tick followed by hexadecimal wire bytes per line. This example selects bank
image 0, then changes the background to GIME colour 8 one tick later:

```text
0 40 09 00
1 40 02 08
```

```sh
build/avbvideo --bank testassets/video --headless build/frames --script commands.txt --ticks 1
```

Open `build/frames/frame_0001.png`. The live equivalent uses the same logical
compositor. It rasterizes changes on the CPU and sends the resulting texture to
SDL's accelerated renderer for nearest-neighbour scaling and presentation.
The logical simulation runs at 60 ticks/s. An idle scene reuses its texture.
The real-time, windowless bus test exercises attachment, restart, event delivery,
loading another bank and keeping the old bank after a failed load.

The live renderer hides SDL's default hardware cursor, so no mouse pointer is
drawn on the HDMI display. A program that wants one can use a sprite (`SPRITE` /
`MOVE` / `HIDE`) at the `MOUSE` position. The CoCoWar desktop window still has
its own pointer when `COCOWAR_POINTER_FD` is set.

### Screen resolutions

The renderer scales the canvas to the current HDMI output.
Selecting a mode clears the scene and restores its default aspect.
All modes support indexed and direct RGB drawing.

| MODE | Canvas | CoCo command | Default aspect |
|---|---|---|---|
| 0 | 256×192 | PMODE 4 | 4:3 |
| 1 | 320×200 | | Square pixels |
| 2 | 320×180 | | Square pixels |
| 3 | 640×360 | | Square pixels |
| 4 | Current output | | Square pixels |
| 5 | 128×96 | PMODE 0 or 1 | 4:3 |
| 6 | 128×192 | PMODE 2 or 3 | 4:3 |
| 7 | 320×192 | HSCREEN 1 or 2 | 4:3 |
| 8 | 640×192 | HSCREEN 3 or 4 | 4:3 |
| 9 | 640×480 | | Square pixels |
| 10 | 800×600 | | Square pixels |
| 11 | 1280×720 | | Square pixels |
| 12 | 1920×1080 | | Square pixels |

MODE and HSCREEN address actual canvas pixels. PMODE uses a 256×192
drawing grid for points, shapes, DRAW, gradients, PAINT and GET/PUT
positions. For example, PMODE 0 maps (255,191) to (127,95).
GET stores the actual canvas pixels. Sprites, maps, HUD and pointer
positions use canvas coordinates. Text uses character cells. The aliases
reproduce the coordinate conventions without limiting colours or allocating
CoCo graphics pages.

* `ASPECT 0` keeps square pixels and uses integer enlargement where possible.
* `ASPECT 1` fits a centred 4:3 picture, including a 1440×1080 picture on a 1080p display.
* `ASPECT 2` fills the output, stretching the picture if necessary.

Changing aspect preserves drawing content. The text mirror stays at 4:3.
Bank files accept `mode 0` through `mode 12`. Use MODE 4 for the current
output size or MODE 12 for a fixed 1080p canvas even on a smaller screen.

### Scalable graphics text

See [BASIC examples](BASIC.md#scalable-text-on-graphics-screens).
FONT 0 defaults to 8×8. FONT 1 defaults to AVB Terminal Raster at 8×12,
using the mirror atlas extended to printable ASCII. Bank BDF fonts override
the built-ins in their slots. TEXTSIZE scales both axes from 1 to 8.
MODE and VRESET restore size 1, font 0 and indexed ink 63.
The full-screen text grid uses whole cells. Named windows retain their
dimensions in cells. Define them after choosing the font and scale.

TEXTXY uses signed canvas pixels even in PMODE. It clips at the canvas
edges. CENTER uses a zero-based row and draws only whole cells within
the active window. Both leave the cursor unchanged. PRINT@ uses a zero-based
cell offset relative to that window with the same wrapping and scrolling
as PRINT. Out-of-range offsets and rows are ignored. INKRGB selects direct
colour with transparent paper. INK returns to indexed colours. RGB and
COLOR still control only the drawing pen.

### CoCo commands

Each example is the contents of one `PRINT #-2,"..."` string. Use 9600-baud
BASIC for setup and the 38400-baud driver for game updates. BASIC coordinates
for text are character cells. Drawing coordinates are signed logical pixels.

| Commands | Use |
|---|---|
| `MODE 2:CLS 8:BORDER 0` | Select 320×180, clear to blue and set a black letterbox. |
| `BANK 0:IMAGE 0` | Show a bank image fitted to the canvas. IMAGE 255 hides it. |
| `PALETTE 8,10,50,120:LAYER 5,1` | Change an indexed colour and show the drawing layer. Layer 0 is the image, 5 drawings, 6 text and 7 the HUD. |
| `RGB 255,128,0` | Select an opaque 24-bit pen for PLOT, PSET without a colour, LINE, BOX, FILL, CIRCLE, DISC, DRAW and PAINT without a colour. |
| `PIXEL 960,540,255,128,0` | Draw one orange pixel and keep the current pen. Coordinates outside the canvas are clipped. |
| `COLOR 63:LINE 0,0,63,63:BOX 2,4,40,20` | Set the pen and draw a line and outline. FILL takes the same rectangle coordinates. PLOT takes x,y. |
| `CIRCLE 40,40,12:DISC 70,40,5` | Draw a circle or filled disc. DCLS erases the drawings and resets the DRAW cursor (as does CLS). CIRCLE arcs are later. |
| `PAINT 40,32,54,63` / `PAINT (40,32),54` | 4-connected fill on the draw layer (`40 5A`). With a border, stop at that colour; with only a colour, fill the start colour; with neither, use the current pen. Coverage 0 is its own colour. |
| `DRAW 'C47;BM12,48;R16'` | ECB DRAW string (`41 len 88`). Scale defaults to 4; angle 0-3 is CCW in screen space (`(dx,dy)` → `(dy,-dx)`). |
| `PSET x,y[,c]` / `PRESET x,y` | Point aliases: `PSET` with a colour is `COLOR` then `PLOT`; `PRESET` is `40 5B` (background, pen unchanged). |
| `GET 'SHIP',10,14,70,58` / `GET (10,14)-(70,58),'SHIP'` | Inclusive rectangle from the **draw layer only**, saved as `SHIP.PNG` (frame `31` kind 2; the daemon forwards `41 len 86` then ask kind 6). Catalog cap 32 for a new GET. |
| `PUT 'SHIP',90,20,PSET` / `PUT (90,20),'SHIP',OR` | Stamp that picture onto the draw layer (`41 len 87`). Actions 0 PSET, 1 PRESET (`XOR 63`), 2 AND, 3 OR, 4 NOT; transparent source pixels are skipped. Optional clip corner. |
| `KILPIC 'SHIP'` / `IMAGES` / `IMAGES i` | Delete the effective PNG, or list the catalog (frame `31` kinds 3 / 0 / 1). |
| `GRAD 4,4,64,8,8,15,1` | Fill a horizontal palette-index gradient. Use 0 for a vertical gradient. |
| `FONT 0:INK 63:TEXT 2,2,'GOLD'` | Print text in the built-in 8×8 font. An optional second ink argument sets the paper colour. |
| `WINDOW 1,1,8,16,3:TWIN 1:TPOS 0,0:PRINT 'READY'` | Define and select a scrolling text window, move its cursor and print. TCLS clears the text layer or a specified window. |
| `NUMAT 0,2,4,4,1:NUM 0,125:NUMADD 0,-5` | Define a four-digit number slot, set its value and subtract five. Flag 1 pads with zeros and flag 2 formats a signed word. |
| `BARDEF 0,4,8,80,4,63,0:BAR 0,128` | Define a health bar and set it half full. |
| `BEGIN:COLOR 63:PLOT 8,8:COMMIT` | Apply related changes together. An incomplete batch is released six ticks after BEGIN. |
| `VRESET` | Clear the scene and restore the active bank's mode and palette. The Pi sends it by itself when a BASIC program sends `RESET`. |
| `SPRITE n,x,y,frame[,sheet]` | Show sprite n at pixel x,y with that frame. The optional sheet number defaults to 0. Clears a picture binding on that sprite. |
| `SPRITE n,x,y,'SHIP'` | Use a GET picture as the sprite image (`41 len 89` + `40 11`). MOVE, paths, SCALE/ROTATE, FLIP and HIT then work on it. |
| `FRAME n,f` | Change sprite n's frame. |
| `MOVE n,x,y,t` | Glide sprite n to x,y over t ticks (0-255; 60 ticks = 1 second). t 0 jumps at once. |
| `HIDE n` / `SHOW n` | Hide or show sprite n without forgetting its sheet, frame or position. |
| `FLIP n,f` | 0 normal, 1 flip horizontally, 2 vertically, 3 both. |
| `PRIORITY n,z` | Draw order in the sprite layer (higher z is in front; ties by sprite number). |
| `ANIM n,first,last,t[,mode]` | Cycle frames first..last, spending t ticks on each. mode 0 once, 1 loop (default), 2 ping-pong. |
| `MAP` / `MAP 0` / `MAP 255` | Show or hide the bank's tile map (`40 30 01 n`). After `BANK n` it waits for the load. |
| `SCROLL x,y` | Map pixel x,y at the top-left of the map view (`40 33 01 x y`, signed words). |
| `SCROLL x,y,t` | Glide the scroll there over t ticks (`40 39 01 x y t`, SCROLLTO; t 0 jumps). |
| `SCROLLV dx,dy` | Drift dx,dy/16 pixel per tick (`40 34 01 dx dy`, signed bytes); `SCROLLV 0,0` stops. |
| `TILE x,y,t` | Set map cell x,y to tile t 0-255 (`40 31 01 x y t`). VRESET restores the bank's map. |
| `CAMERA n[,dz]` | Follow sprite n with a dead zone of dz pixels, default 16 (`40 38 n dz`), clamped to the map; 255 off. |
| `WHERE n` | Question: x, y, frame and flags of sprite n (frame `13`, kind 0). BASIC reads the answer with the `AVBRX` helper. See BASIC.md. |
| `HIT a,b` / `HIT a` | Question: do a and b touch (pixel-exact, alpha >= 128) and do their boxes overlap; or which sprites touch a (lowest, count, highest). Kinds 1 and 2. |
| `HITTILE n,t` / `TILEAT n` | Question: is any pixel of sprite n over map tile t, and which tile is under its middle (column, row). Kinds 3 and 4. |
| `PATH n,x1,y1,...,xk,yk,speed[,mode]` | Sprite n follows 1-16 waypoints by itself at speed/16 pixel per tick (1-255). mode 0 once (default), 1 loop, 2 ping-pong. Sends PATHDEF `41 len 83 n x1H x1L y1H y1L ...` then SPRPATH `40 14 n n speed mode`. CAPS2 `0400`. |
| `STOP PATH n` | Stop sprite n where it is (`40 20 n`). `SPRITE`/`MOVE n,x,y,t` also stop a path. |
| `FADE OUT [t]` / `FADE IN [t]` | Fade the whole screen to black / back from black over t ticks (default 30, 0 at once): `40 05 01 t` / `40 05 00 t`. `FADE kind,t` also gives 2 in from white, 3 out to white. |
| `TINT r,g,b,a` / `TINT OFF` | Blend the whole screen towards colour r,g,b (0-255) by a/255 (`40 0B r g b a`); `TINT OFF` = `40 0B 00 00 00 00`. Needs CAPS2 `0400` (new length). MODE and VRESET clear FADE and TINT; so does a BASIC `RESET` line (it implies VRESET), and a new BASIC session clears FADE and TINT. |

Define `AVB_VIDEO=1` before including `avbdrv1.asm`. At ORG $0010 the normal
driver grows from 1881 to 2033 bytes. The existing audio-only build remains
byte-identical. These are the machine-code entry points:

| Call | Arguments or result |
|---|---|
| AVB_VCMD, AVB_VDATA | X points to the subcommand and arguments, B is their combined length. Use VCMD for fixed commands or VDATA for a length-prefixed block. |
| AVB_VTEXT | A is the column, B the row and X points to a zero-terminated string. |
| AVB_VNUM | A is the slot and X holds the 16-bit value. |
| AVB_VCOMMIT | Queue one commit byte. Call AVB_SERVICE normally to transmit queued commands. |
| AVB_CAPS2 | X returns the capability bits. |
| AVB_VINFO | A returns the reply length. The 14-byte status begins at AVB_RX+3. |

Short words (CAPS2 `0800`): every video word has a short form, e.g. `SP` SPRITE, `MV` MOVE, `AN` ANIM, `PH` PATH,
`MD` MODE, `TX` TEXT, `FI`/`FO` FADE IN/OUT, and for pictures `GT` GET, `PU` PUT, `DW` DRAW, `PI` PAINT, `KP` KILPIC,
`PS` PSET, `RS` PRESET; the full table is in `docs/BASIC.md`. `IMAGES` has no short word (`IM` is `IMAGE`).

### Direct RGB from 6809 code

Enable `AVB_VIDEO` in [avbdrv1.asm](../coco/avbdrv1.asm). After link setup,
point X at the eight bytes below and load B with 8. AVB_VDATA adds the
two-byte header. Carry set means the queue could not accept the packet.
Flush queued work and retry on a full queue. For a complete standalone
example see [rgbpixel.asm](../coco/rgbpixel.asm).

```asm
        leax orange,pcr
        ldb #8
        lbsr AVB_VDATA
        bcs full
        lbsr AVB_FLUSH
full    rts
orange  fcb $8F
        fdb 960,540
        fcb 255,128,0
```

For repeated use of the same pen, send `8E R G B` with B = 4 once,
then use the existing PLOT or shape commands. Batch packets before flushing
when possible. The drawing layer keeps RGB and palette pixels distinct,
including during flood fill. COLOR, PSET with a colour, and DRAW C select
an indexed pen. GRAD, text and HUD colours remain indexed. GET converts
direct pixels to the nearest current palette entry. Logical PUT operations
also use indexed colours. MODE resets the pen and drawing layer.

Paths and screen effects from machine code (CAPS2 bit `0400`): PATHDEF is a VDATA block `83 id` + up to 63 points
`xH xL yH yL`; then VCMD `14 n id speed mode`. One path can be shared by many sprites. FADE is VCMD `05 kind t`,
TINT `0B r g b a` (check bit `0400` first; an older Pi framed `0B` with no arguments).

Big and turned sprites from machine code (CAPS2 bit `4000`): VDATA block `84 n s` = scale sprite n by s/16 (16 or 0
normal, 32 = 2x, 64 = 4x, 8 = half; 1-255), `85 n a` = turn it clockwise by a/256 of a turn (64 = 90 degrees). Both
work about the middle of the unscaled cell; x,y stay its top-left. Drawing and the sprite questions share one integer
transform (`avbvideo/xform.h`, fixed sine table), so `HIT`/`HITTILE` match the drawn pixels exactly on every machine.
A renderer without bit `4000` ignores the blocks (41 is length-framed), and draws the sprite at normal size.

Screenshots from machine code (CAPS2 bit `4000`): `AVB_QUERY` with A=`$1B`, B=0 (frame `1B` GRAB). With carry clear,
A=8 and the words at AVB_RX+3 are status (0 saved, 3 full, 4 can't write, `8000` no renderer) number files free. The
renderer writes `GRABnnnn.PNG` (canvas size, all layers and effects) into `/sbdata/grab` (`avbvideo --grab DIR`,
`AVB_GRAB_DIR`; at most `AVB_GRAB_MAX`, default 100); the daemon waits up to 1.5 s for it. A mode-2 canvas saves in a
few milliseconds, well inside AVB_QUERY's first-byte wait (~0.5 s at 0.89 MHz, ~0.25 s FAST).

Pictures from machine code (CAPS3 bit `0100`): `AVB_QUERY` with A=`$31` (frame `31`; this is a *frame*,
not short LCREGS `31` / framed `B1`, the same distinction as printer frame `30` vs LCATTACH). kind 0
(`IMAGES`) -> 8 bytes: names, free slots (32 − names). kind 1 + index (`IMAGES i`, i 1-32) -> 32 bytes
with width, height, name, from-game flag and status. kind 2 + nlen + name + x1 y1 x2 y2 (inclusive
signed words) is `GET`: the daemon sends VDATA `86 nlen name x1 y1 x2 y2` (`41 len 86`) and waits up
to 1.5 s for ask kind 6 (not reachable through frame `13`) -> 8 bytes: status (0 ok, 1 bad name, 2 bad
rect, 3 full, 4 I/O, 5 not found; timeout `8000`), width, height, free slots. kind 3 + name is `KILPIC`
(renderer evicts the cache, then the file is deleted) -> 8 bytes: status, names, free. `PUT` is
fire-and-forget VDATA `87 action nlen name x y [x2 y2]` (`41 len 87`, body nlen+7 or nlen+11). `DRAW`
is `88` + the string (`41 len 88`). `SPRITE n,x,y,'NAME'` is VDATA `89 n nlen name` (`41 len 89`) then
VCMD `11 n x y`. `GAME` success also sends `8B nlen name` (or nlen 0 for shared) so the renderer
switches picture folders; `8C` is the renderer side of `KILPIC`. Pictures are `NAME.PNG` in
`/sbdata/pic` (`avbvideo --pic DIR`, `AVB_PIC_DIR`) or, after `GAME`, `/sbdata/games/NAME/pic`. GET
reads only the draw layer, so transparency is preserved. At most 32 catalog names for a new GET.
PAINT is VCMD `5A x y color border flag` (7 bytes; flag 0 fill start colour, 1 stop at border, 2 use
the current pen); PRESET a point is VCMD `5B x y` (4 bytes). Those two lengths were reserved 0; send
them only when CAPS3 `0100` is set, the same rule as TINT. CIRCLE arcs are later.

USB gamepads (CAPS2 bit `8000`): `AVB_QUERY` with A=`$1A`, B=1 or 2, X pointing at `n [part]`; reply words as in
`PROTOCOL_V1.md` frame `1A`. Answered by the daemon itself (no renderer needed), in about a millisecond.

Sprite questions from machine code (CAPS2 bit `0200`): call `AVB_QUERY` with A=`$13`, B=4 and X pointing at
`kind n pH pL`. With carry clear, A=8 and the four signed words are at AVB_RX+3. `8000` in the first word means no
answer (no renderer, or no answer within 100 ms). An answer normally arrives within one renderer tick
(about 17 ms), well inside AVB_QUERY's wait. The question is queued behind the commands sent before it, so
`SPRPOS` followed by a question sees the new position. Inside `BEGIN`..`COMMIT` the held commands aren't
counted yet. `0F SPRINFO n` now gives the live `flags x y frame z` of one sprite.

Carry set reports a rejected enqueue or failed query. Check available queue
space for long strings. Poll VIDEOINFO for an asynchronous bank load. A failed
replacement leaves the last good bank usable. Bit 1 of CAPS2 requires a loaded
bank and a fresh renderer heartbeat.

### Assets and hardware acceptance

The renderer loads `NNN/bank.txt` below the directory passed to `--bank`
(default `/sbdata/video`). Phase 1 reads mode, image, palette, font and
sprite-sheet entries. Use RGBA or indexed PNG with transparency, a raw RGB
or JASC palette, and `font 0 builtin` or a fixed-cell BDF up to 8×32. A
sprite sheet is one line `sheet N file.png WxH`: N is the sheet number
0-255, and frames are WxH cells numbered left-to-right, top-to-bottom.
`testassets/video/001/` is a sample bank (`sheet 0 hero.png 16x16`) used
by `coco/basic/AVBSPRIT.BAS`.

A tile map is `tiles 0 file.png WxH` (the tile sheet, tiles numbered left to right, top to bottom) plus
`map 0 file.csv` (comma-separated tile numbers, one map row per line, up to 256×256 cells). An optional
`view 1 x y w h` puts the map in a window on the canvas; without it the map fills the canvas. Sprites
are in map coordinates while the map is shown (SPRSPACE 1 keeps one on the screen). The sample bank
`testassets/video/002/` (16×16 tiles, a 40×24 map, the hero sheet; regenerate with
`tools/make_scroll_bank.py`) is used by `coco/basic/AVBSCROL.BAS` and `golden/scroll.png`.
Only map layer 1 exists: TILE16, PARALLAX, MAPWRAP and TILEANIM from VIDEO_PLAN.md are not implemented,
and SCROLLV does not wrap (past the map's edge the background colour shows). Live file reads and PNG decoding run on a
worker thread. The old bank stays visible until the new bank is installed
at a tick boundary. Headless scripted loads complete at the requested tick
for reproducible frames.

Rev can build `make avbangerd avbvideo` on the silent Linux box and run
`python3 tools/test_video_daemon.py` plus the tests above and the existing
suites in BUILD.md. For the protocol 1.x daemon suites, exercise both `-v off`
and video enabled on private instances. In the checkout, the following wrapper
gives each test daemon its own enabled ring. Run these four suites once with
their default binary and once with the wrapper. Each suite opens ALSA null.

```sh
mkdir -p build
cat >build/test-avbangerd-video <<'SH'
#!/bin/sh
exec "$(dirname "$0")/../avbangerd" -v "/avb-test-$$" "$@"
SH
chmod +x build/test-avbangerd-video
for suite in test_v1 test_outputs test_basic_daemon test_cocomp3_daemon; do
  python3 "tools/$suite.py" && python3 "tools/$suite.py" --bin "$PWD/build/test-avbangerd-video" || exit 1
done
```

A separate systemd unit and dry-run installer
are under `deploy/video/`; running the dry-run does not install a service.

Physical acceptance needs a test Pi and HDMI display. Use a TV with speakers
at 1280×720, 60 Hz first. Mode 2 then fills the display at exactly 4×. With HDMI
audio output 8 playing, start and stop the renderer and check the daemon log for
reopens or underruns. Repeat with separate analogue audio. Record actual fps,
renderer CPU against the 15%-of-one-core target and audio stats. These are
hardware measurements outstanding at handoff. Later COCOWAR integration will
put the full game on HDMI, with Pi logs and optional CoCo-side diagnostics.

### Overview markers

After checking video support and renderer readiness, send the CAPS3 query
`7E 00 1E E2` (hex). Read the two data bytes in big-endian order and test
the word with mask `0800`. This bit covers both E2 and E3 and the bank
directives below. If absent or the query times out, skip E2 and use
`40 11 id xHi xLo yHi yLo` followed by `40 10 id sheet frame` for each
world sprite. Sending E3 alone to V1.0.1 leaves the sprite unplaced.
Keep the daemon and renderer at the same release.

A bank with an overview image and map can display up to 256 independent
tile markers. Send hex `41 06 E2 id sheet frame x y` to place or replace a
marker, or `41 02 E2 id` to remove it. Each field is one byte. Coordinates
start at tile (0,0) and use the bank's overview origin and scale. Choose
a sheet already sized for that scale. Invalid frames and coordinates are
ignored. Mode changes, VRESET and bank installation remove all markers.

The renderer draws markers in ascending ID order over the shaded overview
image and underneath sprites. Markers are independent of sprite visibility,
movement, collisions and sprite IDs. The host chooses which markers remain
visible as sight changes. This extension uses the existing variable-length
video channel. An older renderer ignores it.

### Optional live minimap

A bank with a tile map and overview may add these lines.

```
minimap 254 512 182 128 128 96 96 512 320
minidot 7 4
minidot 0 2
minicolor 1 12 72 204
minimarker 5 2 1
```

The arguments after `minimap` are the anchor sprite ID, screen X/Y,
inset width/height (1–512 pixels), playable columns/rows excluding
padding and playable viewport width/height in pixels. Use a fixed
screen-space anchor below the cursor in drawing order. The inset appears
over that sprite during map play and disappears when the anchor is hidden.
The white box follows scroll. Terrain edits and fog invalidate a cached
surface. No extra serial commands are needed.

`minidot` takes a sheet and a square size (0 disables, 1–16 pixels).
Small dots are yellow, larger ones gold. Sprite dots respect unexplored cells.
Define a colour with `minicolor slot R G B` (slot 0–15, channels 0–255).
The optional command `41 09 E3 id xHi xLo yHi yLo sheet frame slot` sets
a visible sprite at signed 16-bit coordinates with that inset colour.
Position, pose and sheet changes keep the colour until another E3 or a
reset or bank replacement. Invalid slots and frames leave the sprite unchanged. Unassigned colours use the size-based defaults. Only sheets with
a nonzero minidot size appear. The world sprite itself keeps its artwork.

Optional `minimarker sheet size [slot]` selects a colour (default yellow) for
E2 markers on that sheet (same size range). These use tile centers, remain
visible over fog and cost no sprite slots. Publish only positions the player
should know. Hide with E2 by ID or clear with VRESET. The camera outline
is drawn last.
The host controls culling and visibility. No faction is inferred.
For input, subtract the inset origin, scale each axis by the playable
tile count divided by the corresponding inset size, and clamp the camera.
