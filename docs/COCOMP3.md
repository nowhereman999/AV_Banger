# AV_Banger 1.3: CoCoMp3 (DY-SV5W) compatibility

Programs written for the test **CoCoMp3** board (a DY-SV5W MP3 module on the CoCo serial port, driven
by the CoCoMp3 library) can use a AV_Banger Pi instead of the board. The programs don't change,
and nothing is needed on the CoCo. The Pi recognises the 9600-baud DY frames, switches its link to a
**COCOMP3** mode, answers with the module's own reply bytes and plays the tracks on the **music
stream** (bus 1). Routing, the cassette feed and Bluetooth output 5 therefore work as they do for
`SONG`/`20` music.

Nothing changes for AV_Banger programs. BASIC at 600/9600, machine code at 38400, CoCoWar,
`-A off` (exact 1.1 link) and `-X 0.5` (legacy CoCoMixer) all behave exactly as before. Tests:
`tools/test_cocomp3.py`, `tools/test_cocomp3_daemon.py`, `coco/test_cocomp3_lib.py` (see below).

## Quick start

1. Copy the tracks to the card folder `~/cocomixer/mp3/` (or `-Q DIR`). Use the same file and folder
   names as on the CoCoMp3's microSD card (`00001.mp3`, `FOLDER02/00001.mp3`, `ZH/01.mp3`, …). MP3,
   WAV, OGG, FLAC and AAC (`.m4a`, `.aac`) files play. Copying files in while the daemon runs is fine: the card is rescanned within
   about 2 s.
2. Leave the daemon at its defaults (`-Y auto`). The first CoCoMp3 command switches the link to
   COCOMP3. If the Pi is only ever used with CoCoMp3 programs, start it with **`-Y on`**: the link is
   then COCOMP3 from boot and even the first command works (see *Detection*).
3. Run the CoCoMp3 program. `COCOMP3_TEST` returns 0 when the card folder has tracks.

Without a card folder (missing or empty), the numbered stream tracks `music/001…` are the card, in the
order protocol 0.5 already uses (`07 00 03` = `music/003.*`). `COCOMP3_TEST` then still returns 0
when there are music tracks. It returns -3 when there are none, and -2 when neither folder exists.

## Daemon options

| Option | Meaning |
|---|---|
| `-Y auto[:SEC]` | default. CoCoMp3 frames are detected on the link. After SEC seconds without traffic (default 60; `0` = never) the link goes back to AUTO |
| `-Y on` | always COCOMP3: the UART runs at 9600 from boot. AV_Banger programs can't use the serial link then (the socket still works) |
| `-Y off` | no CoCoMp3 (1.2 link only) |
| `-y inv` | default. Replies use the CoCoMp3 board's polarity, bit-banged on GPIO14 (see *Wiring and polarity*) |
| `-y uart` | replies are sent as normal UART bytes and the line idles at mark. Use this for an external inverter, a USB serial adapter or tests |
| `-Q DIR` | card folder (default `BASE/mp3`) |
| `-k on\|off` | also accept DFPlayer Mini frames `7E FF 06 …  EF` (default on) |

CoCoMp3 mode only exists on the serial link with protocol 1 and `-A on`. With `-A off`, `-X 0.5` or `-n`
it is off and `-Y on` is ignored (with a log line). Protocol 0.5 keeps its own small DY subset at the
link speed (01-07, 0C, 0D, 13 on `music/NNN`), exactly as before.

## Wiring and polarity

The wiring is unchanged: the Pi UART goes through the MAX3232 to the CoCo serial port. The CoCoMp3
library, however, reads replies **inverted** compared with a normal RS-232 line. It waits for `$FF22` bit 0
= 1 as the start bit and takes a sample of 1 as a 0 bit. The real board idles that line at 0. A normal UART
reply (idle mark, which the CoCo reads as 1) is read as a string of zero bytes. The library reports that as
"not connected" (-1) and does not retry.

So in COCOMP3 mode the Pi:

