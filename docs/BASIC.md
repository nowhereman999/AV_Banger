# AV_Banger from BASIC

AV_Banger understands plain text from Color BASIC. You don't need any machine code: print a
line to the printer port with `PRINT #-2` and the Pi plays it. Machine-code programs (CoCoWar and
anything built with `coco/avbdrv1.asm`) keep working unchanged.

```
10 PRINT #-2,"BASIC MODE"
20 PRINT #-2,"SONG 97"
```

That's a complete program. It uses BASIC's normal printer speed (600 baud), so no POKEs are needed.

For background tunes and a duet, see [PLAY from Color BASIC](#play-from-color-basic).

## Pick a speed

At 600 baud each character takes about 17 ms, so `SONG 97` takes about 0.13 s. That's fine for music,
but slow inside a game loop. 9600 baud is 16 times faster (a short command like `S5` takes about 3 ms). Set the speed once, at
the start of the program:

| Computer | 600 baud (BASIC default) | 9600 baud |
|---|---|---|
| CoCo 1, 2 or 3 at normal speed | `POKE 149,0:POKE 150,87` | `POKE 149,0:POKE 150,1` |
| CoCo 3 at double speed (`POKE 65497,0`) | `POKE 149,0:POKE 150,179` | `POKE 149,0:POKE 150,7` |

Locations 149-150 hold BASIC's printer delay. The Pi finds the speed by itself, so just pick one.
Put the speed back with `POKE 150,87` (and `POKE 65496,0` for normal CPU speed) when the program ends,
so that `LLIST` still works on a real printer.

## Commands

Write the words in upper or lower case, with or without spaces. Put several commands on one line
by separating them with `:` `;` or `,`. Give PLAY its own line.

| Command | Short form | What it does |
|---|---|---|
| `BASIC MODE` | | optional hello; makes it sure the Pi listens to BASIC (use it as the first line) |
| `PLAY score` | | [Background music](#play-from-color-basic) on live MIDI bus 3, eight voices |
| `SONG n` | `M n` | play song n (0-255) once |
| `LOOP n` | `L n` | play song n over and over |
| `SFX n` | `S n` | play sound effect n (0-255) |
| `MUSIC n` | | **1.4** play music track n once on the stream: the file `music/NNN.*` or `music/NNN-name.*` on the Pi (1-9999; MP3, WAV, OGG, FLAC, M4A/AAC) |
| `MUSIC n,1` | | **1.4** ... over and over (`MUSIC n,0` = once) |
| `STOP MUSIC` | | **1.4** stop only the music (`MUSIC 0` too); plain `STOP` stops it as well |
| `MUSIC n,loop,pos` | | **1.4** start track n at a position: `MUSIC 4,0,2:30` (once, from 2 min 30 s), `MUSIC 4,1,50%` (looped, from the middle). `MUSIC n,pos` = once: `MUSIC 4,2:30` |
| `CHIP n` | | **1.4** play chip tune n once (bus 4): the file `chip/NNN-name.*` on the Pi (1-255; MOD, XM, S3M, IT, SID, VGM, NSF, SPC, YM, ...) |
| `CHIP n,1` | | **1.4** ... over and over (`CHIP n,0` = once) |
| `STOP CHIP` | | **1.4** stop only the chip tune (`CHIP 0` too); plain `STOP` stops it as well |
| `SONG n,pos` / `LOOP n,pos` | `M n,pos` / `L n,pos` | **1.4** start song n at a position: `SONG 201,0:30`, `LOOP 201,25%` |
| `SEEK bus,pos` | | **1.4** jump in what is playing: bus 1 = the music (`MUSIC`), 2 = the song: `SEEK 1,4:00`, `SEEK 2,0` (back to the start) |
| `VOL n` | `V n` | master volume 0 (silent) to 15 (full) |
| `VOL bus,n` | `V bus,n` | **1.4** volume 0-15 of one bus: 1 music, 2 songs, 3 live MIDI, 4 chip tunes, 5 live chips, 6 sound effects (0 = master, as `VOL n`) |
| `BUSPAN bus,p` | `BP bus,p` | **1.4** balance of a bus: 0 left, 128 centre (the default), 255 right; bus 0 = all of 1-6 |
| `VOICEVOL v,n` | `VC v,n` | **1.4** volume 0-255 of sfx voice v (0-15; for programs that play on fixed voices) |
| `WAIT SFX [n]` / `WAIT SFX 'NAME'` | `WS` | **1.4** / **sfx library** the next `PRINT #-2` waits until sound effect n, or the named effect, or every sound effect has finished. See below |
| `SAVE 'NAME',n,...` | `SA` | **1.4** keep up to 120 numbers (-32768 to 65535) under NAME on the Pi's SD card; they are still there after a power cut. See below |
| `LOAD 'NAME'[,i]` | `LD` | **1.4** ask for numbers i to i+3 (from 0) of NAME; read them with the `AVBRX` helper (`USR0(0)`-`USR0(3)`) |
| `SAY 'text'` | `SY` | **1.4** the Pi speaks the text (as sound effect 255; `WS` waits for it). Needs flite on the Pi |
| `SFX 'NAME'` | `S 'NAME'` | **sfx library** play a named sound effect (the usual volume, pan and output extras still work). See below |
| `SOUNDS` / `SOUNDS i` | `SN` | **sfx library** list the named effects (read with `AVBRX`, like `DIR i`). See below |
| `GAME 'NAME'` | `GM` | **REV-8** this program is game NAME: from now on `SAVE`, `LOAD`, `HISCORE`, `DIR`, `KILL` and `LOADS` use that game's own folder on the Pi (`/sbdata/games/NAME`). `GAME` alone goes back to the shared folder. See below |
| `HISCORE 'NAME',score` | `HS` | **REV-8** put a score with a name or initials into the game's top-10 table; the answer is the place (1-10, 0 = not good enough) |
| `HISCORE i` / `HISCORE CLEAR` | `HS` | **REV-8** ask for entry i (1-10) of the table: score and name (read with `AVBRX`); `HISCORE CLEAR` empties the table |
| `DIR` / `DIR i` | `DR` | **file cabinet** list the names and sizes in the current folder (read with `AVBRX`, like `HISCORE i`). See below |
| `KILL 'NAME'` | `KL` | **file cabinet** delete NAME (the same as `SAVE 'NAME'` with no numbers) |
| `SAVE 'NAME','text'` | `SA` | **file cabinet** keep the text under NAME on the Pi (same 8-character name as a number save). See below |
| `LOADS 'NAME'[,i]` | `LS` | **file cabinet** ask for the text of NAME starting at character i (0 = the start); read with `AVBRX`. See below |
| `DATE` | `DT` | **clock** the Pi's local date: `USR0(0)` year, `USR0(1)` month (1-12), `USR0(2)` day, `USR0(3)` weekday (0=Sun). See below |
| `TIME` | `TM` | **clock** the Pi's local time: `USR0(0)` hour (0-23), `USR0(1)` minute, `USR0(2)` second, `USR0(3)` weekday. `TI` is `TINT`, so the short form is `TM` |
| `CLOCK` | `CK` | **clock** date and time together: year month day weekday hour minute second, then `USR0(7)` = minutes from UTC (EST -300, EDT -240) |
| `PAIR` / `PAIR i` / `PAIR FORGET i` | | **PAIR** (CAPS3 `0008`) open a 60 s Bluetooth pairing window, list a paired device, or forget one (read with `AVBRX`). No short word for PAIR itself (`PR` is `PRIORITY`). See below |
| `PAIR KEYBOARD` / `PAIR MOUSE` / `PAIR PAD` / `PAIR KEYS` | `PAIR KB` / `PAIR MS` / `PAIR PD` / `PAIR KM` | **PAIR** same window, but only offer that type (KEYS = keyboard or mouse, not a pad). Plain `PAIR` offers any HID. See below |
| `PAIR YES` / `PAIR NO` / `PAIR PIN n` | | **PAIR** confirm a found device (status 10) or a numeric confirmation (status 7), or send a host PIN (0-999999). The pairing code itself is printed on the CoCo screen only (no `SAY`). See below |
| `KEY` | `KY` | **HID** (CAPS3 `0020`) next queued key from a paired (or USB) keyboard, in CoCo ASCII (`USR0(0)` = code, 0 if none; `USR0(1)` remaining; `USR0(2)` modifiers). Poll only: it does not hook `INKEY$` or `INPUT`. `IK` is already `INK`. See below |
| `MOUSE` / `MOUSE 0` / `MOUSE 1` / `MOUSE 2` | `MS` | **HID** (CAPS3 `0020`) a paired (or USB) mouse. Bare `MOUSE` = position **0-255** X and Y plus buttons; `MOUSE 0` = position 0-63 plus buttons; `MOUSE 1` = recenter to the middle and read (128,128, same 0-255 reply); `MOUSE 2` = raw deltas since the last `MOUSE 2`. Only those four forms. 1 Dec 2026 layout (a deliberate breaking renumber before release). Not a `JOY` pad. See below |
| `REMOTE` | `RM` | **remote** (CAPS3 `0040`) next queued button from a BLE remote-style pad (arrow keys + Select, no QWERTY). `USR0(0)` is the linux `KEY_*` code (0 if none), `USR0(1)` remaining, `USR0(3)` how many such remotes are connected. Presses only. See below |
| `STOP` | | stop everything |
| `STOP SONG` | | stop only the song |
| `STOP SFX` | | stop only the sound effects |
| `PAUSE` / `RESUME` | | pause and resume the song |
| `RESET` | | stop listening to BASIC and reset the HDMI screen like `VRESET` (use it as the last line; see below) |
| `BAUD n` | `BD n` | **REV-16** tell the Pi the program is about to change its speed (n = 600 or 9600); send it at the OLD speed, just before the `POKE 150` (see "Sticky speed") |
| `MODEM` `[n]` | | **REV-17 / 17b** enter Hayes telnet modem mode. Plain `MODEM` keeps the current BASIC speed; `MODEM n` replies OK at that speed then switches the UART to `n` (300, 600, 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200). A bad `n` is ERROR at the old speed and stays in BASIC. A line that starts with `AT` while already in BASIC also enters, at the current speed. See `docs/MODEM.md`. |
| `PRINTER` [`'NAME'`] | `LP` | **printer** (CAPS3 `0080`) start a Line Printer VII job; pages are saved as a US Letter PDF in `/sbdata/print/`. The optional name is 1-8 letters or digits. `L` stays `LOOP`. See `docs/PRINTER.md`. |
| `PRINTER DEBUG ON` / `OFF` | `LP DEBUG ON` / `OFF` | **printer** keep or delete the temporary `.prn` after a successful PDF. Debug is off by default. The Pi saves your choice in `/sbdata/print/debug`. |
| `PRINTER JOB` | `LP JOB` | **printer** last-job status (frame `30`); read with `AVBRX` (`USR0(0)` first). |
| `GET 'NAME',x1,y1,x2,y2` / `GET (x1,y1)-(x2,y2),'NAME'` | `GT` | **pictures** (CAPS3 `0100`) copy an inclusive rectangle from the draw layer only and save it as `NAME.PNG` (1-8 letters or digits). Read the status with `AVBRX`: `USR0(0)` = 0 ok, 1 bad name, 2 bad rectangle, 3 catalog full (32), 4 I/O, 5 not found; `USR0(1)`/`USR0(2)` width and height; `USR0(3)` free slots. Timeout is `-32768`. See below. |
| `PUT 'NAME',x,y[,action]` / `PUT (x,y),'NAME'[,action]` | `PU` | **pictures** stamp that PNG onto the draw layer at x,y. Action is `PSET` (default), `PRESET` (colour `XOR 63`), `AND`, `OR` or `NOT`. Only opaque source pixels are applied. An optional second corner clips. |
| `PAINT x,y[,c[,border]]` / `PAINT (x,y)[,c[,border]]` | `PI` | **pictures** 4-connected fill on the draw layer. With a border, stop at that colour (a no-op if you start on it). With only a colour, fill every touching pixel of the start colour. With neither, use the current pen. Empty (coverage 0) is its own colour. |
| `DRAW 'string'` | `DW` | **pictures** Extended Color BASIC DRAW: `UDLR` `EFGH`, `M` abs/rel, `B`/`N` prefixes, `C` colour, `S` scale (default 4 = one pixel per unit), `A` 0-3 CCW in screen space. `X` is skipped. The cursor starts at 0,0; `CLS` and `DCLS` reset it. |
| `PSET x,y[,c]` / `PRESET x,y` | `PS` / `RS` | **pictures** point aliases. `PSET` with a colour also updates the pen (`COLOR` then `PLOT`); without a colour it plots in the current pen. `PRESET` plots the `CLS` background and does not change the pen. |
| `KILPIC 'NAME'` | `KP` | **pictures** delete the effective `NAME.PNG` (the game copy if one is set, otherwise the shared one). `IMAGES` / `IMAGES i` lists the catalog (no short word: `IM` is `IMAGE`). |
| `SPRITE n,x,y,'NAME'` | `SP` | **pictures** use a GET picture as sprite n (instead of `frame[,sheet]`). `MOVE`, paths, `SCALE`/`ROTATE`, `FLIP` and `HIT` then work on it. `SPRITE n,x,y,frame[,sheet]` still uses a sheet and clears the picture binding. |

Examples: `PRINT #-2,"S5"`, `PRINT #-2,"S5:S7"`, `PRINT #-2,"VOL 10:LOOP 97"`,
`PRINT #-2,"S";N` (N is a number variable; BASIC prints it as `S 5`, which is fine).

A word the Pi doesn't understand is skipped up to the next `:`, and the rest of the line still runs.
Lines longer than 96 characters are ignored.

## SOUND from Color BASIC

On the standalone PLAYDEMO.DSK run `RUN"PLAYDEMO"` for piano and bass,
then Q and `RUN"SOUND"` for tones. Press 1 for three rising notes, 2
for overlapping left and right tones or 3 for a bass loop with a lead
tone. Press S during the first four seconds of test 3 to silence the
lead while the bass continues. Q stops both and exits.

V1.3.0 accepts `PRINT #-2,"SOUND pitch,duration"`. The CoCo's own
`SOUND` keyword still uses its local audio. This version sends tones to
the Pi and BASIC continues immediately. Try this on the normal printer link.

```basic
10 PRINT #-2,"BASIC MODE"
20 PRINT #-2,"SOUND 89,15"
30 PRINT #-2,"SOUND 125,15"
40 PRINT #-2,"SOUND 147,15"
50 PRINT "THE COCO IS FREE"
```

Both numbers range from 1 to 255. Higher pitches give higher notes.
Duration 15 is one second. The stepped waveform and pitch approximate
the normal-speed NTSC [Color BASIC ROM](https://techheap.packetizer.com/computers/coco/unravelled_series/color-basic-unravelled.pdf#page=42)
at A94B–A98F, without interrupt jitter or changes from CPU speed POKEs.
Pitch 89 gives about 260 Hz. The pitch value is neither hertz nor a MIDI key.

Optional fields are `SOUND pitch,duration,volume,pan,voice` in that order.
Volume is 0–255 (default 255), pan is 0 left through 128 centre to 255 right,
and voice is 1–8 (default 1). Each voice queues up to 256 tones including
the current one. A full queue rejects the next tone. Use one command per
line. With BASIC variables use `PRINT #-2,"SOUND ";P;",";D`.

```basic
10 PRINT #-2,"BASIC MODE"
20 PRINT #-2,"SOUND 89,60,160,0,1"
30 PRINT #-2,"SOUND 147,60,160,255,2"
```

These parts overlap as soon as each command arrives. `STOP SOUND 2` clears
the second voice and `STOP SOUND` clears all tones, leaving PLAY music
alone. Tones follow the default output and SFX bus volume and balance
(bus 6). They share `STOP SFX` and the unnumbered `WAIT SFX` with effects
but use none of the 16 sample slots. They need no sound bank.

## PLAY from Color BASIC

AV_Banger supports background music using Extended Color BASIC notation. Send the
score through the printer port. A plain `PLAY "CDE"` still uses the CoCo's
own sound hardware. Here is a rising piano scale from middle C.

```basic
10 PRINT #-2,"BASIC MODE"
20 PRINT #-2,"STOP PLAY"
30 PRINT #-2,"PLAY T4O2L4CDEFGABO3C"
40 PRINT "THE COCO IS FREE"
```

The Pi plays the notes while BASIC continues. Unlike the ROM command,
the next BASIC line runs immediately. More notes on the same voice queue
behind the previous ones. Settings persist on each voice across lines.
Use one PLAY command per PRINT line, up to 96 printable characters
including the keyword. Spaces and case are ignored. Semicolons inside
the string separate music instructions. Use a semicolon **outside** the
quotes to send a BASIC variable, as in `PRINT #-2,"PLAY ";A$`.

### Writing a tune

| Score | Meaning |
|---|---|
| `C D E F G A B` | Notes in ascending order. Add `#` or `+` for sharp, `-` for flat. Use C for B sharp and B for C flat. |
| `1` through `12`, or `N1` through `N12` | Chromatic notes from C through B. Separate adjacent numbers, e.g. `1;3;5`. |
| `O1` to `O5` | Octave. Default `O2` has middle C (MIDI 60). Use `O3C` after `O2B` for the next C. |
| `L1` to `L255` | Duration denominator. Default `L4` is a quarter note. Each dot after the number adds half the base length. `L4.` lasts three eighths. |
| `P1` to `P255` | Rest for that denominator. `P4P8` rests for three eighths without changing L. |
| `T1` to `T255` | Tempo multiplier, default 2. Larger is faster. This is not beats per minute. |
| `V0` to `V31` | Note velocity, default 15. Zero uses the note's time silently. |
| `+`, `-`, `>`, `<` after O, L, T or V | Add one, subtract one, double or halve the setting. `O+CEG` goes up one octave. `T>` doubles the tempo. |

The scheduler follows the NTSC ROM timer. Every 1/60 second subtract
tempo × denominator from 255 until the timer reaches zero or below.
A dot adds half of 255 before rounding the timer down. At T2, L4 lasts
32 ticks. The synth uses equal-tempered pitches and the selected bank's
attack and release. It does not reproduce the original DAC waveform.

### A duet

```basic
10 PRINT #-2,"BASIC MODE"
20 PRINT #-2,"STOP PLAY"
30 PRINT #-2,"PLAY HOLD"
40 A$="T4O2L4CDEFGABO3C"
50 B$="T4O1L2CGEC"
60 PRINT #-2,"PLAY LOOP 1,0,";A$
70 PRINT #-2,"PLAY LOOP 2,32,";B$
80 PRINT #-2,"PLAY GO"
90 PRINT "PRESS ANY KEY TO STOP"
100 IF INKEY$="" THEN 100
110 PRINT #-2,"STOP PLAY"
```

See [PLAYDEMO.BAS](../coco/basic/PLAYDEMO.BAS) for keyboard controls.
This example is in the source tree. No new mirror disk is required.

| Command inside PRINT #-2 | Effect |
|---|---|
| `PLAY score` | Voice 1, initially piano. |
| `PLAY voice,program,score` | Choose voice 1–8 and General MIDI program 0–127. Piano is 0, acoustic bass 32 and violin 40. |
| `PLAY LOOP voice,program,score` | Replace the voice with a repeating phrase. A new nonempty tune replaces the loop. `PLAY LOOP score` uses voice 1. |
| `PLAY HOLD` and `PLAY GO` | Hold back new note starts, then release all queued parts together. An already sounding note finishes normally. |
| `PLAY VOL 2,180` | Set voice 2's live level, 0–255. |
| `PLAY PAN 1,64` | Pan voice 1 from left (0) through centre (128) to right (255). |
| `BUSROOM 3,180` | Place the whole live MIDI bus behind you on a compatible surround output. `BUSFRONT 3` restores the front pair. |
| `STOP PLAY 2` | Release voice 2 and clear its queue and settings. Other voices continue. |
| `STOP PLAY` | Release every PLAY voice, reset voice settings and cancel HOLD. `PLAY STOP` also works. Plain `STOP` stops all audio. |

PLAY shares live MIDI bus 3, including its sound bank, route and surround
position. Songs use a separate synth. If mixing raw MIDI with PLAY, keep
raw messages on MIDI channels 1–7 or drums on 10. PLAY voices use channels
8, 9 and 11–16 (one-based). A synth reset, panic or bank change clears
the music and definitions. With live MIDI disabled PLAY is unavailable.

### Reusing a phrase or numeric variable

The Pi cannot read the CoCo's variables directly. Send their values first
for existing scores containing `XA$;` or `=N;`. Resend a definition when
its value changes. End each reference with a semicolon.

```basic
10 PRINT #-2,"BASIC MODE"
20 A$="CEG":N=4
30 PRINT #-2,"PLAY DEF A$,";A$
40 PRINT #-2,"PLAY LET N,";N
50 PRINT #-2,"PLAY O2T=N;L8XA$;O+XA$;"
```

Names have a letter and an optional second letter or digit. There are
26 string and 26 numeric slots (0–255). Definitions survive STOP PLAY.
A voice can queue 256 notes and rests plus the current note. Split long
tunes across lines. Each submission allows eight nested phrase calls
and 1,024 score instructions including separators. Overflow, missing
references and invalid scores leave the prior music intact. The fast
helper reports a command error. Plain printer mode has no error reply.

## Scalable text on graphics screens

Use the graphics entry point shown by your mirror, then send these commands
over the active BASIC link. The [AVBTYPE example](../coco/basic/AVBTYPE.BAS)
shows both built-in styles on one screen.

```basic
10 PRINT #-2,"MODE 12:CLS 0"
20 PRINT #-2,"FONT 1:TEXTSIZE 4"
30 PRINT #-2,"INKRGB 80,255,160"
40 PRINT #-2,"CENTER 1,'AV_Banger'"
50 PRINT #-2,"TEXTXY 100,200,'Pixel placement'"
60 PRINT #-2,"PRINT@ 360,'Row six'"
```

With the built-in terminal font at 4× each cell is 32×48 pixels.
A 1920×1080 canvas fits 60 columns and 22 full rows. The top left
cell is 0. Multiply the row by the column count and add the column to
get the PRINT@ position. Use single quotes around the text inside the
command. For longer strings keep each serial line within 96 characters.

| Command | Effect |
|---|---|
| `FONT 0` | Original 8×8 graphics font |
| `FONT 1` | 8×12 terminal style derived from the mirror font |
| `TEXTSIZE 1` through `TEXTSIZE 8` | Multiply the selected font's width and height |
| `INKRGB 255,160,0` | Set the text colour directly with a transparent background |
| `INK 63,0` | Return to indexed ink and paper |
| `TEXTXY 12,25,'Hi'` | Start at an exact canvas pixel, independent of the window |
| `CENTER 2,'Title'` | Centre on row 2 of the active window |
| `PRINT@ 42,'Ready'` | Print at cell 42 of the active window and advance its cursor |
| `TCLS` | Clear the text layer and leave graphics intact |

A bank's own fonts take precedence. Font and size changes affect subsequent
text and live numeric HUD slots. Existing text stays where it was printed.
Use `TCLS` before replacing a label with a smaller one, or clear its window.
The CoCo text mirror is independent of these settings.

## CoCo display modes

Send the mode inside a quoted AV_Banger command. A plain BASIC PMODE
statement controls the CoCo's own display. On a cold serial link send
`BASIC MODE` first so the receiver can distinguish PMODE from MODE.
If the mirror is active, use its graphics entry point first.

```basic
10 PRINT #-2,"BASIC MODE"
20 PRINT #-2,"PMODE 0:CLS 0"
30 PRINT #-2,"RGB 255,160,32:BOX 0,0,256,192"
40 PRINT #-2,"LINE 0,0,255,191"
50 PRINT #-2,"PIXEL 128,96,0,255,255"
```

Try changing line 20 to `20 PRINT #-2,"PMODE 4:CLS 0"`.
The same drawing uses finer pixels. PMODE takes one number, with no page
argument. Every PMODE uses 0–255 and 0–191 for drawing. For CoCo 3
coordinates try `PRINT #-2,"HSCREEN 4:CLS 0:RGB 0,255,128:LINE 0,0,639,191"`.
Use `ASPECT 0` for square pixels, `ASPECT 1` for a 4:3 picture or
`ASPECT 2` to fill the screen. Set aspect after selecting a mode.
See the [full mode table](VIDEO.md#screen-resolutions).

## Direct 24-bit drawing

Update both the Pi daemon and renderer. With the serial link active and
the mirror switched to graphics, try this on a 1920×1080 display.

```basic
10 PRINT #-2,"MODE 4:CLS 0"
20 PRINT #-2,"RGB 24,160,255:LINE 0,0,1919,1079"
30 PRINT #-2,"PIXEL 960,540,255,128,0"
40 PRINT #-2,"CIRCLE 960,540,80"
```

The line and circle share a blue pen. The orange centre pixel has its own
colour. Each red, green and blue component ranges from 0 to 255. Mode 4
uses the actual display size. Adjust the coordinates for smaller displays.
Direct colour works in modes 0–12. Use `COLOR 7` to resume indexed drawing.
Changing a palette entry affects only indexed pixels. See [video](VIDEO.md)
for the 6809 packet and picture limitations.

## Short words, bus volume and balance, WAIT SFX (1.4, Nov 25 2026, CAPS2 `0800`)

**Short words.** Every long word has a one- or two-letter short form, so lines are quick to type and
`PRINT #-2` strings stay short. The Pi spells a short word out before it reads the line, so
`PRINT #-2,"SP 0,10,20,0:MV 0,90,20,30"` is exactly `SPRITE 0,10,20,0:MOVE 0,90,20,30`. A short word is
only recognised as a whole word (`SPX` is not `SP` + `X`), never inside quoted text, and the long words
keep working. Put `:` between video words.

| Group | Short word = long word |
|---|---|
| Sprites | `SP` SPRITE, `FR` FRAME, `MV` MOVE, `HD` HIDE, `SH` SHOW, `FL` FLIP, `PR` PRIORITY, `AN` ANIM, `PH` PATH, `XP` STOP PATH, `SZ` SCALE, `RT` ROTATE |
| Questions | `WH` WHERE, `HT` HIT, `TH` HITTILE, `TA` TILEAT, `JY` JOY, `GB` GRAB |
| Map | `MP` MAP, `SC` SCROLL, `SV` SCROLLV, `TL` TILE, `CA` CAMERA |
| Screen and text | `MD` MODE, `BK` BANK, `IM` IMAGE, `VR` VRESET, `CO` COLOR, `RG` RGB, `PX` PIXEL, `IK` INK, `TX` TEXT, `PT` PRINT, `NM` NUM, `NA` NUMADD, `BR` BAR, `BG` BEGIN, `CM` COMMIT, `FI` FADE IN, `FO` FADE OUT, `TI` TINT, `TO` TINT OFF |
| Sound | `M` SONG, `L` LOOP, `S` SFX, `V` VOL (as before), `MU` MUSIC, `CH` CHIP, `PN` PAN, `BP` BUSPAN, `VC` VOICEVOL, `WS` WAIT SFX |
| Stop | `XS` STOP SFX, `XM` STOP MUSIC, `XC` STOP CHIP, `XG` STOP SONG, `XP` STOP PATH (plain `STOP` has no short word) |
| Saving and speech (Nov 26 build) | `SA` SAVE, `LD` LOAD, `SY` SAY |
| Games and high scores (REV-8) | `GM` GAME, `HS` HISCORE (`HS CLEAR` = `HISCORE CLEAR`) |
| File cabinet (CAPS3 `0004`) | `DR` DIR, `KL` KILL, `LS` LOADS (`SA` also saves `'text'`) |
| Date and time (clock) | `DT` DATE, `TM` TIME, `CK` CLOCK (`TI` is TINT) |
| Bluetooth pairing (CAPS3 `0008`) | none (`PAIR` has no short word: `PR` is `PRIORITY`, `BP` is `BUSPAN`) |
| Named sounds (CAPS3 `0010`) | `SN` SOUNDS (`S` / `WS` also take a name: `S 'BOOM'`, `WS 'BOOM'`) |
| Keyboard and mouse (CAPS3 `0020`) | `KY` KEY, `MS` MOUSE (`MS` = 0-255 position, `MS 0` = 0-63, `MS 1` = recenter and read, `MS 2` = deltas; `IK` is already `INK`) |
| Pictures (CAPS3 `0100`) | `GT` GET, `PU` PUT, `DW` DRAW, `PI` PAINT, `KP` KILPIC, `PS` PSET, `RS` PRESET (`IM` is already `IMAGE`, so `IMAGES` has no short word; `DR` is `DIR`, `PT` is `PRINT`, `PR` is `PRIORITY`, `FI` is `FADE IN`, `FL` is `FLIP`) |

The rules: stop words are `X` + the first letter of what they stop (`XG` for the song); the old one-letter
words `M` `L` `S` `V` stay; no short word is also a long word.

**Volume and balance per bus.** `VOL n` is still the master volume (0-15). `VOL bus,n` sets one bus, also
0-15: 1 music (`MUSIC`), 2 songs (`SONG`/`LOOP`), 3 live MIDI, 4 chip tunes (`CHIP`), 5 live chips,
6 all sound effects. `BUSPAN bus,p` moves a bus left or right like a balance knob: 0 left, 128 centre,
255 right; the side it moves away from gets quieter and the other side stays at full. `BUSPAN 0,128`
puts every bus back in the middle. It is a balance, not a fold: `BP 2,0` leaves the song's own left channel on the left speaker and silences the right (it does not mix the right into the left). The journal logs every change (`BUSPAN: bus 2 balance 0 (left)`). `AVBPAN` on the disk demonstrates it step by step. One sound effect still has its own pan: `S n,vol,pan,out` and
`PAN voice,p` (1.3). Multichannel (5.1/7.1) music isn't balanced by `BUSPAN`.

**WAIT SFX.** `PRINT #-2,"WAIT SFX 3"` makes the Pi hold the printer line BUSY after that line until no
copy of sound effect 3 is playing (`WAIT SFX` alone: until no sound effect is playing). BASIC waits for
READY before every character it prints, so the **next** `PRINT #-2` waits. To wait right there, follow it
with an empty `PRINT #-2` (the Pi ignores empty lines):

```
80 PRINT #-2,"S 1"
90 PRINT #-2,"WS 1":PRINT #-2
100 PRINT "BANG IS OVER"
```

* Looping sound effects never finish, so `WAIT SFX` doesn't wait for them.
* The Pi waits at most 10 seconds, then lets BASIC go on.
* The wait starts after the whole line, so put `WAIT SFX` last on its line.
* Nothing comes back on the line; no machine-code helper is needed. It works at 600 and 9600.
* Machine code can ask the same with frame `15` (see `PROTOCOL_V1.md`).

## Saving numbers and speech: SAVE, LOAD, SAY (1.4, Nov 26 2026, CAPS2 `1000` / `2000`)

`coco/basic/AVBSAVE.BAS` (on `AVBBASIC.DSK`) keeps a per-game high-score table with initials (see
"Games and high scores" below), counts its games with `SAVE`/`LOAD`, and speaks the score.

```
70 PRINT #-2,"LOAD 'HISCORE'":H=USR0(0):P=USR0(1)
80 IF H=-32768 THEN H=0:P=0
90 PRINT #-2,"SAY 'THE HIGH SCORE IS";H;"'"
100 PRINT #-2,"WS 255":PRINT #-2
140 PRINT #-2,"SAVE 'HISCORE',";H;",";P:R=USR0(0)
```

**SAVE.** `SAVE 'NAME',n1,n2,...` keeps the numbers on the Pi's SD card (`/sbdata/save/NAME.SAV`, or the
game's own folder after `GAME 'NAME'`), so they
survive a power cut and a restart. NAME is 1 to 8 letters or digits in single quotes (`'HISCORE'`,
`'LEVEL2'`; small letters count as capitals). Each number is -32768 to 65535 and is kept as one 16-bit
word (65535 comes back as -1: `USR0` gives signed numbers). One SAVE replaces everything kept under that name.
`SAVE 'NAME'` with no numbers deletes it. A line holds about 15 five-digit numbers; use more names if you
need more. The Pi keeps at most 64 names of up to 4 KB each (per game folder). One BASIC `SAVE` of numbers still holds about 15 five-digit numbers on a line (at most 120 in the frame); a longer blob is for a text note or for machine code.

SAVE answers like a question, so a program can check it (or ignore it):
`USR0(0)` 0 = saved, 1 bad name, 2 too many numbers, 3 all 64 names used, 4 the Pi can't write its card;
`USR0(1)` = bytes kept (2 per number), `USR0(2)` = names still free.

**LOAD.** `LOAD 'NAME'` asks for the first four numbers; `LOAD 'NAME',i` for numbers i to i+3 (i 0-119).
Read them with the `AVBRX` helper (see "Collisions and positions" above, lines 1000 onwards of
`AVBHIT.BAS` / `AVBSAVE.BAS`): `A=USR0(0)` listens, `USR0(1)`-`USR0(3)` give the other three. A number that
was never saved (no such name, or past the end) is -32768, the same value as "no answer".
Ask one question (`LOAD`, `SAVE`, `WHERE`, `HIT`, ...) per line: only the last one of a line is answered.

**SAY.** `SAY 'text'` speaks the text through the Pi's sound. The words are sound effect 255 on a free
sound-effect voice, so `VOL 6,n` and `BUSPAN 6,p` change them, `WS` or `WS 255` waits for them, and
`STOP SFX` / `STOP` cut them off (and drop sentences still waiting). Several `SAY`s are spoken one after
another (up to 4 waiting). The text is everything between the single quotes, so it can't contain `'`;
the closing quote may be left off, and then the text runs to the end of the line. To speak a number,
print it into the line: `PRINT #-2,"SAY 'YOUR SCORE IS";S;"'"`. The speech program (`flite`) makes a
sentence in a moment (10-20 ms on a PC; not yet measured on the Pi) while BASIC goes on; `WS` also waits
while the sentence is still being made. Without a speech program on the Pi, `SAY` does nothing
(CAPS2 bit `2000` tells machine code whether it works). A sound-effect file numbered 255 is replaced by
the speech.

Machine code uses frames `16` (save), `17` (load bytes), `18` (load four words) and `19` (say); see
`PROTOCOL_V1.md`.

## Named sound effects and speech: SFX 'NAME', SOUNDS, SAY (CAPS3 `0010`, 30 Nov 2026)

`coco/basic/AVBSAY.BAS` (on `AVBBASIC.DSK`) lists the library, plays a few effects by name, and speaks a short line.

```
70 PRINT #-2,"SOUNDS":S=USR0(0):N=USR0(1)
80 IF S=-32768 THEN PRINT "NO SOUND LIBRARY":GOTO 400
220 PRINT #-2,"S 'BEEP'":PRINT #-2,"WS 'BEEP'":PRINT #-2
260 PRINT #-2,"SY 'SOUNDS AND SPEECH ARE READY'"
270 PRINT #-2,"WS 255":PRINT #-2
```

**SFX 'NAME'.** Play a named effect the same way as `SFX n`. The short form works: `S 'BOOM'`. The usual extras still work: `SFX 'BOOM',vol`, `SFX 'BOOM',vol,pan`, `SFX 'BOOM',vol,pan,out`. Names are 1 to 8 letters or digits, like a SAVE name (`'BOOM'`, `'SHOT'`; small letters count as capitals). An unknown name is ignored (and logged). Numbered `SFX n` / `S n` is unchanged.

The Pi ships sixteen built-in effects, generated for AV_Banger (CC0, no recordings and no ROM): ALARM, BEEP, BLIP, BONUS, BOOM, BOOP, COIN, CRASH, HIT, JUMP, LASER, POWER, RING, SWEEP, THUD, ZAP. They live in `/sbdata/sfx` as `NAME.wav` (or `NNN-NAME.wav`). Drop your own `SHOT.wav` in that folder and play `SFX 'SHOT'` after a cocomixer restart. Existing numbered files (`001.wav` and so on, including CoCoWar's YES sample) are never overwritten; SAY stays sound effect 255.

**WAIT SFX 'NAME'.** `PRINT #-2,"WAIT SFX 'BOOM'"` (or `WS 'BOOM'`) holds the next `PRINT #-2` until that named effect has finished, the same way `WAIT SFX 3` waits for number 3.

**SOUNDS** (short `SN`) lists the effective set, like `DIR`. `SOUNDS` answers: `USR0(0)` 0 = ok, `USR0(1)` = how many names, `USR0(2)` = mixer slots still free, `USR0(3)` = how many of those names come from the current game folder. **SOUNDS i** (i 1-64) is one entry, in alphabetical order: `USR0(0)` = the numbered slot (so you can also play it as `SFX n`), `USR0(1)` = length of the name (0 = no entry i), `USR0(2)` to `USR0(9)` = the name's characters as `ASC` codes, `USR0(10)` = i, `USR0(11)` = names, `USR0(12)` = slots free, `USR0(13)` = 1 if this name is from the current game folder (0 = shared), `USR0(15)` = 0 ok or 5 no such entry. Call `USR0(0)` first; later `USR0(k)` only read that answer.

**Per-game banks.** After `GAME 'NAME'`, `SFX 'X'` / `WAIT SFX 'X'` look first in `/sbdata/games/NAME/sfx` (`X.wav` or `NNN-X.wav`), then in the shared `/sbdata/sfx` library. A game may override a shared name (for that game only); `SOUNDS` shows the effective set and flags game sounds with `USR0(13)=1`. The game bank is loaded into RAM when you send `GAME` (and the shared library at start), so play-by-name never waits on the disk. `GAME` with no name goes back to the shared library only. Other games are not affected.

Named effects use the same 16 voices and bus 6 as `SFX n`. They mix with songs, music, chip tunes and `SAY`. `STOP SFX` / `STOP` cut them off. Machine code uses frame `2B` (CAPS3 bit `0010`); see `PROTOCOL_V1.md`.

**SAY** is unchanged: `SAY 'text'` / `SY`, sound effect 255, `WS 255` waits for it. It needs `flite` on the Pi (CAPS2 bit `2000`).

## Games and high scores: GAME, HISCORE (REV-8, Nov 26 2026, CAPS3 `0001`)

Each game keeps its saves and its high-score table in **its own folder** on the Pi, so two games can both
use `SAVE 'LEVEL'` or keep a top 10 without mixing them up.

**GAME.** Send `GAME 'NAME'` once, near the start of the program (after `BASIC MODE`). NAME is 1 to 8
letters or digits, like a save name (`'COCOWAR'`, `'ZAXXON2'`; small letters count as capitals). From then
on `SAVE`, `LOAD`, `HISCORE`, `DIR`, `KILL` and `LOADS` use the folder `/sbdata/games/NAME` on the Pi (made on the first save).
`SFX 'X'` and `WAIT SFX 'X'` then also look first in that game's `sfx` folder (`/sbdata/games/NAME/sfx`), and only after that in the shared library; `SOUNDS` lists the effective set (see "Named sound effects" below).
`GAME` on its own (or `GAME ''`) goes back to the shared folder `/sbdata/save`, which is also where
everything goes when a program never sends `GAME`, exactly as before. The game stays chosen until the next
`GAME` or until the Pi restarts, so **every program that saves should send its own `GAME` line** (otherwise
it saves into the folder of the game that ran before it). `GAME` answers like a question:
`USR0(0)` 0 = ok (1 = bad name, the game is not changed; -32768 = this Pi has no game folders),
`USR0(1)` = names saved in that folder, `USR0(2)` = names still free, `USR0(3)` = high scores in its table.

**HISCORE 'NAME',score** puts a score into the game's top-10 table. NAME is the player's name or initials,
1 to 10 characters in single quotes (anything but `'`; spaces at either end are dropped, a longer name is cut
to 10). The score is 0 to 99999999. The Pi keeps the table sorted, best first; an equal score goes below the
older one. The answer `USR0(0)` is the place it got, 1-10, or 0 if it was not good enough; `USR0(1)` =
entries in the table now. A name from `INPUT` goes straight in:

```
160 PRINT #-2,"HS '";LEFT$(N$,10);"',";S:K=USR0(0)
170 IF K<1 THEN PRINT "NOT IN THE TOP 10":GOTO 180
175 PRINT "YOU ARE NUMBER";K
```

**HISCORE i** asks for entry i (1-10). The answer has 16 numbers, read with the `AVBRX` helper:
`USR0(0)` = score / 10000 and `USR0(1)` = score MOD 10000 (so a score up to 99999999 fits:
`SC=USR0(0)*10000+USR0(1)`), `USR0(2)` = length of the name (0 = no entry i), `USR0(3)` to `USR0(12)` =
the name's characters as `ASC` codes (turn them back with `CHR$`), `USR0(13)` = i, `USR0(14)` = entries
in the table, `USR0(15)` = 0 ok or 5 no such entry. Printing the whole table:

```
520 FOR I=1 TO 10
530 PRINT #-2,"HS";I:H=USR0(0):L=USR0(2)
540 IF H<0 THEN PRINT "NO ANSWER":RETURN
550 IF L=0 THEN 590
560 N$="":FOR J=1 TO L:N$=N$+CHR$(USR0(J+2)):NEXT
570 PRINT I;TAB(4);H*10000+USR0(1);TAB(14);N$
580 NEXT:RETURN
590 IF I=1 THEN PRINT " (NO SCORES YET)"
600 RETURN
```

**HISCORE CLEAR** (`HS CLEAR`) empties this game's table (answer: `USR0(2)` 0 = done).

* The table is the text file `HISCORE.TXT` in the game's folder (`score name` per line, best first), so
  it can be read, edited or deleted on the Pi. Lines the Pi doesn't understand are skipped.
* `HISCORE i` answers 16 numbers, so it needs the **16-word `AVBRX` (303 bytes in the optimized sources, 307 in the original V1.3.0 sources)**; the older 277-byte helper
  reads only four numbers and returns -32768 for this answer. The new helper reads every older answer too.
* When the program waits for typing (`INPUT`, `LINE INPUT`), sending `PRINT #-2,"BASIC MODE"` before the next
  line (`AVBSAVE.BAS` does this) is no longer needed since REV-16 (sticky speed) but still harmless, and helps on an older Pi.
* Machine code uses frames `1C` (GAME) and `1D` (HISCORE); frame `1E` asks for CAPS3 (bit `0001` =
  these). See `PROTOCOL_V1.md`.

## File cabinet: DIR, KILL, text SAVE, LOADS (CAPS3 `0004`, 29 Nov 2026)

`SAVE` and `LOAD` of numbers, `GAME` and `HISCORE` are unchanged (see above). This adds a small
directory, a clear delete word, and a way to keep a short note — still in the same sandboxed folder
(`/sbdata/save`, or `/sbdata/games/NAME` after `GAME 'NAME'`). Each name still holds one blob of at
most 4 KB (4096 bytes); a folder still holds at most 64 names. Names are still 1 to 8 letters or
digits. Don't mix numbers and text under the same name.

**DIR** (short `DR`) asks how many names are in the current folder: `USR0(0)` 0 = ok, `USR0(1)` =
names saved, `USR0(2)` = names still free. **DIR i** (i 1-64) asks for entry i, in alphabetical
order, like `HISCORE i`: `USR0(0)` = size in bytes, `USR0(1)` = length of the name (0 = no entry i),
`USR0(2)` to `USR0(9)` = the name's characters as `ASC` codes, `USR0(10)` = i, `USR0(11)` = names,
`USR0(12)` = names free, `USR0(15)` = 0 ok or 5 no such entry. `HISCORE.TXT` is not listed (it is
the high-score table, not a SAVE blob).

**KILL 'NAME'** (short `KL`) deletes that name. The answer is the same shape as `SAVE`: `USR0(0)` 0
= done (also if it was not there), 1 = bad name, 4 = the Pi can't write.

**SAVE 'NAME','text'** stores the text as raw characters under NAME (it replaces whatever was there).
The text is everything between the second pair of single quotes, so it can't contain `'`. A BASIC
line to the Pi is at most 96 characters, so a note is about 80 characters in one `PRINT #-2`. For a
longer note, `SAVE 'NAME',@off,'more'` writes starting at byte off (0 = the start) and keeps the rest
of the blob (a gap is zeros), the same way machine code already patches a blob.

**LOADS 'NAME'[,i]** (short `LS`) reads that text. `USR0(0)` is the status (0 ok, 1 bad name, 5 not
saved, 4 can't read), `USR0(1)` is the total length, and `USR0(2)` to `USR0(15)` are up to 14
characters starting at i (0 = the start; past the end is 0). A longer note is read in chunks:
`LOADS 'NOTE'`, then `LOADS 'NOTE',14`, and so on. `LOAD 'NAME'[,i]` still returns four numbers and
is unchanged (i 0-119).

Call `USR0(0)` after every question, even when you only want later words: that is the call that
listens. `USR0(1)` and later only read the last answer. Skipping it after `DIR` or `LOADS` leaves
the previous command's words in the buffer (for example the size and free count from `SAVE`, or a
`LOAD` past-end word of `-32768`, which is outside 0-255 and makes `CHR$` raise `FC ERROR`).

Machine code uses frame `29` (CAPS3 bit `0004`); frames `16` `17` `18` are unchanged, except a blob
may now be up to 4096 bytes (frame `16` still has a one-byte offset, so a patch past byte 255 uses
frame `29`). See `PROTOCOL_V1.md`.

`coco/basic/AVBFILE.BAS` on `AVBBASIC.DSK` (the 15th program) shows `GAME 'AVBFILE'`, a number save, a
short note, `DIR`, `LOAD` / `LOADS` and `KILL`. It uses Extended BASIC (`CLEAR 500,&H7DFF` and
`DEFUSR0=&H7E00`) and the same `AVBRX` helper as `AVBSAVE`. On **Color BASIC 1.x** there is no
`DEFUSR`: the USR address is in memory locations 275 and 276 (the JMP at `$0112`, address at
`$0113`–`$0114`). That is confirmed from Color BASIC Unravelled and the Color BASIC 1.0–1.3 ROM
listing (the hook is initialised to an `FC ERROR` JMP). For `AVBRX` at `$7E00` use
`POKE 275,126:POKE 276,0` instead of `DEFUSR0=&H7E00`. Color BASIC has no `CLEAR n,address`, so also
lower the top of memory (MEMSIZ, bytes 39–40 / `$0027`–`$0028` in the same Unravelled map) to
`$7DFF` before the poke loop, then `CLEAR 200`, for example `POKE 39,&H7D:POKE 40,&HFF:CLEAR 200`.
`INPUT` works in place of `LINE INPUT`.

## Bluetooth pairing: PAIR (CAPS3 `0008`)

### Pair and test a SHIELD remote from a mirror disk

Use a disk containing `PAIR.BAS`. On a CoCo 1 or 2 run `RUN"MIRROR"`. On a CoCo 3 use
`RUN"AVBMIR3"`. At the OK prompt enter `RUN"PAIR"`. The program uses the resident
helper to read replies. It leaves the serial speed and the helper unchanged.

1. Press **P** on the CoCo to scan. On the SHIELD remote hold **Home + Back** together
   until the light flashes. The Pi offers one nearby controller at a time.
2. Check the name (up to 16 characters). Press **Y** on the CoCo only for your
   remote. **N** skips a different device. If a confirmation code appears, verify it
   before accepting. Devices requiring PIN entry need a separate pairing client.
3. When connected, press arrows and Select. Look for UP 103, DOWN 108 and SELECT
   with its button code. Starting with V1.0.1 sequence 5 a short SHIELD Power press should
   report POWER 116 and leave the Pi running. Earlier builds can shut down.
4. **Q** returns to BASIC. An unfinished discovery window expires automatically.
   To retest a paired remote, wake it with an arrow and run `RUN"PAIR"` again.
   A connected remote goes straight to the tester. Press **T** to wait for reconnection
   if the menu appears.

### Pairing command reference

`PRINT #-2,"PAIR"` opens a 60-second pairing window on the Pi (discoverable and pairable only
during that window; then it closes by itself). While the window is open the Pi also *scans* for
HID devices (an Apple keyboard in pairing mode is found by the Pi; it will not usually walk up
to a discoverable adapter on its own). It never auto-bonds. When a matching device is found,
status 10 offers its name; send `PAIR YES` to start bonding or `PAIR NO` to ignore that address
for the rest of the window and keep scanning. Phones and speakers are ignored. Read the answer
with `AVBRX` like `DIR` or `JOY`: `USR0(0)` is the status, `USR0(1)` is seconds left while listening.

`PAIR KEYBOARD` (`PAIR KB`) only offers keyboards, `PAIR MOUSE` (`PAIR MS`) only mice,
`PAIR PAD` (`PAIR PD`) only pads/remotes/generic HID, and `PAIR KEYS` (`PAIR KM`) offers a
keyboard or a mouse but never a pad. Plain `PAIR` offers any of those. The filter is set when
the window opens; a later `PAIR` / `PAIR KEYS` / … while the window is open only reports.
A keyboard is Appearance `0x03C1` or the CoD keyboard bit; a mouse is `0x03C2` or the CoD
pointing bit; generic Appearance `0x0180`, gamepads, joysticks and remotes are pads (never
keyboards). That is why a SHIELD remote is not offered by `PAIR KEYS`.

| Status (`USR0(0)`) | Meaning |
|---|---|
| 0 | idle (nothing going on) |
| 1 | listening (window open; `USR0(1)` = seconds left) |
| 2 | just paired (the window closed because a device paired) |
| 3 | timed out (the window closed with no new pair) |
| 4 | Bluetooth not ready (no adapter / `hci0`, the Pi as it is today before the first BT install) |
| 5 | no such list entry (`PAIR i` / `PAIR FORGET i`) |
| 6 | type this code on the device (then Return). `USR0(2)` / `USR0(3)` hold the digits (see below). The code is shown on the CoCo screen only — the Pi does not speak it |
| 7 | numeric confirmation: send `PAIR YES` or `PAIR NO`. Same digit words as status 6 |
| 8 | the device wants a PIN from the CoCo: send `PAIR PIN n` (`n` is 0-999999, `PAIR PIN 0000` is allowed) |
| 9 | pairing failed (rejected or an auth error) |
| 10 | found a device: show the name and send `PAIR YES` or `PAIR NO`. The window is extended like statuses 6-8. The reply is 16 words (see below) |

A later `PAIR` while the window is open only reports the status (it does not restart the timer).
Statuses 6, 7, 8 and 10 stay until you answer them or the window ends; a later bare `PAIR` does not consume them.
After you have read a "paired", "timed out" or "failed" result (2, 3 or 9), the next `PAIR` opens a new window.
When a passkey appears, or a device is offered (status 10), the window is extended to a fresh 60 seconds.

The pairing code is packed in the 4-word reply so Colour BASIC can print it with no extra frames:
`USR0(2)` is the code divided by 10000 (0 for a 4-digit code), with bit `128` (`&H80`) also set when the code has 6 digits;
`USR0(3)` is the code modulo 10000. Example: 1234 is `0, 1234`; 123456 is `12 + 128, 3456`. `AVBPAIR`, `AVBKEYB` and `AVBMOUSE` print it.
`PAIR YES` / `PAIR NO` / `PAIR PIN n` answer statuses 7, 8 and 10; they return the new status in `USR0(0)`.
On status 10, `PAIR YES` stops discovery (and clears `discovery_wanted`) and then starts bonding
(then a passkey may still appear as status 6/7/8). A transient BlueZ error such as
`ConnectionAttemptFailed` is retried once. Status polls while a window is open do not run
`bluetoothctl`; a bond runs `live_trust_connect` only once.
`PAIR NO` skips that address and goes back to listening — it does not fail the window
(status 7 `PAIR NO` still means reject the numeric confirm, which fails the attempt).

Status 10 uses a 16-word reply, the same `AVBRX` length as `PAIR i` / `DIR i`. After `USR0(0)`
(= 10) and `USR0(1)` (seconds left): `USR0(2)` is the name length L (up to 16), and
`USR0(3)`-`USR0(10)` pack 16 name characters two per word (high byte first), the same packing
as `PAIR i` but starting one word later because seconds kept `USR0(1)`. `USR0(11)` is the type
(1 keyboard, 2 mouse, 3 combo, 4 pad). A short unpack:

    L=USR0(2):N$="":FOR J=0 TO L-1:WW=USR0(3+INT(J/2)):IF (J AND 1)=0 THEN C=INT(WW/256) ELSE C=WW-INT(WW/256)*256
    IF C<0 THEN C=C+256:N$=N$+CHR$(C):NEXT

`PAIR 0` lists how many devices are already paired: call `USR0(0)` first (status 0, or 4 if
Bluetooth is not ready), then `USR0(1)` is the count. `PAIR i` (i 1-64, alphabetical by name)
is one device, 16 words:
status, name length L (up to 16), the name packed two characters per word in `USR0(2)`-`USR0(9)`
(high byte first), i, the count, three words of the Bluetooth address, and 1 if it is connected
now. **REV-21:** these answers come from a list the Pi keeps in memory, in a few milliseconds (they used to take about
2.2 s with three devices, longer than `AVBRX` waits). `PAIR FORGET i` forgets that device (status, 0, count after, 0;
the answer comes at once and the Pi removes the bond right after). From the immediate
mode prompt, send `BASIC MODE` first (after `POKE 149,0:POKE 150,1` if you want 9600), then
`PRINT #-2,"PAIR FORGET 1"`. The first line the Pi sees after speed detection can lose a
leading letter; without a hello, `"PAIR FORGET 1"` used to arrive as `"AIR FORGET 1"` and
be dropped (it is restored in current builds). `USR0` only reads the reply (`USR0(0)` =
status, `USR0(2)` = count after); the forget still runs if the line was received. `USR0`
needs `AVBRX` already loaded (as after `RUN"AVBREMOT"` or `RUN"AVBPAIR"`).

A BLE remote (d-pad or arrow keys plus Select/OK/Enter, and no QWERTY letter keys), once paired,
is claimed as a `JOY` pad: directions as stick steps and the d-pad bits, Select/OK as fire
(button A, bit 0). Other remote keys (Back, Home, Play, volume, mic, and so on) are **not**
visible through `JOY` or `KEY`. Use `REMOTE` / `RM` for those (see below). A Bluetooth QWERTY
keyboard is not a pad (it would otherwise look like a remote because it has arrows and Enter).
Your USB Logitech Dual Action stays pad 0; a SHIELD-style remote is usually pad 1. `AVBJOY`
still talks to pad 0; `RUN"AVBPAIR"` (16th on the disk) still shows `JOY 1` d-pad and Select.
`RUN"AVBREMOT"` (20th) checks whether a remote is already paired/connected (REV-21: it walks the whole list now;
before, the loop went back to entry 1 and never ended when the SHIELD was not the first name), otherwise runs
`PAIR PAD` with Y/N, then names every button via `REMOTE`. `AVBKEYB` and `AVBMOUSE` use `PAIR KEYBOARD` /
`PAIR MOUSE`, so a SHIELD-style remote is not offered; if one still appears under plain `PAIR`, press N to skip it.
`PAIR FORGET i` when you are done. Do not forget a remote you still want to use (`PAIR FORGET` removes the bond).

Keyboards and mice (Bluetooth or USB) are read with `KEY` and `MOUSE`, not `JOY`. See below.
The Pi runs an in-process BlueZ KeyboardDisplay agent (sd-bus) and keeps discovery running for the
whole window (including while a found name, passkey, confirm or host PIN is showing). A classic
Apple wireless keyboard is paired from the Pi: put it in pairing mode, preferably with Bluetooth
turned off on any other computer it was previously paired with so the keyboard does not reconnect
there, then `PAIR KEYBOARD` (or `RUN"AVBKEYB"`; a mouse is `RUN"AVBMOUSE"`).
When the name appears, press Y on the CoCo keyboard; type the on-screen code and Return if status
6 appears. The pairing code is never spoken (`SAY` is not used for it). When you are done,
`PAIR FORGET i` if you want to pair it with another computer again.

Pairing keys are kept on `/sbdata/bluetooth` (bind-mounted over `/var/lib/bluetooth` *after* `sb-data.service` has mounted the real `/sbdata`) so they
survive a locked reboot. The first install also has to enable the Pi's Bluetooth radio (boot
config + `bluetooth.service` starting *after* cocomixer); that needs a separate approval, with
unlock/reboot steps in the handoff. No new packages (BlueZ is already on the Pi). Color BASIC 1.x
uses the same `POKE 275,126:POKE 276,0` as the file cabinet sample, instead of `DEFUSR0`.

Machine code uses frame `2A` (CAPS3 bit `0008`); see `PROTOCOL_V1.md`.

## Keyboard and mouse: KEY, MOUSE (CAPS3 `0020`)

A paired (or USB) keyboard and mouse are polled with `AVBRX`, the same way as `JOY` or `PAIR`.
`KEY` does not hook `INKEY$` or `INPUT`: your program asks when it wants the next key. `IK` is
already `INK`, so the short form is `KY`. A mouse is not a `JOY` pad; use `MOUSE` / `MS`.

`PRINT #-2,"KEY"` then `USR0(0)` first (the listen rule: skipping it leaves leftover words). The
four words are: CoCo ASCII code (0 if the queue is empty), how many keys are still waiting, modifiers,
and the connected flags (`USR0(3)`, see below). The queue holds 32 presses and drops the oldest on overflow; typematic repeats are ignored
(press only). Modifiers: bit 0 Shift, 1 Ctrl, 2 Alt, 3 Caps Lock (held / lock state).

CoCo ASCII: letters and digits are ordinary ASCII (`A` = 65, `a` = 97); Enter = 13; BREAK = 3
(Esc or Ctrl+C); CLEAR = 12 (Delete or Ctrl+L); left / backspace = 8; right / tab = 9; down = 10;
up = 94 (`^`); space = 32. Caps Lock xor Shift for letters, as on a real CoCo.

**MOUSE layout (1 Dec 2026).** One internal pointer position, clamped (it never wraps), starting in the middle. The HDMI
renderer does not draw a pointer; a program that wants one on the HDMI screen can use a sprite. All four
forms answer the same four words: `USR0(0)` = x, `USR0(1)` = y, `USR0(2)` = buttons (bit 0 left, 1 right, 2 middle), `USR0(3)` =
the connected flags (`MOUSE 2` sends deltas in the first two words). Poll with `PRINT #-2,"MOUSE"` then `USR0(0)` first, as for `KEY`.

**Connected flags: word 3 of every `KEY` and `MOUSE` answer (REV-21, 1 Dec 2026).** `USR0(3)` bit 0 (value 1) = a keyboard is
connected now, bit 1 (value 2) = a mouse is connected now. It used to be always 0, so older programs are unaffected, and an older
Pi still answers 0. Any brand works: the Pi decides from what the device can do and how it is attached, never from its name.
Only USB and Bluetooth devices count (the Pi's own HDMI CEC input looks like a mouse and never counts). A mouse that also
reports keys but has no LEDs (the Logitech MX Master 3 is one Bluetooth input node, "keyboard+mouse") counts as a mouse only;
a combo keyboard with a touchpad and a Caps Lock LED counts as both. Read it with bare `MOUSE` (no side effects; `KEY` would take
a key from the queue):

    PRINT #-2,"MOUSE":V=USR0(0):IF V<>-32768 AND (USR0(3) AND 2)<>0 THEN PRINT "MOUSE CONNECTED"
    PRINT #-2,"MOUSE":V=USR0(0):IF V<>-32768 AND (USR0(3) AND 1)<>0 THEN PRINT "KEYBOARD CONNECTED"

| BASIC | short | reply |
| --- | --- | --- |
| `MOUSE` | `MS` | position **0-255** x and y (128,128 in the middle), buttons. No scaling needed on the CoCo |
| `MOUSE 0` | `MS 0` | the same position as **0-63** (32,32 in the middle), buttons: the old bare `MOUSE` |
| `MOUSE 1` | `MS 1` | **recenter** to the middle, clear pending deltas, then read: x y = **128 128** (0-255 terms; 32,32 in 0-63 terms), buttons |
| `MOUSE 2` | `MS 2` | raw **deltas** since the last `MOUSE 2` (signed, clamped to +-32767, then cleared), buttons: the old `MOUSE 1` |

Only bare, 0, 1 and 2 are accepted; `MOUSE 3`, `MOUSE 63`, `MOUSE 255`, `MOUSE 10` and `MOUSE 1,2` are ignored by the
parser. The 0-255 and 0-63 views are one position in evdev REL units, 0-510: 0-255 is half of it and 0-63 an eighth, so the
full hand travel is the same for both and 128 lines up with 32 (a move of +16 units is +8 in 0-255 and +2 in 0-63). The older
build clamped 0-504 and had only the 0-63 view. **Breaking change:** `MOUSE` (bare) used to be 0-63, `MOUSE 1` the deltas and
`MOUSE 0` the recenter; programs written for that need `MOUSE 0`, `MOUSE 2` and `MOUSE 1` respectively. Frame `2E` kinds were
renumbered the same way (`docs/PROTOCOL_V1.md`). Pre-release, so no compatibility shim.

**AVBKEYB and AVBMOUSE (split of the old AVBKEYS).** `AVBKEYS` is gone: one program that opened
`PAIR KEYS` could not add a mouse once a keyboard was paired. The disk now has two dedicated programs.
Both start with the same-line 9600 poke + `BASIC MODE`, title, second hello and `AVBRX` (the first `USR0`
after each `PRINT #-2` is `USR0(0)`), print the BREAK recovery line (`POKE 150,87` then `PRINT #-2,"RESET"`),
and check whether a device is **already connected** before opening any window.

**REV-21 (1 Dec 2026): connected flag, not names.** The first question is a bare `MOUSE`; `AVBKEYB` looks at bit 0 of
`USR0(3)`, `AVBMOUSE` at bit 1. If it is set the program prints `KEYBOARD CONNECTED.` / `MOUSE CONNECTED.` and goes
straight to its loop. Otherwise it prints `NO ... CONNECTED YET. WAKE A PAIRED ONE OR PAIR A NEW ONE.` and opens the
window; every pass of the listening loop asks `MOUSE` again, so a paired device that wakes up (a key press, a click)
also jumps to the loop. The old name search (`PAIR 0`, `PAIR i`, looking for `KEYB` / `KBD` / `MOUSE` / `TRACKP`) is
gone: it missed the "MX Master 3", and the slow list answers it waited for were the root of the 1 Dec 2026
`NO PAIR ANSWER` / "16 PAIRED DEVICE(S)" desync. The **S key** still skips pairing while the window is listening.

**`GOSUB 8000` listens twice before it resends** (`8025 IF V=-32768 THEN V=USR0(0)`): an answer that is merely late
is read as the answer to its own question instead of arriving during the next one. The Pi also drops (and logs) any
answer that would leave more than 500 ms after its line (`AVB_BASIC_ANSWER_MAX_MS`), so a late answer can never be
read as the reply to a newer question. The exit of `AVBKEYB` / `AVBMOUSE` is one cheap sync question
(`C$="MOUSE":GOSUB 8000`) and then `RESET`; they no longer send `PAIR 0` on the way out (`AVBPAIR` lists and forgets).
`AVBPAIR` and `AVBREMOT` ask `PAIR 0` / `PAIR i` only through `GOSUB 8000` and check the shape: a count is taken only
from a 4-word answer (`USR0(10)=0`), and entry i only when `USR0(10)=i`.

**Start once, poll bare `PAIR`.** `AVBKEYB` (`PAIR KEYBOARD`), `AVBMOUSE` (`PAIR MOUSE`), `AVBPAIR` and `AVBREMOT`
(`PAIR PAD`) send the window-start command in a single `PRINT #-2` and read it once. If that one answer is lost
(`-32768`) the program retries only the bare `PAIR` status poll through `GOSUB 8000`, never the start command, so a
retry cannot reopen or restart a window (a typed `PAIR KEYBOARD` / `MOUSE` / `PAD` clears a held status 2 and
opens a new window). All later polls are bare `PAIR`. If the first start line itself never reached the Pi, the
bare `PAIR` that follows opens a window for any HID type; the found name is still shown, so answer N to skip
one you do not want.

`coco/basic/AVBKEYB.BAS` (18th on `AVBBASIC.DSK`, keyboards only): `PAIR KEYBOARD`, a found name with
`Y OR N ON THE COCO KEYBOARD` (INKEY$ polled with IRQs on for about a second between `PAIR` polls), any passkey on
the screen only, auto `PAIR YES` on a numeric confirm, then the type loop: `KEY` is drained with an immediate
re-poll, the idle path delays `FOR W=1 TO 40` so the CoCo BREAK key is still seen, **Esc** (CoCo ASCII 3) ends and
runs the cleanup (one `MOUSE` sync through `GOSUB 8000`, then `GOSUB 8100`: `RESET` and `POKE 150,87`). A `KEY` that never answers (`-32768`) is
retried, then `NO KEY ANSWER` (no `DONE.`). `DONE.` appears only after a pair or an already-paired session.

`coco/basic/AVBMOUSE.BAS` (19th, mice only): `PAIR MOUSE`, the same Y/N handling, then `MOUSE 1` (recenter, reads 128,128)
and a live display on the 32x16 text screen: a status line `X nnn Y nnn B n` (X and Y are the 0-255 values straight from `MOUSE`; buttons: 1 left, 2 right, 4 middle)
and a `+` pointer at column INT(X/8), row INT(Y/16) (the cell under it is saved with `PEEK` and put back with `POKE`, so the status
line is not damaged). It redraws only when X, Y or the buttons change. **Q** on the CoCo keyboard ends and cleans up
(`GOSUB 8100`); a `MOUSE` that never answers is retried, then `NO MOUSE ANSWER`. Magic Mouse tips are printed on
the screen: turn Bluetooth off on the Mac it last used, slide its power switch off and on to enter pairing mode,
and touch gestures are not passed through (only motion and the buttons reach `MOUSE`).

With the real BASIC ROM: `coco/basic/AVBKEYB.BAS`, `AVBMOUSE.BAS`, `AVBPAIR.BAS` and `AVBREMOT.BAS` were run in the
patched XRoar against a Python fake Pi (`tools/xroar_keyb_mouse.py`, scenarios `keyb_paired`, `keyb_pair`,
`keyb_pair_drop`, `mouse_paired`, `mouse_wake`, `mouse_pair`, `mouse_drop`, `pair_pair`, `remot_pair`); the checker
`tools/test_keyb_mouse.py` is part of the quick suite. REV-21 adds `tools/xroar_pair_daemon.py PROGRAM`: the same XRoar
run against the **real daemon** with a fake pair backend that is as slow as `bluetoothctl` on the Pi 3
(`--delay 2200`), and an alignment check that every `PAIR 0` got a 4-word answer and every `PAIR i` the entry for i.

The HID watcher retries a node that is not a keyboard or mouse on the next one-second scan
(it does not skip that inode forever). After a remote or a short-lived hid-generic stub
occupies `/dev/input/eventN`, a real keyboard that appears at the same name — even with a
reused inode — is claimed and `KEY` sees it. `hid: PATH: not a keyboard or mouse` is logged
once per inode; the usual `hid: PATH = NAME (keyboard)` line is logged when it is claimed.
`classify()` treats `EVIOCGBIT` as failure only when the ioctl returns `< 0` (the kernel
returns a byte count on success, not 0).

## Remote buttons: REMOTE (CAPS3 `0040`)

`JOY` only forwards a remote's d-pad and Select/OK. The NVIDIA SHIELD Remote also sends Back, Home,
Menu, Play, Rewind, Fast-forward, Volume up/down, Power, Search/mic, and Video (often the Netflix
or app key). Those linux `KEY_*` codes never appear on `KEY` (that command is CoCo ASCII from a
QWERTY keyboard, and `hidin` does not claim a remote). `REMOTE` (short `RM`) polls a queue of those
presses.

`PRINT #-2,"REMOTE"` then `USR0(0)` first. The four words are: the linux key code (0 if the queue
is empty), how many presses are still waiting, 0, and how many remote-style pads are connected now
(0 means none). The queue holds 32 presses and drops the oldest on overflow; typematic repeats and
releases are ignored (press only). A USB gamepad is not a remote, so its buttons stay on `JOY`
only. If `AVB_JOY=off`, `REMOTE` answers `0 0 0 0`.

Starting with V1.0.1 sequence 5, the NVIDIA SHIELD Remote Power button sends 116
to BASIC. After upgrading, reboot once more if your remote was already
connected during installation. This lets Linux apply the new input rules
before the remote connects. A remote can also control a TV independently.

On a SHIELD remote the useful codes are: 103 UP, 108 DOWN, 105 LEFT, 106 RIGHT, 353 SELECT
(Enter 28 and OK 352 are also named SELECT), 158 BACK, 172 HOME, 139 MENU, 164 PLAY, 168 REWIND,
208 FF, 114 VOL DOWN, 115 VOL UP, 217 MIC (Search / Assistant), 116 POWER, 393 VIDEO. Any other
code can be printed as `KEY` plus the number.

`coco/basic/AVBREMOT.BAS` (20th on `AVBBASIC.DSK`) first looks at `PAIR 0` / `PAIR i` and at
`REMOTE`'s connected count. If a device whose name contains SHIELD or REMOTE is already paired
and connected, it says so and skips pairing. If it is paired but not connected, it asks you to
press a button. Otherwise it runs `PAIR PAD`, shows a found name (the daemon waits up to a second for BlueZ to resolve the name, instead of printing the address), asks `Y OR N ON THE COCO KEYBOARD` (INKEY$ polled with IRQs on for about a second between `PAIR` polls), and handles the
other `PAIR` statuses clearly (listening, passkey, confirm, timeout, failed). An AVBRX no-answer
is retried a few times (sticky status 2 may already be waiting). Each retry first polls
`REMOTE`: if that answers and the connected count is `RC>0`, the program treats it as
paired (`S=2`) and does not need a PAIR frame. After those retries the
program goes back to the status dispatch (`GOTO 180`), so a recovered status 2 prints
`PAIRED` instead of falling through to `PAIR FAILED, STATUS 2`. After `PAIR YES` the main
loop also treats a `REMOTE` connected count (`RC>0`) as success, so a missed PAIR frame is not fatal
once the remote has already been claimed. Only if the retries still see no answer is it
shown as `NO PAIR ANSWER` (not `STATUS -32768`); any other unexpected code is
`PAIR FAILED, STATUS` plus the number. Failure paths do not print `DONE.`. Then it loops on
`REMOTE` and prints a readable name for each press until BREAK (the poll delays so BREAK is seen). Same-line 9600 poke + `BASIC MODE`,
title, second hello, then `AVBRX`; the first `USR0` after each `PRINT #-2` is `USR0(0)`.

`AVB_HID=off` turns the evdev watcher off (for tests); `AVB_HID_DIR` points it at a folder of
event nodes. Machine code uses frame `2E` (CAPS3 bit `0020`); frames `2C` and `2D` are the 115200
handshake and must not be reused. See `PROTOCOL_V1.md`.

## Date and time: DATE, TIME, CLOCK (CAPS3 `0002`)

The Pi's clock (local time in the Pi's zone; this one is `America/Toronto`, so EST or EDT) can be
asked like any other question. Colour BASIC cannot use `INPUT #-2` on the printer port, so a program
needs the `AVBRX` helper, the same way as `WHERE` / `HISCORE` / `LOAD`. Ask one question per line.

```
10 CLEAR 200,&H7DFF
20 POKE 149,0:POKE 150,1:PRINT #-2,"BASIC MODE"
30 CLS:PRINT "AVB CLOCK"
40 PRINT #-2,"BASIC MODE"
50 GOSUB 1000:DEFUSR0=&H7E00
60 PRINT #-2,"CLOCK"
70 Y=USR0(0):IF Y=-32768 THEN PRINT "NO CLOCK":END
80 M=USR0(1):D=USR0(2):W=USR0(3)
90 H=USR0(4):N=USR0(5):S=USR0(6):Z=USR0(7)
100 PRINT "DATE";Y;"/";M;"/";D
110 PRINT "TIME";H;":";N;":";S
```

Put the 9600 poke and the first `BASIC MODE` on the same line, show a title, send `BASIC MODE` again, then load `AVBRX`. If the Pi is still in AUTO (listening at 38400), a 9600 `BASIC MODE` on its own line after a previous poke can be misread as a protocol 1.x short and play a sample; the same-line poke + a second hello avoids that. `AVBCLOCK` on the disk does this.

| Question | Short | `USR0(0)` | `USR0(1)` | `USR0(2)` | `USR0(3)` | `USR0(4)`..`USR0(7)` |
|---|---|---|---|---|---|---|
| `DATE` | `DT` | year (2026) | month 1-12 | day 1-31 | weekday 0=Sun..6=Sat | — |
| `TIME` | `TM` | hour 0-23 | minute | second | weekday | — |
| `CLOCK` | `CK` | year | month | day | weekday | hour, minute, second, minutes from UTC |

`TI` is already `TINT`, so `TIME` uses the short form `TM`. Hours are 24-hour. `USR0(7)` of `CLOCK` is
the time-zone offset in minutes (EST = -300, EDT = -240); daylight saving is whatever the Pi's
zone is using that day. If the Pi has no clock (an older build, or no answer), `USR0(0)` is -32768.

Machine code uses frame `1F` with a kind byte (0 = `CLOCK`, 1 = `DATE`, 2 = `TIME`). Frame `1E` (CAPS3)
has bit `0002` when this works. Sample: `coco/basic/AVBCLOCK.BAS` on `AVBBASIC.DSK`.

## USB gamepads: JOY (1.4, Nov 26 2026, CAPS2 `8000`)

Plug a USB gamepad (Xbox-style, PlayStation, 8BitDo, a cheap SNES-style pad, an arcade stick) into the Pi. A paired Bluetooth remote (for example an NVIDIA SHIELD remote: d-pad plus Select) also counts as a pad: directions are the stick/d-pad, Select/OK is fire (button A). The USB pad stays pad 0; the remote is usually pad 1.
The Pi finds it within a second, also when it is plugged in later, and keeps up to four (pads 0-3, in the
order they were found; a pad unplugged frees its number).

`JOY n` asks about pad n; read the answer with the `AVBRX` helper like `WHERE` (`A=USR0(0)` listens,
`USR0(1)`-`USR0(3)` give the rest):

| Question | `USR0(0)` | `USR0(1)` | `USR0(2)` | `USR0(3)` |
|---|---|---|---|---|
| `JOY n` (= `JOY n,0`) | left stick x, -127 left .. 127 right | left stick y, -127 up .. 127 down | buttons (below) | d-pad: 1 up, 2 down, 4 left, 8 right (added) |
| `JOY n,1` | right stick x | right stick y | left trigger 0-255 | right trigger 0-255 |
| `JOY n,2` | how many pads are plugged in | 0 | 0 | 0 |
| `JOY n,3[,speed]` (REV-13) | **steps** to move: x, -speed (left) .. speed (right) | y, -speed (up) .. speed (down) | buttons **pressed since the last `JOY n,3`** (a press is kept until it is read, so a quick tap is never missed) | buttons held now |

Buttons (add up; test with `AND`): 1 bottom (Xbox A, cross), 2 right (Xbox B, circle), 4 C, 8 top (Xbox Y, triangle), 16 left (Xbox X,
square), 32 Z,
64 L1, 128 R1, 256 L2, 512 R2, 1024 SELECT / BACK, 2048 START, 4096 HOME, 8192 left stick press, 16384 right
stick press. The buttons go by where they sit (Linux's gamepad layout); a few Linux pad drivers swap the
top and left ones, so try yours with a little test loop. Old DirectInput pads whose buttons are only numbered (no names) count them 1, 2, 4, 8, ... in order,
except the **Logitech Dual Action / F310 (D mode) / RumblePad 2** (046d:c216, c218, c219), which the Pi maps to the layout above by position (SDL's table: button 2 = 1, 3 = 2, 1 = 16, 4 = 8, 5 = 64, 6 = 128, 7 = 256, 8 = 512, 9 = SELECT, 10 = START, 11/12 = stick presses); the log says `buttons mapped to the gamepad layout`. `AVB_JOY_MAP=raw` in the daemon's environment turns that off.
`JOY n,3` is for a loop that can only ask a few times a second: `speed` (1-127, default 8) is the step at full stick or d-pad, a stick inside a dead zone (about 12%) is 0, a d-pad press is a full step, so `X=X+USR0(0):Y=Y+USR0(1)` moves a sprite and `USR0(2)` holds the A/B/START/SELECT presses (test with `AND`). An older Pi (before REV-13) does not know part 3 and gives no answer (`-32768`). On the travel kit's `avb_host` part 3 answers like a missing pad until the host is updated.
A pad that isn't there answers -32768 (as "no answer"), so a single -32768 may also be a lost answer: `AVBJOY` asks again 3 times before it says `PAD UNPLUGGED OR NO ANSWER`.

```
10 PRINT #-2,"JOY 0":X=USR0(0):Y=USR0(1):B=USR0(2):D=USR0(3)
20 IF X=-32768 THEN PRINT "NO PAD":END
30 IF (B AND 1)<>0 THEN PRINT #-2,"S5"
```

The Pi's daemon must be allowed to read the pad: the `avbanger` service has `SupplementaryGroups=... input`
from this build on (see `DEPLOY_SUMMARY`). Machine code uses frame `1A` (`PROTOCOL_V1.md`). On a Mac running
the travel kit's `avb_host`, `JOY` reads game controllers through SDL (see the kit README).

## Outputs, pan and speakers (1.3)

A 1.3 Pi can play through more than one device: output 0 is the normal output, 1-4 are USB DACs
plugged into the Pi's USB sockets, 5 is a Bluetooth headset or speaker (music only, if switched on;
you can write `BT` instead of 5) and 8 is HDMI (5.1 or 7.1 through an AV receiver, if switched on).
`docs/OUTPUTS.md` explains the hardware. Numbers after a command are separated by commas. All
volumes and pans go from 0 to 255 (pan: 0 left, 128 centre, 255 right). Output 255 means "all outputs" (all wired ones: never the Bluetooth headset).

| Command | What it does |
|---|---|
| `S n,vol` | sound effect n at volume vol |
| `S n,vol,pan` | ... panned (on output 0) |
| `S n,vol,pan,out` | ... on output out (0-8, `BT` = 5, or 255 = all) |
| `PAN v,pan` | move the sound playing on voice v (0-15) left or right |
| `OUT v,out` | move the sound on voice v to another output |
| `ROUTE bus,out` | send a whole kind of sound to an output: 1 stream, 2 songs, 3 live MIDI, 4 chip music, 5 live chips, 0 all |
| `ROUTE bus,o1,o2,...` | **1.4** send it to several outputs at once (up to all 9; 255 = all wired outputs; `BT` only when named) |
| `BAL out,l,r` (or `OUTVOL`) | left and right volume of one output |
| `SPK n,vol,spk` | sound effect n on ONE speaker of the HDMI output: 0 front left, 1 front right, 2 subwoofer, 3 centre, 4 surround left, 5 surround right, 6 back left, 7 back right |
| `SPK n,vol,spk,out` | ... of another output (a 5.1 or 7.1 USB box) |
| `ROOM n,vol,deg` | sound effect n coming from an angle around you on HDMI: 0 front, 90 right, 180 behind, 270 left |
| `ROOM n,vol,deg,out` | ... on another output |
| `ANGLE v,deg` | move the sound on voice v around the room |
| `SPKVOL out,spk,vol` | volume of one speaker (e.g. turn the sub down) |
| `BUSROOM bus,deg` | **1.4** a whole kind of sound (bus as in `ROUTE`) from an angle around you on a 5.1/7.1 output, keeping its stereo: 0 front, 90 right, 180 behind, 270 left |
| `BUSSPK bus,spk` | **1.4** ... on ONE speaker (0-7 as in `SPK`), e.g. songs on the sub only |
| `BUSSPK bus,s1,s2,...` | **1.4** ... on a set of speakers (left ones get the left channel, right ones the right; all on one side: left channel in front, right channel behind) |
| `BUSFILL bus` / `BUSFILL bus,1` | **1.4** ... on every speaker except the sub / including the sub |
| `BUSFRONT bus` | **1.4** back to normal: front left and right (`BUSFRONT 0` = every bus) |

Examples:

```
PRINT #-2,"S 5,255,0"              : REM effect 5, full volume, hard left
PRINT #-2,"S 5,255,128,255"        : REM effect 5 on every output
PRINT #-2,"SPK 9,255,2:SPK 4,255,4" : REM 9 on the sub only AND 4 on the rear left only
PRINT #-2,"ROOM 3,200,180"         : REM effect 3 from behind
PRINT #-2,"ROUTE 4,1"              : REM chip music to the USB DAC on output 1
PRINT #-2,"ROUTE 2,BT"             : REM songs to the Bluetooth headset (output 5; ROUTE 2,0 = back)
PRINT #-2,"ROUTE 2,0,8"            : REM 1.4: songs on the 3.5 mm jack AND the HDMI port
PRINT #-2,"ROUTE 2,0,8,1"          : REM ... and on the USB DAC on output 1 as well
PRINT #-2,"ROUTE 0,255"            : REM every kind of sound on every wired output (not Bluetooth)
PRINT #-2,"BUSROOM 2,180"          : REM 1.4: songs from behind you (HDMI 7.1 / 5.1)
PRINT #-2,"BUSFILL 2"              : REM songs on every speaker but the sub (BUSFILL 2,1 = with the sub)
PRINT #-2,"BUSSPK 2,2"             : REM songs on the subwoofer only
PRINT #-2,"BUSSPK 4,6,7"           : REM chip music on the back pair only
PRINT #-2,"BUSFRONT 0"             : REM every kind of sound back to front left / right
PRINT #-2,"S";N;",";V              : REM BASIC prints "S 5 , 200 ": fine
```

`S5,S6` still plays two effects: a comma followed by a number separates numbers, any other comma
separates commands. Sounds for an output that isn't plugged in are simply not heard. The old commands
(`S n`, `SONG n`, ...) always play on output 0, exactly as in 1.2. Bluetooth is for music only (it plays 0.3-0.45 s late): route
songs (2), the stream (1) or chip music (4) there, not `ROUTE 0,BT`. See `docs/BLUETOOTH.md`. A 1.2 Pi does not know the new commands
and skips them (with `S n,vol,...` it plays effect n the plain way).

**Several outputs (1.4).** `ROUTE bus,o1,o2,...` lists up to nine outputs (0-8, `BT` = 5, 255 = every
wired output that is plugged in, including USB DACs plugged in later; Bluetooth only when you name it,
e.g. `ROUTE 2,255,BT`). The bus is mixed once and copied to each output, so they play the same thing
at the same moment (Bluetooth 0.3-0.45 s later). With one output `ROUTE` sends the 1.3 bytes `3B bus out`;
with two or more it sends `24 bus maskH maskL`, which a 1.3 Pi or the first 1.4 build does not know (it
skips the four bytes). Outputs that aren't plugged in are skipped; `ROUTE bus,out` with one output
replaces the whole list. Routes last until the Pi restarts (or the next `ROUTE`).

**Music around the room (1.4).** `BUSROOM`, `BUSSPK`, `BUSFILL` and `BUSFRONT` do for a whole bus
(1 stream, 2 songs, 3 live MIDI, 4 chip music, 5 live chips, 0 = all five) what `ROOM` and `SPK` do
for one sound effect. `BUSROOM` turns the song's stereo pair to the angle (left stays on your left);
`BUSSPK` with one speaker plays the song in mono there; with several speakers, and with `BUSFILL`,
left-side speakers get the left channel, right-side the right, centre and sub both. If every speaker
you name is on the same side, the song keeps its stereo from front to back instead (`BUSSPK 2,5,7`:
left channel on the side right speaker, right channel on the back right one; with three, the middle one
gets both), so nothing is lost. The placement
belongs to the bus, so it applies on every output the bus is routed to. On a stereo output (the
3.5 mm jack, or a monitor that only takes 2 channels) `BUSROOM` 0 and 180 are plain stereo, 90 and
270 put the song on one side; `BUSFILL` is plain stereo. So `ROUTE 2,0,8:BUSROOM 2,180` = songs
behind you on the receiver, normal stereo on the jack. Placements last until the Pi restarts or the
next command. They all send `25 bus mode pos`, which an older Pi skips. Details: `docs/OUTPUTS.md`.
A 5.1 or 7.1 music file on the stream (FLAC, AAC, WAV or OGG with 3-8 channels; branch
`feature/flac-multichannel`) already puts each channel on its own speaker, so `BUS*` placement does not
move it; `ROUTE 1,...`, the bus volume and ducking still apply, and a stereo output gets a downmix.

## Music files (1.4, branch `feature/usb-serial`)

`MUSIC n` plays a file from the Pi's music folder (`/sbdata/music` on the test read-only Pi, the same
folder as `~/cocomixer/music`): `004.flac`, `005.m4a`, `006.mp3`, ... (three digits, or five like
`00004.m4a`). Since Nov 19 2026 a name may follow the number, as in the songs and chip folders:
`006-Solsbury-Hill.flac` is track 6 (also `6_intro.mp3`, `0006 name.ogg`: the number, then `-`, `_`, a
space or the dot). An exact `006.flac` still wins over `006-name.flac`; if two files have the exact
name, `.mp3`, then `.wav`, `.ogg`, `.flac`, `.m4a`, `.aac` wins; among named files the alphabetically
first wins. The Pi's log names the file: `music: playing track 6 (flac, 6 ch): 006-Solsbury-Hill.flac`. Files copied in while the Pi runs play at once (no restart). The music is bus 1, the stream, so
`ROUTE 1,...`, `BUSROOM 1,...`, `BUSSPK 1,...` and `BUSFRONT 1` place it like any other bus.

```
10 PRINT #-2,"BASIC MODE"
20 PRINT #-2,"VOL 12:MUSIC 4"          : REM music/004.* once
30 PRINT #-2,"ROUTE 1,0,8:MUSIC 5,1"   : REM track 5 looped, on the jack and HDMI
40 PRINT #-2,"STOP MUSIC"
```

`MUSIC n` sends the stream command `20 n f` (`28` for n > 255), which a 1.3 Pi also understands,
but the word `MUSIC` is new: an older Pi skips the line.

## Chip tunes (1.4, Nov 19 2026)

`CHIP n` plays a tune from the Pi's chip folder (`/sbdata/chip`, the same folder as `~/cocomixer/chip`):
`003-demons.mod` is tune 3 (the number, then a name). Chip music is bus 4, so `ROUTE 4,8` sends it to
HDMI and `ROUTE 4,0` to the jack. It plays alongside `MUSIC` and `SONG`.

```
10 PRINT #-2,"BASIC MODE"
20 PRINT #-2,"CHIP 3,1"             : REM chip/003-*.* looped
30 PRINT #-2,"ROUTE 4,8"            : REM chip music on HDMI
40 PRINT #-2,"STOP CHIP"
```

`CHIP n,f` sends the chip short `10 n f` (`STOP CHIP` = `12 00`), which a 1.3 Pi also understands, but
the word `CHIP` is new: an older Pi skips the line. Tunes above 255 and sub-tunes are for machine code
(frame `F1_CHIP16`, short `11`).

## Start position and seeking (1.4, Nov 19 2026)

Music tracks (bus 1) and songs (bus 2) can start part-way through, and you can jump around in one
that is playing. A position (`pos`) is written as:

| Write | Means |
|---|---|
| `45` or `12.5` | seconds (`0.25` = a quarter second) |
| `2:30` | minutes:seconds (the seconds always with two digits: `1:05`, not `1:5`); `2:30.5` too |
| `1:02:03` | hours:minutes:seconds |
| `50%`, `12.5%` | a percentage of the whole length (0% - 100%) |

```
10 PRINT #-2,"BASIC MODE"
20 PRINT #-2,"MUSIC 4,0,4:00"     : REM 004.flac (9:13) once, from 4 min in
30 PRINT #-2,"SEEK 1,8:30"        : REM ... jump to 8:30 (the last 43 s)
40 PRINT #-2,"SEEK 1,50%"         : REM ... back to the middle (4:36)
50 PRINT #-2,"MUSIC 5,1,1:00"     : REM 005.m4a (2:35) looped, from 1:00; after 2:35 it goes on from 0:00
60 PRINT #-2,"SONG 202,10"         : REM song 202 (202-avb-march.mid, 32 s) from 10 s in
70 PRINT #-2,"SEEK 2,0"           : REM ... back to its start
80 PRINT #-2,"LOOP 201,25%"       : REM song 201 (the original "AVB Sunrise") looped, from a quarter of the way
90 PRINT #-2,"SEEK 1,";T          : REM T seconds (BASIC prints " 95 ": fine)
```

* **`MUSIC n,1` still loops** (the plain number 1 or 0 after the track number is the loop flag, as
  before). To start at one second, write `MUSIC n,0,1` or `MUSIC n,0:01`. Any other second number is a
  position: `MUSIC 4,30` = once from 30 s, `MUSIC 4,1:30` = once from 1:30.
* **Past the end:** a position at or past the end of a track or song that plays **once** ends it at
  once (`STREAM_END` / `SONG_END` for a machine-code program; nothing is heard). If it **loops**, the
  position wraps around: `SEEK 1,3:00` on a 2:35 looped track lands at 0:25. Numbers too big are cut
  to the largest one (4:39:37 = 16777 s; percentages above 100% count as 100%).
* **A song** restarts from the position with its instruments, volumes, pans, pitch bend, sustain
  pedal and tempo as they are at that point, and the notes that were held across it start again
  (drums are not restarted: they are short). No stuck notes. A seek is a clean jump (no fade).
* **`SEEK` while paused** stays paused at the new place; `RESUME` (or the stream resume) plays on from there.
* `SEEK` only works on bus 1 (music) and bus 2 (songs). Chip music and the other buses are ignored
  (the Pi logs `seek: bus N has no seek`).
* Percentages need the length: every MP3, WAV, OGG, FLAC, M4A file and song has one. Raw ADTS `.aac`
  files have no length in them (an estimate only), and a few FLAC files lack it: `50%` on those is
  ignored (logged) and `MUSIC n,0,50%` plays from the start; positions in seconds still work.
* MP3 seeking is exact to the sample. The Pi indexes an MP3 in the background while it plays (a few
  ms of work per second), so seeking even in a 9-minute file is immediate; a `50%` start right after
  `MUSIC` waits for that index (about 0.1-0.5 s on a Pi 3 for a 9-minute file, once).
* An older Pi (before Nov 19 2026) does not know positions or `SEEK` and skips those commands
  (`MUSIC n,0,pos`, `SONG n,pos`, `SEEK ...`); the bytes they send are shorts `26` / `27`
  (`docs/PROTOCOL_V1.md`).

## A small game loop

```
10 POKE 149,0:POKE 150,1
20 PRINT #-2,"BASIC MODE":PRINT #-2,"LOOP 97"
30 K$=INKEY$:IF K$=" " THEN PRINT #-2,"S5"
40 REM ... MOVE THINGS, DRAW THINGS ...
50 IF K$<>"Q" THEN 30
60 PRINT #-2,"STOP:RESET":POKE 150,87
```

Each `PRINT #-2` waits until its line has been sent, so use the short forms and 9600 baud inside a game loop.

## Wi-Fi modem (REV-17 / REV-17b)

`PRINT #-2,"MODEM n"` after `BASIC MODE` (send it at a BASIC speed, usually `POKE 150,1` for 9600
or `POKE 150,87` for 600) turns the Pi into a Hayes-compatible telnet modem on this port, in the
same style as Zimodem, RetroWiFiModem, WiModem232 and tcpser. `n` is the speed your terminal will
use: 300, 600, 1200, 2400, 4800, 9600, 19200, 38400, 57600 or 115200. The Pi replies `OK` at the
old BASIC speed (BASIC itself usually will not show it), then switches the UART to `n`. Plain
`MODEM` keeps the current speed. A non-standard `n` is `ERROR` at the old speed and stays in BASIC.
A line that already starts with `AT` while the link is in BASIC also enters modem mode at the
current speed, so a terminal that just sends `AT` / `ATDT` works. Then run Ultimaterm, Twilight
Term, NetMate, or any BBS client at **n**, 8N1, and dial for example
`ATDT cocotalk.dyndns.org:65500` (default port 23). `ATH` hangs up (`NO CARRIER`) and stays in
modem command mode at the same speed so you can redial; `+++` with a quiet second either side
lets you type `ATH` or `ATO`. Leave modem mode with `AT+EXIT` (back to BASIC at the entry baud),
a `RESET` line, or BREAK (AUTO 38400; a CoCoWar hello still gets FAST). Settings saved with
`AT&W` live in `/sbdata/modem`. `MODEM 115200` is a UART switch only, not the `2C`/`2D` handshake.
Published `POKE 150` values: 180 = 300, 87 = 600, 41 = 1200, 18 = 2400, 7 = 4800, 1 = 9600 (no
standard poke for 19200+; send `MODEM n` at 600 or 9600, then start an ML terminal at n). Full
command set, incoming `AT+LISTEN`, CONNECT numerics, and design notes: `docs/MODEM.md`. The sample
`AVBMODEM` on the disk asks for a speed, sends `BASIC MODE` and `MODEM n` at 9600, and prints these
hints. **REV-17f:** from Disk BASIC, `PRINT #-2,"AT+EXIT"` now leaves modem mode (READY is held
while modem mode was entered from BASIC and no call is connected; see *Getting out of modem mode*
in `docs/MODEM.md`).

## Line Printer VII (`PRINTER` / `LP`)

`PRINT #-2,"PRINTER"` (or `LP`, optionally `'NAME'`) after `BASIC MODE` captures everything you
then send to `#-2` as a Radio Shack Line Printer VII and, when the job ends, writes a US Letter
PDF in `/sbdata/print/` (open the `AVBANGER/PRINT` folder on the Pi's SMB share (Guest)). End
the job with a line that is exactly `AT+EXIT` (that line is not printed) or with the CoCo BREAK
key (a partial last line is saved). The current BASIC baud and READY/BREAK handshaking stay as
they were; there is no idle timeout. `CHR$(12)` starts a new PDF page, and a page also breaks
automatically at 11 inches. Both elongated pairs work (`CHR$(14)`/`CHR$(15)` and
`CHR$(31)`/`CHR$(30)`). There is no underline. Graphics use `CHR$(18)` and the usual 128-255
dot columns / `CHR$(28)` repeats.

**Printer debugging is off by default.** After a successful job, the Pi keeps the PDF and removes the temporary `.prn`. If PDF creation fails, the Pi keeps the raw file for recovery. To keep both files for troubleshooting, send `PRINT #-2,"PRINTER DEBUG ON"`. Send `PRINT #-2,"PRINTER DEBUG OFF"` to return to PDF only. The Pi remembers your choice across restarts.

`PRINTER JOB` (frame `30`, CAPS3 `0080`) reports the last job; read it with `AVBRX`. Full
codes, file names, and the 1 MB cap: `docs/PRINTER.md`. The sample on the disk is `AVBPRN`
(21st program): `RUN"AVBPRN"`.

## GET, PUT, PAINT, DRAW and picture sprites (CAPS3 `0100`)

`GET 'SHIP',x1,y1,x2,y2` (or the ECB form `GET (x1,y1)-(x2,y2),'SHIP'`) copies an inclusive
rectangle from the **draw layer only** — not the SCREEN composite, so the holes you left stay
transparent — and writes `SHIP.PNG`. Names are 1-8 letters or digits. Pictures live in
`/sbdata/pic` (or `AVB_PIC_DIR`), or after `GAME 'NAME'` in `/sbdata/games/NAME/pic`. A game
file of the same name hides the shared one; drop a PNG in over Samba (the `AVBANGER/PIC` folder on the Pi share)
and `PUT` / `SPRITE` can use it by name. A new `GET` is refused when 32 effective names are
already in the catalog (status 3); an exact-name drop-in can still be loaded. `IMAGES` lists
up to 32 names alphabetically (`IMAGES` = count and free slots; `IMAGES i` is entry i, 1-based);
`KILPIC 'SHIP'` deletes the effective file.

`PUT 'SHIP',x,y[,PSET|PRESET|AND|OR|NOT]` stamps onto the draw layer. `SPRITE n,x,y,'SHIP'`
makes a movable sprite from that picture; `MOVE`, paths, `SCALE`/`ROTATE`, `FLIP` and `HIT`
then work as they do for sheet sprites. `PSET` / `PRESET`, `PAINT` and `DRAW` are in this
build too (`CIRCLE` arcs are later). `GET` / `IMAGES` / `KILPIC` are queries (frame `31`);
read them with `AVBRX` after the line (`USR0(0)` first). The sample on the disk is `AVBGET`
(22nd program): `RUN"AVBGET"`.

## Sound banks: SOUNDFONT, SOUNDFONTS, MIDI (CAPS3 `0200`)

Songs and live MIDI use one General MIDI bank at a time. The normal bank is the Apple GS bank
(`AppleGS-vlc-compat.dls`, made from your own Mac: `docs/APPLEGS_BANK.md`). The Pi can also hold the
three free banks (`tools/fetch_free_banks.py`), listed in `/sbdata/soundfonts/banks.txt`:

| n | NAME | File | Size | Licence |
|---|---|---|---|---|
| 1 | `APPLEGS` | `AppleGS-vlc-compat.dls` | 2 MB | Apple/Roland (your own Mac only) |
| 2 | `GENUSER` | `GeneralUser-GS.sf2` v2.0.3 | 31 MB | GeneralUser GS License v2.0 |
| 3 | `FLUIDR3` | `FluidR3_GM.sf2` | 142 MB | MIT |
| 4 | `MUSESCOR` | `MuseScore_General.sf2` v0.2 | 206 MB | MIT |

Their levels are matched to the Apple bank (each line of `banks.txt` has its own gain), and the song engine's
peak guard keeps every bank 2 dB under full scale, so nothing clips however many loud instruments play.
Since 1.5 **GENUSER** is the start-up bank (`default.txt`). Adding your own bank: `docs/SOUNDFONTS.md`.

| Word | Short | |
|---|---|---|
| `SOUNDFONT n` | `SF n` | switch to bank n (1-16, the `banks.txt` line; 0 = the start-up bank). The song stops; live MIDI is silent while the bank loads (about a second for the small banks, longer for the big ones on a Pi 3) |
| `SOUNDFONT 'NAME'` | `SF 'NAME'` | the same by name |
| `SOUNDFONT` / `SOUNDFONTS` | `SF` | question: the bank in use (read with `AVBRX`, below) |
| `SOUNDFONTS i` | | question: line i of the list |
| `SOUNDFONT DEFAULT n` | | the bank to start with **next time** (writes `soundfonts/default.txt`; 1 = the Apple bank; 0 removes `default.txt`, which also starts the Apple bank). The bank in use does not change |
| `MIDI b1,b2,...` | | 1-16 raw MIDI bytes to the live synth, e.g. `MIDI 192,0` (piano), `MIDI 144,60,100` (middle C on), `MIDI 128,60,0` (off), `MIDI 153,36,110` (bass drum) |

`SOUNDFONT n` is not remembered: after a restart the Pi uses the start-up bank again. The start-up
bank is the one `default.txt` names (GENUSER as shipped since 1.5); without `default.txt` it is the
Apple bank; when that file is missing it is the first bank in `banks.txt` that is there (then FluidR3
from `/usr/share/sounds/sf2`).

Answers (frame `32`, read with `AVBRX` right after the line, `USR0(0)` first):

* `SOUNDFONT` / `SOUNDFONTS`: `USR0(0)` bank number (0 = a start-up bank not in the list), `USR0(1)` state
  (0 ready, 1 loading, 2 the load failed and the old bank is back), `USR0(2)` how many banks are listed,
  `USR0(3)` name length L and `USR0(4)`..`USR0(3+L)` the name's letters (`CHR$`), `USR0(12)` size in MB,
  `USR0(13)` gain x 100, `USR0(14)` switches since start, `USR0(15)` the `default.txt` bank (0 = none).
* `SOUNDFONTS i`: `USR0(0)` i, `USR0(1)` 1 = the file is there, `USR0(2)` MB, `USR0(3)` L, name from `USR0(4)`,
  `USR0(12)` count, `USR0(13)` 1 = in use, `USR0(14)` gain x 100, `USR0(15)` 0 ok / 5 no such line.
* `SOUNDFONT n` / `'NAME'` / `DEFAULT n`: `USR0(0)` status: 0 ok, 1 bad name, 5 no such bank, 6 the file is
  missing (or `default.txt` could not be written), 7 busy (a switch is still loading; ask again).
  After `SOUNDFONT n`, ask `SOUNDFONT` until `USR0(1)` is 0 before playing.

```
10 PRINT #-2,"SOUNDFONT 2":S=USR0(0)
20 PRINT #-2,"SOUNDFONT":N=USR0(0):W=USR0(1):IF W=1 THEN 20
30 PRINT #-2,"SONG 201"
```

The sample on the disk is `AVBBANK` (23rd program): `RUN"AVBBANK"`. It lists the banks, then on each
one plays a few live notes and drums (piano, strings, trumpet, a drum bar) and a song excerpt
(song 201 from 0:00 for 15 s; it asks, ENTER keeps the defaults). Keys: **R** replays the same bank,
**N** or **space** the next bank, **0-9** a bank by number, **Q** quits (back to the start-up bank).
When you have picked a favourite, make it the start-up bank with `PRINT #-2,"SOUNDFONT DEFAULT n"`.

## The disk `coco/AVBBASIC.DSK`

| Program | |
|---|---|
| `AVBHELLO` | the smallest program: plays song 97 at 600 baud until you press a key |
| `AVBBASIC` | any CoCo at normal speed, 9600 baud: keys 1-9 play effects, M song 98, S stop, Q quit. 9600 poke and `BASIC MODE` on the same line, then a second `BASIC MODE` after the title |
| `AVBFAST3` | the same on a CoCo 3 at double speed (same-line 9600 poke + `BASIC MODE`, then a second hello after the title) |
| `AVBVIDEO` | show a still image, title and score on the HDMI renderer (1.4 development build). Same-line 9600 poke + `BASIC MODE`, CoCo title, second hello. Prints `PRESS A KEY` and waits (`INKEY$` on its own line so the prompt is not reprinted) before `RESET`, so the still stays on HDMI (since 3 Dec 2026, `RESET` also sends `VRESET`) |
| `AVBSPRIT` | sprites from bank 1: place, animate and glide two sprites. Same-line 9600 poke + `BASIC MODE`, CoCo title, second hello. After `MOVE`, prints `PRESS A KEY` and waits (`INKEY$` on its own line so the prompt is not reprinted) before `RESET` |
| `AVBSCROL` | tile map from bank 2: show it, glide across it, change tiles, then follow a walking sprite. Same-line 9600 poke + `BASIC MODE`, CoCo title, second hello |
| `AVBPATH` | paths and screen effects on bank 1: one sprite loops round a rectangle, one ping-pongs, the screen fades in, turns blue (`TINT`), one sprite stops (`STOP PATH`), then it fades out. Same-line 9600 poke + `BASIC MODE`, CoCo title, second hello |
| `AVBSOUND` | short words, bus volume and balance (`V`, `BP`), `WAIT SFX` between effects, then a sprite on bank 1 with short words. Same-line 9600 poke + `BASIC MODE`, then a second hello after the title |
| `AVBPAN` | REV-14: pan test (same-line 9600 poke + `BASIC MODE`, then a second hello after the title). Part 1 plays song 97 and, one step per key press, sends `BP 2,128` / `BP 2,0` / `BP 2,255` / `BP 2,64` / `BP 2,192` and `BP 0,0` / `BP 0,255` (each screen says what you should hear); part 2 does the same with SFX 4 (`BP 6,...`, then `S 4,255,0` / `S 4,255,255`) |
| `AVBMODEM` | **REV-17d / 17e**: pokes 9600 and sends `BASIC MODE` on the same line (and again after the speed prompt) so the Pi locks 9600 before `MODEM n`; on-screen notes say set the terminal to n before starting it; **REV-17f** on-screen note: from BASIC, `PRINT #-2,"AT+EXIT"` leaves modem mode. Ultimaterm 4.0's bit-banger is limited to 2400; use Twilight Term for 9600 (confirmed 29 Nov 2026) or a Deluxe RS-232 Pak. After `MODEM n`, clean bytes at that speed log `modem: rx at N` (once per 2 s). No further `PRINT #-2` after `MODEM`, except `PRINT #-2,"AT+EXIT"` (or `PRINT #-2,"RESET"`) to leave it (**REV-17f**: READY is held in modem mode entered from BASIC). An unknown typed speed is rejected and the CoCo is put back at 600 |
| `AVBCLOCK` | the Pi's date and time: `CLOCK` (`CK`) read with `AVBRX` (`USR0`); also shows the words `DATE` / `DT` and `TIME` / `TM`. Same-line 9600 poke + `BASIC MODE`, title on screen, second hello, then the `AVBRX` poke loop. Retries a missed answer; restores 600 and sends `RESET` on the way out |
| `AVBSAVE` | REV-8: game `AVBDEMO` (`GAME`), shows its top-10 table (`HS i`), counts games (`LOAD`/`SAVE`), asks for your initials and adds a random score (`HS 'AB',score`), speaks it (`SAY`, `WS`). Includes the `AVBRX` helper. Same-line 9600 poke + `BASIC MODE`, title, second hello, then `AVBRX` |
| `AVBHIT` | collisions on bank 2: walk a sprite into another (`HIT`), then into the lake (`HITTILE`); prints `WHERE` and `TILEAT` answers. Includes the `AVBRX` helper as DATA lines. Same-line 9600 poke + `BASIC MODE`, title, second hello, then `AVBRX` |
| `AVBJOY` | REV-7: a sprite at 4x spinning round (`SZ`, `RT`), then a USB gamepad on the Pi moves it (`JOY`: stick or d-pad; A grows, B turns, START takes a screenshot with `GRAB`, SELECT quits). Without a pad it takes one screenshot. Includes the `AVBRX` helper. REV-13: asks "COCO 3 AT DOUBLE SPEED (Y/N)?" (Y: `POKE 65497,0`, about twice as fast), one `JOY 0,3,12` per loop, a move line only when the sprite moves. After the Y/N answer, the 9600 poke and `BASIC MODE` are on the same line (both speed branches), then a title, a second hello, and `AVBRX` |
| `AVBFILE` | **file cabinet**: game `AVBFILE` (`GAME`), saves numbers and a short note (`SAVE`), lists them (`DIR` / `DIR i`), reads them back (`LOAD` / `LOADS`), and deletes the numbers (`KILL`). Includes the `AVBRX` helper. Same-line 9600 poke + `BASIC MODE`, title, second hello, then `AVBRX` |
| `AVBPAIR` | **PAIR PAD**: opens a 60 s window for pads/remotes, shows a found name and asks `Y OR N ON THE COCO KEYBOARD` (INKEY$ polled with IRQs on for about a second between `PAIR` polls), prints a passkey or confirm code on the screen (auto-sends `PAIR YES` on status 7), then shows `JOY 1` live (d-pad and Select/fire; the poll delays so BREAK is seen). Retries a missed `PAIR` answer (`NO PAIR ANSWER`, never `STATUS -32768`); `DONE.` only after a successful pair. Same-line 9600 poke + `BASIC MODE`, title, second hello, then `AVBRX`. 16th program on the disk |
| `AVBSAY` | **sounds and speech**: lists the named library (`SOUNDS` / `SOUNDS i`, `USR0(0)` first), plays BEEP, JUMP, COIN and BOOM by name with `WAIT SFX`, then speaks a short line (`SAY`, `WS 255`). Same-line 9600 poke + `BASIC MODE`, title, second hello, then `AVBRX`. 17th program on the disk |
| `AVBKEYB` | **keyboards only**: checks the paired list first (a connected name with KEYB or KBD skips pairing; S skips while listening), otherwise `PAIR KEYBOARD` once with Y/N on the CoCo keyboard and a screen-only passkey, then a type loop that drains `KEY` (idle `FOR W=1 TO 40` so BREAK is seen). Esc ends and cleans up (`GOSUB 8100`). Retries only bare `PAIR` polls; `NO PAIR ANSWER` / `NO KEY ANSWER`, never `STATUS -32768`; `DONE.` only on success. Same-line 9600 poke + `BASIC MODE`, title, second hello, then `AVBRX` (`USR0(0)` first). 18th program on the disk |
| `AVBMOUSE` | **mice only**: same already-paired check (MOUSE or TRACKP), otherwise `PAIR MOUSE` once with Y/N, then `MOUSE 1` (recenter, 128,128) and a live `X Y B` line (0-255 values) with a `+` pointer on the 32x16 screen (column INT(X/8), row INT(Y/16)). Q ends and cleans up. Magic Mouse tips on screen (Bluetooth off on the Mac it last used, power switch, gestures not passed). Same-line 9600 poke + `BASIC MODE`, title, second hello, then `AVBRX`. 19th program on the disk |
| `AVBREMOT` | **SHIELD remote**: if a SHIELD/REMOTE is already paired and connected, says so; otherwise `PAIR PAD` with `Y OR N ON THE COCO KEYBOARD` and clear status messages (`NO PAIR ANSWER` only after a few REMOTE-then-PAIR retries on `-32768`, `PAIR FAILED`, `TIMED OUT`, or `PAIR FAILED, STATUS` plus the code — never `STATUS -32768` then `DONE.`). Then loops on `REMOTE` / `RM` printing UP, DOWN, LEFT, RIGHT, SELECT, BACK, HOME, MENU, PLAY, REWIND, FF, VOL UP/DOWN, MIC, POWER, VIDEO (or `KEY` plus the linux code) until BREAK. Same-line 9600 poke + `BASIC MODE`, title, second hello, then `AVBRX` (`USR0(0)` first). `PAIR PAD` is sent once; a lost first answer retries only bare `PAIR`. 20th program on the disk |
| `AVBPRN` | **Line Printer VII**: named job `AVBPRN`, a double-width title, a short text line, a small graphics box, then `AT+EXIT`; reports `PRINTER JOB` with `AVBRX` (retries a missed answer; says saved only on success) and points you to the `AVBANGER/PRINT` folder on the Pi share. Restores 600 and sends `RESET`. Same-line 9600 poke + `BASIC MODE`, title, second hello, then `AVBRX` (`USR0(0)` first). 21st program on the disk |
| `AVBGET` | **GET/PUT pictures**: draws a small ship with `LINE` / `CIRCLE` / `PAINT` / `DRAW`, `GET`s it as `'SHIP'`, `DCLS`, `PUT`s two stamps (`PSET` and `OR`), then `SPRITE 0,16,100,'SHIP'` and `MOVE`s it across. Same-line 9600 poke + `BASIC MODE`, title, second hello. After the motion and the CoCo prints, prints `PRESS A KEY` and waits (`INKEY$` on its own line so the prompt is not reprinted) before `RESET`. 22nd program on the disk |
| `AVBBANK` | **Sound banks**: lists the banks (`SOUNDFONTS`, `SOUNDFONTS i`), then on each plays live notes and drums (`MIDI`) and a song excerpt (asks the song, start and length; ENTER = song 1, 0:00, 15 s). R replay, N/space next, 0-9 a bank, Q quit (back to the start-up bank). Same-line 9600 poke + `BASIC MODE`, title, second hello, then `AVBRX`. 23rd program on the disk |

`RUN "AVBBASIC"`. The sources are in `coco/basic/`. Change the song numbers to songs you have. To make a
new disk, run `python3 coco/mkbasdsk.py OUT.DSK prog1.bas prog2.bas`.

## Good habits

* **Make `BASIC MODE` the first line.** While the Pi works out the speed, it can lose the first letter of
  the first line. It repairs the line if only one command fits (`ONG 97` becomes `SONG 97`, `ODE 2`
  becomes `MODE 2`, `AP 0` becomes `MAP 0`), but a lost first letter in `S5` can't be repaired.
* **Put the 9600 poke and `BASIC MODE` on the same line.** If the Pi is still in AUTO (listening at 38400), a
  9600 `BASIC MODE` sent on its own line after a previous poke can be misread as a protocol 1.x short
  and play a sample (29 Nov 2026: `RUN"AVBCLOCK"` played the CoCoWar "YES" sample, then waited in
  FAST with no READY until the 5 s idle). Use `POKE 149,0:POKE 150,1:PRINT #-2,"BASIC MODE"` on one line
  (as `AVBMODEM` already did), print a title, send `BASIC MODE` a second time, and only then poke `AVBRX`
  if you need it. The daemon no longer executes unframed protocol 1.x shorts (`80`–`FF`, `01 n`) from AUTO
  (they were a 9600 `BASIC MODE` line read at 38400, and played the CoCoWar "YES" sample). A burst of
  `80`/`F8`-family bytes after a READY pulse is taken as 9600 BASIC, even if a USB adapter delivered the
  whole line in one batch. Only a `7E` frame (or shorts after the ML hello, in FAST) is honoured from AUTO;
  ignored shorts log `AUTO ignored protocol 1.x short, opcode …` once per 2 s.
* **Make `RESET` the last line.** Since REV-16 the Pi stays in BASIC until told otherwise (see "Sticky
  speed"). A machine-code program like CoCoWar should not rely on that: at startup it must send the hello/wake
  and then negotiate 115200 from FAST at 38400 (see "BASIC mode together with the 115200 link" below). After a
  **600** program (the CoCo's default speed) the Pi cannot hear 38400 traffic at all, so without the hello
  CoCoWar is not heard until a `RESET` line (or `PRINT #-2,"RESET"` typed before loading it).
* **Pauses are fine (REV-16).** A program can wait for the user as long as it likes: the next line arrives
  whole. The keep-alive lines added in REV-15 (`AVBPAN`, `AVBBASIC`, `AVBFAST3` send `VOL 6,15` / `VOL 15`
  every ~4.5 s in their key loops) are no longer needed and stay harmless. Starting a song right after
  `BASIC MODE` is still a good habit.
* **Retry a missed AVBRX answer.** `USR0(0)` is `-32768` on a timeout or a bad frame. Do not print that
  number as a status (`STATUS -32768`) and do not treat a single miss as "no device" or "DONE."
  The disk samples share a short retry (`GOSUB 8000`): send the same command up to four times, then
  say `NO ANSWER - CHECK THE CABLE` (or `NO PAIR ANSWER` / `NO CLOCK`).
* **Clean up on the way out.** Send `RESET` (or `STOP:RESET`) and `POKE 150,87` so the Pi leaves BASIC
  and the CoCo is back at 600. `RESET` also resets the HDMI screen (since 2 Dec 2026): the Pi sends `VRESET` after the line's own commands, so the next program starts on the default screen (scene, sprites, paths, windows, FADE, TINT, palette and map back to the bank's start state; black on a plain bank), not faded. Wait for a `FADE OUT` to finish before `RESET`: the reset cuts it short. A program that shows a still or a short scene should also wait for a key after the last visible work and only then send `RESET` (`AVBVIDEO`, `AVBSPRIT` and `AVBGET` print `PRESS A KEY` on one line, then poll `INKEY$` on the next, so the prompt is not reprinted). (A program that was stopped with BREAK never sent `RESET`: the next program's start clears FADE and TINT, the rest stays until its own `MODE`.) Pairing demos send `PAIR 0` first (a RESET line also closes an open
  PAIR window on the Pi, without forgetting devices). If you press BREAK, type `POKE 150,87` and
  `PRINT #-2,"RESET"` before you run the next program.
* The first `PRINT #-2` of a program can take up to a quarter of a second. After that they are fast.
* **Start of a program after a stale 600 session** (the last program, such as `AVBHELLO`, was stopped without `RESET`, then yours pokes 9600):
  the Pi needs about 0.1 s to notice the new speed and every line sent in that time is lost. The two `BASIC MODE` lines are spent on it,
  but a program whose first real line matters (`MODE 2`, `LAYER`, `DCLS`) must wait before it (the video demo `AVBSCENE` on `feature/video-demos` does):
  `FOR I=1 TO 150:NEXT` (about 0.45 s). The daemon cannot recover those bytes (the UART was still at 600 when they arrived).
* Don't press RESET or switch the CoCo off in the middle of a line. If you do, the Pi drops that line.

## Sticky speed (REV-16, Nov 28 2026)

Once a BASIC line has worked (`BASIC MODE` or any command), the Pi **remembers the speed** (600 or 9600) and
stays in BASIC with "ready" on, however long the CoCo is quiet: a minute, an hour. Before REV-16 it gave up
after 15 s, and the next line could lose its first letter (`L 97` arrived as ` 97` and was dropped).

The Pi looks for a new speed only when the wire clearly shows one:

* 3 or more garbage bytes in one burst (a program now sending at the other speed, or machine code), or
* garbage twice within 10 s with no good line between.

One stray glitch only costs the line it hits. Other ways out: `RESET`, the machine-code hello, a stop-all.

**Changing speed in a program.** Send `BAUD 9600` (or `BAUD 600`, short `BD`) at the OLD speed right before
the `POKE 150`, then carry on at the new speed:

```
100 PRINT #-2,"BAUD 9600":POKE 150,1
110 PRINT #-2,"BASIC MODE"
```

Without `BAUD` the Pi still finds the new speed from the garbage, but the line(s) sent before it notices
are lost, and some USB adapters show nothing at all for 9600 text while the Pi listens at 600. `BASIC MODE`
after the switch keeps the program working on an older Pi (which skips `BAUD` as an unknown word).
`BAUD` with any other number is ignored.

The old 15 s timeout is still there as an option for the daemon (`-I 15`); the default is `-I 0` (never).

## Hearing it through the TV speaker

If the Pi's audio is wired into the CoCo's cassette port (README "Wiring": about 330 ohm + 10 uF into
DIN pin 4, ground on pin 2), `AUDIO ON` plays it through the TV or monitor and `AUDIO OFF` mutes it.
The CoCo's sound switch picks one source at a time, so while `AUDIO ON` is in effect the CoCo's own
`SOUND`/`PLAY` beeps are not heard; `SOUND` and `PLAY` switch back to them (send `AUDIO ON` again
afterwards).

```
10 AUDIO ON:PRINT #-2,"BASIC MODE":PRINT #-2,"LOOP 97"
```

## How it works (for the curious)

The CoCo printer port is the same wire that machine code uses at 38400 baud. The Pi's serial port stays at
38400 and works out what it hears:

* **AUTO** (power-on): the Pi listens for both. The CoCo's "ready" input (the Pi's TX wire) normally says
  "busy", but every 250 ms the Pi flashes "ready" for 0.1 ms. BASIC catches that flash and starts printing.
* **BASIC**: when slow text arrives (it looks like garbage at 38400), the Pi measures it, switches its serial
  port to 600 or 9600 and keeps "ready" on. Every line becomes commands.
* **FAST**: any valid 38400 machine-code frame locks the Pi to machine-code mode, with no flashes.
* **Back to AUTO**: `RESET`; 5 s without machine-code traffic (or after its
  stop-all command); clear garbage at a different speed (REV-16: BASIC never times out); or a machine-code hello (about 60 ms of break, sent by
  `AVB_HELLO` in a driver built with `AVB_WAKE=1`). The hello leads straight into FAST.

* **COCOMP3** (1.3): a BASIC program that uses the CoCoMp3 library (`COCOMP3_TEST`, `PLAY-TRACK`, …) sends
  DY-SV5W frames at 9600. The Pi recognises them and answers like a CoCoMp3 board. A `PRINT #-2` text line at
  9600 still works afterwards. See `docs/COCOMP3.md`.

The details are in `docs/PROTOCOL_V1.md` ("Link modes").

## HDMI graphics in the 1.4 development build

The renderer does not draw a mouse pointer on the HDMI screen. `MOUSE` only
returns numbers to BASIC. A program that wants a pointer on HDMI can `SPRITE`
one and `MOVE` it to the `MOUSE` position, and `HIDE` it when it is not needed.

Start with `coco/basic/AVBVIDEO.BAS` and a running renderer. After `COMMIT` it
prints `PRESS A KEY` and waits for a key before `RESET`, so the still stays on
the HDMI screen. For example,
`PRINT #-2,"INK 63:TEXT 2,2,'GOLD':NUMAT 0,2,4,4,1:NUM 0,125"` prints the
label and a four-digit score. Sprites are in `coco/basic/AVBSPRIT.BAS`:

```
10 POKE 149,0:POKE 150,1
20 PRINT #-2,"BASIC MODE"
30 PRINT #-2,"BEGIN:BANK 1:MODE 2:CLS 0:BORDER 0"
40 PRINT #-2,"SPRITE 0,40,80,0:SPRITE 1,200,80,1:COMMIT"
50 PRINT #-2,"INK 63:TEXT 2,2,'SPRITES'"
60 PRINT #-2,"ANIM 0,0,3,8,1"
70 PRINT #-2,"MOVE 1,40,80,120"
```

After the `MOVE`, `AVBSPRIT` prints `PRESS A KEY` and waits for a key before `RESET`, so the animation stays on the HDMI screen.

`SPRITE n,x,y,frame[,sheet]` places and shows a sprite (sheet defaults to 0).
`FRAME`, `MOVE n,x,y,t` (t is ticks, 0-255; 60 = one second; 0 jumps), `HIDE` / `SHOW`,
`FLIP`, `PRIORITY` and `ANIM n,first,last,t[,mode]` (mode 0 once, 1 loop,
2 ping-pong) are the other sprite words. Sprite sheets are listed in the
bank as `sheet N file.png WxH` (see [VIDEO.md](VIDEO.md)). The command
reference, demo banks, build and headless preview instructions are also
there.

### Tile maps and scrolling

A bank with a tile sheet and a map (`tiles 0 tiles.png 16x16` and `map 0 map.csv` in its `bank.txt`)
has a scrolling world bigger than the screen. `coco/basic/AVBSCROL.BAS` uses the sample bank 2:

```
10 POKE 149,0:POKE 150,1
20 PRINT #-2,"BASIC MODE"
30 PRINT #-2,"BANK 2:MODE 2:CLS 0:BORDER 0:MAP 0"
40 PRINT #-2,"INK 63:TEXT 1,1,'TILE MAP'"
50 PRINT #-2,"SCROLL 320,0,120"
60 FOR T=1 TO 1500:NEXT
70 PRINT #-2,"TILE 30,4,2:TILE 31,4,2"
80 PRINT #-2,"SPRITE 0,40,40,0:ANIM 0,0,3,8,1:CAMERA 0,24"
90 PRINT #-2,"MOVE 0,560,300,240"
100 POKE 150,87
```

| Word | What it does |
|---|---|
| `MAP` or `MAP 0` | Show the bank's tile map. `MAP 255` hides it. `MAP 0` straight after `BANK n` waits for the bank to load. |
| `SCROLL x,y` | Put map pixel x,y at the top-left of the screen (signed, -32768 to 32767). |
| `SCROLL x,y,t` | Glide there over t ticks (1-255; 60 ticks = 1 second), like `MOVE`. `t` 0 jumps. |
| `SCROLLV dx,dy` | Keep drifting by dx,dy sixteenths of a pixel per tick (-128 to 127; 16 = 1 pixel per tick = 60 per second). `SCROLLV 0,0` stops. |
| `TILE x,y,t` | Change the map cell at column x, row y to tile t (0-255). Tiles are numbered left to right, top to bottom in the tile sheet. `VRESET` puts the original map back. |
| `CAMERA n[,dz]` | Scroll by itself to keep sprite n near the middle of the screen, letting it move dz pixels (default 16) before the map follows. It stops at the map's edges. `CAMERA 255` turns it off. |

Sprites move in map coordinates while the map is shown, so `SPRITE 0,560,300,0` is on the far side of a
640-pixel-wide world and comes into view as the map scrolls. Text, numbers and bars stay put. While
`CAMERA` is on it owns the scroll position: `SCROLL` and `SCROLLV` are ignored until `CAMERA 255`, and
turning the camera on stops a glide or drift. `MODE`
and `VRESET` stop all scrolling, hide the map and turn the camera off, so send `MAP 0` after them.

### Collisions and positions: HIT, WHERE, HITTILE, TILEAT

These four words ask the renderer a question and get an answer back. **Colour BASIC cannot read the
printer port**, so a program needs the small machine-code helper `AVBRX` (303 bytes in the optimized source,
`coco/basic/AVBRX.ASM`, GPL-2.0-or-later) to read the answer. `coco/basic/AVBHIT.BAS` POKEs it in from
DATA lines with a checksum. Copy lines 1000–1310 into your own program (`python3 coco/avbrx_data.py
PROG.BAS` writes the current helper into a program's lines 1000–1030 and 1100–1310). It needs Extended Colour BASIC
because it uses `USR` with an argument.

```
10 CLEAR 200,&H7DFF
20 POKE 149,0:POKE 150,1
30 PRINT #-2,"BASIC MODE"
40 GOSUB 1000:DEFUSR0=&H7E00
...
110 PRINT #-2,"SPRITE 0,";X;",80,0:HIT 0,1"
120 IF USR0(0)=1 THEN 150
```

* `PRINT #-2,"question"` sends the question, and the answer comes back straight after the line.
* `A=USR0(0)` listens for the answer and returns its first number. While the helper listens, interrupts
  are off. It waits up to about 1 second at normal speed (about 0.6 seconds at double speed). If no
  answer arrives, or the answer is damaged, you get -32768.
* `USR0(1)`, `USR0(2)` and `USR0(3)` return the other three numbers of that same answer without listening
  again (REV-8: up to `USR0(15)` for a 16-number answer such as `HISCORE i`; numbers past the end of a
  shorter answer are 0). Call `USR0(0)` only once per question, and keep its value in a variable if you need it twice.
* Ask **one question per line**. If a line holds two questions, only the last one is answered.
* The helper reads the speed from the same `POKE 150` value that `PRINT #-2` uses, so 600 and 9600 baud
  both work, at normal or double speed (`POKE 65497,0`).

| Question | `USR0(0)` | `USR0(1)` | `USR0(2)` | `USR0(3)` |
|---|---|---|---|---|
| `WHERE n` | x | y | frame | flags: 1 shown, 2 moving, 4 animating, 8 screen-space, 16 sheet loaded |
| `HIT a,b` | 1 if pixels of a and b touch | 1 if their boxes overlap | 0 | 0 |
| `HIT a` | lowest sprite touching a (-1 = none) | how many touch it | highest one touching (-1 = none) | 0 |
| `HITTILE n,t` | 1 if any pixel of sprite n is over tile t | tile under its middle (-1 = off the map) | column | row |
| `TILEAT n` | tile under the middle of sprite n (-1 = off the map or no map) | column | row | 0 |

How the answers are worked out:

* Hits are pixel-exact: a pixel counts when its alpha is 128 or more. Positions on screen are used, so
  `FLIP` and map scrolling are included.
* A hidden sprite, or a sprite whose sheet isn't loaded, touches nothing. `HIT a,a` is always 0.
* `HITTILE` and `TILEAT` use map positions. They also work for a hidden sprite, so an invisible sprite can
  be used as a probe ("is there a wall where I want to go?"). Tile numbers are the numbers in `map.csv`,
  after any `TILE` changes.
* An answer describes what the renderer has drawn at that moment. Words held back by `BEGIN`
  aren't included until `COMMIT`.
* Without a renderer (video off, or the renderer not running) every answer is -32768.

On the wire, the Pi lets the CoCo's "ready" input go to "busy", waits 20 ms, and then sends one FF byte
followed by the answer frame `7E 08 13 w0 w1 w2 w3 chk` at the BASIC speed. Each number is a signed
16-bit value, high byte first. After that, "ready" is on again. Machine code can ask the same questions
with protocol frame 13 (see `docs/PROTOCOL_V1.md`).

### Paths and screen effects: PATH, STOP PATH, FADE, TINT

From the Nov 25 2026 path/fx build (CAPS2 bit `0400`). `coco/basic/AVBPATH.BAS` shows them all.

```
50 PRINT #-2,"SPRITE 0,20,40,0:ANIM 0,0,3,8,1"
60 PRINT #-2,"PATH 0,20,40,280,40,280,140,20,140,24,1"
80 PRINT #-2,"FADE IN 60"
100 PRINT #-2,"TINT 0,0,255,96"
120 PRINT #-2,"TINT OFF:STOP PATH 1"
140 PRINT #-2,"FADE OUT 60"
```

* `PATH n,x1,y1,x2,y2,...,speed[,mode]` sends sprite n along the points by itself. The renderer moves it;
  BASIC doesn't have to do anything else. After n come the x,y pairs, then speed, then an optional mode.
  * speed is in sixteenths of a pixel per tick, 1-255: 16 = 1 pixel a tick = 60 pixels a second.
  * mode 0 stops on the last point (the default), 1 loops back to the first point, 2 goes back and forth.
  * 1 to 16 points (a BASIC line is only so long). Machine code can send up to 63.
  * The sprite starts where it is and heads for the first point. Give it a `SPRITE` first.
  * The count of numbers tells speed and mode apart, so `PATH 0,10,10,100,10,16` is two points at speed 16
    and `PATH 0,10,10,100,10,16,1` is the same, looping.
* `STOP PATH n` stops sprite n where it is. `SPRITE n,...` and `MOVE n,x,y,t` also stop its path.
* `WHERE n` follows a sprite on its path: flag 2 (moving) is set and flag 32 means "on a path".
* `FADE OUT [t]` fades the whole screen to black over t ticks (default 30 = half a second, 0 = at once). It
  stays black until `FADE IN [t]`. `FADE kind,t` also has 2 (in from white) and 3 (out to white).
* `TINT r,g,b,a` colours the whole screen: r, g and b 0-255, a how strong (0-255). `TINT OFF` ends it.
* `MODE`, `VRESET`, a `RESET` line and (FADE and TINT only) the start of a new BASIC session clear both effects. Effects cover everything, the border included.
* An older Pi doesn't know `TINT`'s length, so check CAPS2 bit `0400` from machine code before using it.
  `PATH`, `STOP PATH` and `FADE` are simply ignored by an older Pi.

### Big and turned sprites: SCALE, ROTATE (1.4, Nov 26 2026, CAPS2 `4000`)

* `SCALE n,p` (`SZ`) draws sprite n at p percent: `SCALE 0,200` twice the size, `SCALE 0,400` four times,
  `SCALE 0,50` half, `SCALE 0,100` normal again. Any p from 7 to 1593 works; it is kept in sixteenths
  (200 = 32/16), so in-between sizes round to the nearest sixteenth.
* `ROTATE n,d` (`RT`) turns sprite n d degrees clockwise: `ROTATE 0,90`, `ROTATE 0,-90` (= 270),
  `ROTATE 0,0` back. Quarter turns are exact; other angles are kept in 256ths of a turn (about 1.4 degrees).
* Both grow and turn the sprite about its middle, so `WHERE n` still gives the top-left corner of the normal-size,
  unturned sprite (flag 64 is set while it is scaled or turned) and `CAMERA` keeps following its middle.
* `FLIP` mirrors the picture first, then it is turned. Pixels stay square and blocky (nearest pixel), like the CoCo.
* `HIT`, `HIT n` and `HITTILE` use exactly the pixels you see: a sprite at 4x hits things four times as far
  out; a turned one hits with its turned shape. `TILEAT` uses the middle, which doesn't move.
* `SPRITE n,...` keeps the size and turn; a sprite reset (`40 1C`) or `SCALE n,100:ROTATE n,0` clears them.

```
10 PRINT #-2,"BK 2:MD 2:SP 0,100,80,0:SZ 0,200"
20 FOR A=0 TO 360 STEP 15:PRINT #-2,"RT 0,";A:NEXT
```

### Screenshots: GRAB (1.4, Nov 26 2026, CAPS2 `4000`)

`GRAB` saves exactly what the HDMI screen shows right now (sprites, map, text, fades and tints included) as a
PNG picture on the Pi: `/sbdata/grab/GRAB0001.PNG`, then `GRAB0002.PNG`, and so on (the next number is one
more than the highest one already there, so deleting old ones never reuses a number). The picture is the
canvas size of the current `MODE` (320x180 in mode 2), sharp pixels; scale it up on a PC if you like.

At most 100 pictures are kept (the Pi owner can change that with `AVB_GRAB_MAX`); after that `GRAB` saves
nothing until some are deleted. `GRAB` answers like a question, so a program can check it with `AVBRX`:
`USR0(0)` 0 = saved, 3 = full, 4 = the Pi can't write the folder, -32768 = no picture output running;
`USR0(1)` = the picture's number, `USR0(2)` = how many pictures there are, `USR0(3)` = how many more fit.

```
10 PRINT #-2,"GRAB":R=USR0(0):N=USR0(1)
20 IF R=0 THEN PRINT "SAVED GRAB";N
```

Saving takes a moment (a mode-2 picture is small, a few hundredths of a second; not yet timed on the Pi),
so grab between moves, not every frame. Copy the
pictures off with `scp yourname@avbanger.local:/sbdata/grab/*.PNG .` or from the SD card. On the Mac travel kit
they go to the kit's `bank/grab` folder.

## BASIC mode together with the 115200 link (CoCo 3 programs)

The daemon can boot in BASIC mode (`-A on`, the default) and still let a CoCo 3 machine-code
program such as COCOWAR switch the link to 115200. Start it with `Environment=AVB_LINK115200=1`
(and the normal `-b 38400`). Nothing changes for BASIC programs or CoCoMp3 programs:

* The request (`7E 06 2C 01 C2 00 02 17 tt`) is taken only while the link is AUTO or FAST at
  38400. In BASIC 600/9600 or CoCoMp3 9600 it is not taken. `0D CAPS2` reports bit `20` on the UART.
* After the `2C` reply the Pi switches to 115200 and waits up to 500 ms for the confirm frame
  `7E 02 2D tt ~tt D2` (COCOWAR waits about 73 ms). With no confirm it goes back to AUTO at 38400.
* At 115200 the bytes go straight to the protocol, as with `-A off`: no READY pulses, and stop-all
  or idle time do not change the speed. Before returning to Disk BASIC, send the
  [fast-link exit](SERIAL.md#coco-3-restart-during-a-115200-session) at 115200.
  A correctly reported BREAK also restores AUTO at 38400, but some USB adapters
  report a BREAK as an ordinary zero. BASIC can then wait indefinitely for READY.
* Without `AVB_LINK115200=1`, 1.4 behaves as before: the request is ignored and the CoCo stays at 38400.

* **REV-16, for a CoCo 3 machine-code program such as CoCoWar:** do not just switch the CoCo port to 115200 at start. The Pi always boots at **38400** (`-b 38400`); 115200 is negotiated afterwards and only while the link is AUTO or FAST at 38400. The live unit already has `AVB_LINK115200=1` (journal: `negotiated 115200 enabled from AUTO/FAST 38400`); no further Pi flag is needed, and the daemon must not be started with `-b 115200`. At startup the program should: (1) send the hello/wake (about 60 ms of BREAK, `AVB_HELLO` in a driver built with `AVB_WAKE=1`) so the Pi leaves any sticky BASIC session and locks FAST at 38400 — this works after both 600 and 9600; (2) then, still at 38400, send the 115200 request (`7E 06 2C 01 C2 00 02 17 tt`), wait for the `2C` reply, switch the CoCo port to 115200, and send the confirm (`7E 02 2D tt ~tt D2`) within 500 ms (CoCoWar waits about 73 ms). Setting the CoCo port to 115200 first, without the hello and the handshake, talks past a Pi that is still at 38400 or at the previous BASIC speed. A BREAK on exit (which CoCoWar already sends) returns the Pi to AUTO at 38400 so BASIC works again. 

Checked by `tools/test_basic_daemon.py` (the "115200+BASIC" lines).

## Clean Pi shutdown and reboot (`POWEROFF NOW`, `REBOOT NOW`)

When enabled by the Pi appliance launcher (`AVB_ALLOW_POWER=1`), a CoCo can cleanly shut down or reboot the Pi from BASIC (both `MIRROR` fast PRINT and legacy 600/9600 BASIC):

```basic
PRINT #-2,"POWEROFF NOW"
PRINT #-2,"REBOOT NOW"
```

Starting in V0.9 RC10, USB speed detection can restore the beginning of the
first power command when the observed loss matches the remaining text.
The space and complete NOW must arrive. If a particularly lossy adapter
drops too much, first send `PRINT #-2,"BASIC MODE"` on its own line.
BASIC's OK confirms local transmission only. Check the Pi before removing
power. No change to MIRROR or the CoCo disks is needed.

* Both words are **required** (`POWEROFF` or `REBOOT` alone, missing whitespace, or extra text/compound commands on the same line are rejected). There is no short 2-letter alias.
* In `MIRROR` mode, AV_Banger sends the normal ACK back to the CoCo first so BASIC returns cleanly to `OK`, waits ~200 ms for the ACK to clear the UART, stops audio, and invokes the narrowly restricted root helper `/usr/local/sbin/avb-power {poweroff|reboot}` (which flushes pending writes with `sync` and calls `systemctl poweroff` or `systemctl reboot`).
* On V1.0.1 the console listener checks the local service identity and accepts only fixed power actions. The daemon runs without sudo.
* Without `AVB_ALLOW_POWER=1` (e.g. dev machines or tests), both commands are safely rejected (fast PRINT returns status 3).
* Wait for the Pi's activity LED to stop flashing before removing power after `POWEROFF NOW`. After `REBOOT NOW`, re-run `RUN"MIRROR"` once the Pi's green ready screen returns.

## Direct movie playback (`MOVIE`)

Place numbered movie files (`.mp4`, `.mkv`, `.mov`, `.avi`, `.webm`, `.m4v`, `.mpg`, `.mpeg`, `.ogv`, `.ts`) in `/sbdata/movies/` on the `AVBANGER` drive (for example `201-intro.mp4` or `001-lair.mp4`; macOS `._*` metadata files are ignored automatically). H.264 MP4 up to 1080p30 / 720p60 works smoothly on Pi 3; Pi 4 also supports 1080p60 and H.265.

```basic
PRINT #-2,"MOVIE 201"
PRINT #-2,"MOVIE 201,1"          ' loop
PRINT #-2,"MOVIE 201,1:30"       ' start at 1m30s
PRINT #-2,"PAUSE MOVIE"
PRINT #-2,"RESUME MOVIE"
PRINT #-2,"SEEK MOVIE,1:30"      ' jump to exact time (or 90, or 50%)
PRINT #-2,"SKIP MOVIE,15"        ' jump forward 15 seconds (or 2:00)
PRINT #-2,"SKIP MOVIE,-15"       ' jump back 15 seconds (or -2:00)
PRINT #-2,"MOVIE VOL,12"         ' volume 0-15 (0 = mute)
PRINT #-2,"MOVIE SPEED,150"      ' playback speed 25-200% (100 = normal)
PRINT #-2,"MOVIE OVERLAY,1"      ' composite CoCo TEXT/SPRITE HUD over video (0 = off)
PRINT #-2,"STOP MOVIE"           ' or MOVIE 0 (returns to text mirror)
```

* `PRINT #-2,"MOVIE STAT"` answers with four signed 16-bit words (via `AVBRX` `USR0(0..3)` or `MIRROR`): `state` (`0` stopped, `1` playing, `2` paused), `movie number`, `current position (seconds)`, and `total duration (seconds)`.
* **Media browser queries (`MOVIES`, `MUSICS`, `SONGS`):** send `MOVIES` / `MUSICS` / `SONGS` for a 4-word summary (`USR0(1)` = count, `USR0(2)` = first track #, `USR0(3)` = last track #), or `MOVIES i` / `MUSICS i` / `SONGS i` (`i = 1..count`) for track number (`USR0(1)`), title length (`USR0(2)`), and uppercase ASCII characters (`USR0(3..)`). See `coco/basic/AVBMENU.BAS` for a ready-to-run CoCo jukebox & movie launcher.
* **HUD / Sprite overlay (`MOVIE OVERLAY,1`):** makes the CoCo graphics background (`CLS 0`) transparent and composites `TEXT`, `NUM`, `BAR`, and `SPRITE`s directly on top of the playing 1080p movie for interactive laserdisc-style games. See `coco/basic/HUD.BAS` for a ready-to-run demo (included on all mirror disks).
* Movie audio mixes through `avbangerd`'s stream bus (automatic HDMI audio routing, `ROUTE`, master volume, ducking, and simultaneous CoCo SFX all work).
* `STOP` and `RESET` also stop any playing movie and return cleanly to the CoCo display.