* holds the TX line in **BREAK** while idle, which the CoCo reads as 0, like the board does;
* sends each reply with GPIO14 switched from the UART to a plain output for the length of the reply.
  Each byte is a high start bit, the inverted data bits and two low stop bits, 104 µs per bit (the
  library's 93-cycle bit). Then the pin goes back to the UART, still in BREAK.

This needs read-write access to `/dev/gpiomem` (the `gpio` group, or root as the service runs). It also
needs GPIO14 to be in its UART function, and the device to be the GPIO UART (`/dev/serial0` → `ttyAMA0`
or `ttyS0`). If any of these is missing, the log says so and replies fall back to normal polarity, which the
library cannot read. The pin access uses the BCM283x GPIO register layout (Pi 1-4). A Pi 5 (RP1) falls
back to normal polarity.

The CoCo's TX direction is normal 8N1 at about 9615 baud and needs nothing special.

## Detection

| From | How CoCoMp3 is recognised | What is lost |
|---|---|---|
| AUTO (38400) | A 9600 frame read at 38400 is a burst of framing errors mixed with non-zero data or clean bytes, at least 6 events. 600-baud BASIC gives only zero BREAKs and FAST gives no errors. **BREAK is held at once**, and after 8 ms of quiet the link becomes COCOMP3 at 9600 | The first frame. A query (like the `01` in `COCOMP3_TEST`) then reads `FF` bytes instead of zeros, fails its checksum and is **retried** by the library, so it still succeeds. A first command with no reply (for example `07` play) is lost. Send a query first or use `-Y on` |
| BASIC 9600 | a strictly valid `AA` frame (known command, right length, right checksum) or DFPlayer frame | nothing, the frame is executed |
| BASIC 600 | a clean byte ≥ `80` (never part of a BASIC text line) | a few query retries |
| FAST (38400) | a burst of framing errors goes to DETECT as in 1.2, then as from AUTO | as from AUTO |

COCOMP3 mode leaves when:

* a valid BASIC text line arrives at 9600 → BASIC 9600 (the line is executed);
* there is a lone BREAK (the machine-code hello) → FAST;
* framing errors arrive more than 300 ms after entry (another speed, for example 600-baud BASIC) → AUTO;
* there is no traffic for `-Y auto:SEC` seconds → AUTO;
* `RESET` (as a BASIC line) → AUTO.

With `-Y on`, COCOMP3 is the home mode. The hello and framing errors are ignored, a valid BASIC 9600 line
still runs (as BASIC), and every way back to AUTO (BASIC idle, `RESET`, the idle timeout) returns to COCOMP3
instead.

**Reply deadline.** After the last frame byte, the library polls for a start bit for about 6.3 ms. The PL011
hands a short frame to Linux only after its receive timeout (32 bit times = 3.3 ms at 9600). That leaves the
daemon about **2.5 ms** to start replying. The co-simulation passes with 2.5 ms and fails with 3.5 ms. The UART
thread runs at SCHED_FIFO 55, so this should hold on a Pi 3 but **must be confirmed on hardware**.

## Commands (all DY-SV5W commands, `AA CMD LEN DATA SM`)

| Cmd | Name | AV_Banger | Reply |
|---|---|---|---|
| 01 | play status | | `AA 01 01 st SM`, st 0 stop / 1 play / 2 pause |
| 02 | play | resumes a paused track, otherwise plays the selected track from the start (track 1 after power-on) | |
| 03 | pause | | |
| 04 | stop | also ends an interlude or combination | |
| 05 / 06 | previous / next | wraps around; inside the folder in folder modes; random in modes 3/5 | |
| 07 | play track `hi lo` | card track number (see *Card*) | |
| 08 | play path `dev path` | see *Paths* | |
| 09 | online devices | | `AA 09 01 02 SM` (SD), `00` with no card and no music |
| 0A | playing device | | `AA 0A 01 01 SM` (SD), `FF` with no card |
| 0B | switch device | accepted, only the SD card exists | |
| 0C | number of tracks | | `AA 0C 02 H L SM` |
| 0D | current track | | `AA 0D 02 H L SM` |
| 0E / 0F | previous / next folder | plays the first track of that folder (wraps) | |
| 10 | end playing | ends an interlude (back to the interrupted track); otherwise stop | |
| 11 | first track of the current folder | | `AA 11 02 H L SM` |
| 12 | tracks in the current folder | | `AA 12 02 H L SM` |
| 13 | volume 0-30 | music bus volume `v*255/30`. **Power-on volume is 30**: that is what the CoCoMp3 board uses and the library's `VOL_MAX` assumes. The datasheet says 20 | |
| 14 / 15 | volume up / down | ±1, clamped | |
| 16 | interlude track `dev hi lo` | interrupts the current track; afterwards it **resumes at the same position** (paused tracks stay paused) | |
| 17 | interlude path `dev path` | as 16, for every track matching the path (`/ADS/*MP3` plays them all in order) | |
| 18 | cycle mode 0-7 | 0 all repeat, 1 one repeat, 2 one stop (power-on), 3 random, 4 folder repeat, 5 folder random, 6 folder in order then stop, 7 all in order then stop | |
| 19 | cycle times `hi lo` | repeat count for modes 0/1/4 (0 = forever) | |
| 1A | EQ 0-4 | stored and logged, **not applied** (a documented no-op; use the mixer) | |
| 1B | combination play | the CoCoMp3 library's form, two 16-bit track numbers X..Y (`00 02 00 04` = tracks 2, 3, 4), or the DY form of 2-byte ASCII names from the `ZH` folder (`"0301"` = `ZH/03.*`, `ZH/01.*`) | |
| 1C | end combination play | | |
| 1F | select, don't play `hi lo` | stops and selects; `02` then plays it | |

Unknown commands are ignored like the module does. Replies go out at 9600 with 2 stop bits.

The player runs on the music stream. A AV_Banger `20`/`SONG` command, or a socket command, played on the
same bus replaces the CoCoMp3 track. A track ending that the CoCoMp3 engine did not start does not advance
its playlist.

## Card

* Folder `BASE/mp3/` (`-Q`). Folders nest up to 4 levels. Names starting with `.` are skipped. Audio files
  are `.mp3`, `.wav` and `.ogg`. Other files are ignored.
* **Track numbers** follow sorted names: the files in the card root first, then each folder in name order,
  depth first. Names are sorted case-insensitively. This replaces the DY module's "copy order", which a Linux
  folder doesn't have. Name files `00001.mp3`, `00002.mp3`, … (as the DY datasheet recommends) and the
  numbers come out as on the board.
* Without a card folder, `music/001…` are tracks 1, 2, … (protocol 0.5 numbering).
* On the read-only Pi image, put the card on the data partition like `music/` (for example `-Q /sbdata/mp3`,
  or a bind mount at `BASE/mp3`). `deploy/` doesn't set this up yet.
* Rescans happen when the card folder, one of its folders, or `music/` changes (checked every 2 s), and when
  COCOMP3 mode is entered (at most every 30 s).

## Paths

DY paths start with the device byte (`01` = SD) and use `*` where the file name has a `.`. The library's
`DotToAsterisk` does that for you: `/FOLDER02/00001*MP3`. AV_Banger matches:

1. case-insensitively, `*` standing for `.` (`00001*MP3` = `00001.mp3`); a literal `.` also works;
2. otherwise `*` as a wildcard (`/FOLD*01/00001*MP3`, `/ADS/*MP3`);
3. otherwise a bare folder name (`/ZH`) means that folder's tracks (the first one for `08`, all of them for `17`).

## DFPlayer Mini frames (`-k on`)

`7E FF 06 CMD FB HH LL CSH CSL EF` frames (also the 8-byte form without a checksum) are checked separately.
They are never given to the 1.x `7E` parser, which only runs at 38400 in FAST. Mapping: 01/02 next/previous,
03 track, 04/05/06 volume, 07 EQ (stored), 08 repeat track, 0A/16 stop, 0C reset, 0D play, 0E pause,
0F `NN/NNN*`, 11 repeat all, 12 `MP3/NNNN*`, 13 `ADVERT/NNNN*` (as an interlude), 14 `NN/NNNN*`, 15 end
advert, 17 repeat folder, 18 random, 19 single repeat. Queries 3F, 42-49, 4B-4F reply with `7E FF 06 CMD 00 HH
LL CS EF`. `FB=1` adds the ACK `7E FF 06 41 00 00 00 FE BA EF`. A finished track sends `3D` while the last
command was a DFPlayer one. A real DFPlayer replies at normal polarity. Use `-y uart` if your DFPlayer
program reads it that way.

## Files

| File | What |
|---|---|
| `src/avbmode.c` | COCOMP3 link mode, detection, frame splitting (DY and DFPlayer) |
| `src/dy.c`, `src/dy.h` | the DY-SV5W engine: card scan, commands, playlist, interlude, DFPlayer |
| `src/uart_linux.c` | inverted reply bit-banging on GPIO14 |
| `src/music.c` | `music_play_file` (any file, start position), OGG via `src/vendor/stb_vorbis.c` |
| `src/main_linux.c` | options, wiring to the music stream, card watch |

## Tests

```
python3 tools/test_cocomp3.py          # engine + bit-level co-simulation, ~150 checks, a few seconds
python3 tools/test_cocomp3_daemon.py   # real avbangerd on a pty with -Y on -y uart (WAV, and MP3/OGG via ffmpeg)
LWASM=lwasm ~/v6809/bin/python coco/test_cocomp3_lib.py --lib /path/to/your/CoCoMP3-library.asm
```

`test_cocomp3.py` models the library's documented behaviour on the CoCo side: the 93-cycle send bits, the
22-cycle start-bit poll with its shared 256-step limit, 10 samples per bit, inverted majority, 19 retries on a
bad checksum, and the "first two bytes zero = not connected" rule. It runs against `src/avbmode.c` +
`src/dy.c` and the PL011 model of `tools/test_basic.py`. It checks `COCOMP3_TEST` (01, 09, 0C) from a cold AUTO
link, from BASIC 600/9600 and from FAST; the ways out of COCOMP3; `-Y on`; the reply budget; why normal
polarity fails; and that every 1.2 BASIC/FAST case still behaves the same with CoCoMp3 enabled.

`coco/test_cocomp3_lib.py` assembles **your own copy** of the CoCoMp3 library with lwasm and runs it on the
MC6809 emulator. Cycle times come from lwasm's `--6809` listing, because the emulator's own counts are not
exact. Its `$FF20`/`$FF22` are wired into the same co-simulation. The library is not in this repository
(licence not settled). The test skips without `--lib`.

## Needs hardware testing

* The reply deadline (about 2.5 ms of Linux latency after the PL011 receive timeout) on the Pi 3 under load
  (songs, chip music, Bluetooth).
* The inverted GPIO14 replies through the MAX3232 into the CoCo, and BREAK while idle. The emulated library
  reads them correctly, but the real level shifter and the CoCo's RS-232 input have not been checked.
* `COCOMP3_TEST` after power-on in `-Y auto` (relies on the BREAK-at-once retry) and with `-Y on`.
* The 9615-baud CoCo TX into the PL011 at 9600 (0.16% off, well inside tolerance).
* The cassette-input audio path (`AUDIO ON` in the library) with the Pi's line out.
