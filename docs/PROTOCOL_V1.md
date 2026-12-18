# AV_Banger wire protocol 1.0 / 1.1 / 1.2 / 1.3 / 1.4

> **Version 1.3 (Nov 14, 2026)** keeps every byte of 1.2 and adds **numbered outputs, pan, single
> speakers, room position and bus routing** (`docs/OUTPUTS.md`): short commands `0D 0E 0F` and
> `3A`-`3F`, the query frame `0C OUTPUTS`, and cap `8000` (always set by a 1.3 daemon). `VERSION`
> replies `01 03 capsH capsL`. **Check minor >= 3 (or cap 8000) before sending the new bytes:** a 1.0-1.2
> Pi does not know them, takes them as 0-argument commands and then reads their arguments as new
> commands (for example `0E 05 FF 80 02` would become `05 FF` = auto-voice pool, `80` = sfx 0, ...).
> Output 0 is the `-D` device, as before; the 1.2 commands always play there.

> **Version 1.2 (Nov 13, 2026)** keeps every byte of 1.1 and adds **BASIC text mode** on the serial
> link (see "Link modes" at the end and `docs/BASIC.md`). `VERSION` replies `01 02 capsH capsL`; cap
> `4000` = BASIC text mode is on (set only on a real UART link with `-A on`, the default). Machine-code
> programs that send `7E` frames are unchanged. A program built with `AVB_WAKE=1` can call `AVB_HELLO`
> first, to get the link out of BASIC mode (`coco/README.md`).

> **Version 1.1 (Nov 13, 2026) is a backward-compatible superset of 1.0.** The framing, byte classes,
> short commands, queries and reply layouts are unchanged, and every 1.0 program keeps working.
> `VERSION` now replies `01 01 capsH capsL` (major 1, minor 1). Clients must check **major == 1 only**
> and treat minor as "at least"; unknown format numbers and caps bits must be ignored.
> What 1.1 adds: chip-file formats 7 PMD (PC-98, cap 0040), 8 MDX (X68000, cap 0080), 9 Musica
> (cap 0800), 10 Orchestra-90 (cap 1000) and 11 Bells & Whistles II (cap 2000); a full build reports
> caps 3BFF (3FFF with the MIDI synth on); a 1.0 build reported 033F/073F. In `coco/avbdrv1.asm` the
> CoCo sound board presets (`AVB_LCPRESET`) are optional (`AVB_PRESETS=1`, off by default), so a
> default driver build is byte-for-byte the 1.0 driver. `-X 1` selects this protocol (1.0 and 1.1
> are the same wire format); `-X 0.5` is still the legacy CoCoMixer protocol.

The same bytes are accepted on the serial port (38400 baud, 8N1 in, 8N2 out) and on the
control socket (`-s PATH`). Protocol 1.x (1.4 development build, 1.0-compatible) is the default; start `avbangerd -X 0.5` for the
legacy CoCoMixer 0.5 protocol (`AA` frames). Nothing here depends on the CoCo model: CoCo 1, 2
and 3 send the same bytes at 38400 with the bit-banger driver `coco/avbdrv1.asm`. The bytes are the same at
any CPU speed. Only the driver's bit timing depends on the clock and the CPU mode (0.89 / 1.79 MHz builds today;
6309 native mode and "triple speed" are not supported yet).

## Byte classes (outside a frame)

| First byte | Meaning |
|---|---|
| `00` | NOP (ignored, safe line filler) |
| `01`-`7D` | short command; the opcode says how many argument bytes follow |
| `7E` | start of a checksummed frame |
| `7F` | reserved (ignored) |
| `80`-`FF` | play sfx `b & 7F` (0-127) on an auto voice at the default sfx volume: one byte per effect |

A partial command or frame is dropped if the next byte is more than 200 ms late, so a CoCo
reset mid-command can never wedge the parser.

## Frames

    7E LEN CMD DATA[LEN] CHK          (LEN + CMD + DATA + CHK) & FF == 00

Frames with a bad checksum are dropped silently. Queries answer with a frame using the same
format and the same `CMD`. Any short command can also be sent checksummed as a frame with
`CMD = 80 | opcode` and the arguments as `DATA` (for noisy links or scripts).

## Short commands (fire and forget)

Numbers are bytes. Volumes are 0-255 (255 = unity). Fade and duck times are in 1/10 s.
Flags: bit 0 = loop.

| Op | Args | Action |
|---|---|---|
| `01` | s | sfx s (0-255) on an auto voice |
| `02` | v s vol f | sfx s on voice v (0-15, FF = auto) at vol; f b0 loop, b1 protect (never stolen), b2 post VOICE_END when it ends |
| `03` | v | stop voice v (FF = all sfx) |
| `04` | v vol | voice volume |
| `05` | n | auto-voice pool = voices 0..n-1 (0 = all 16) |
| `06` | vol | default volume for `01` and `80`-`FF` |
| `07` | s vol | sfx s on an auto voice at vol |
| `08` | bus vol | bus volume: 0 master, 1 stream, 2 MIDI songs, 3 live MIDI, 4 chip music, 5 live chips; **1.4** (CAPS2 `0800`) 6 = every sfx voice (an older Pi ignores bus 6) |
| `09` | lvl t | duck stream + songs + chip music to lvl over t (`lvl` FF = unduck) |
| `0A` | - | stop everything (sfx, stream, songs, chip music, MIDI, live chips) and unduck |
| `0B` / `0C` | - | pause / resume stream, songs and chip music |
| `10` | n f | chip tune n (1-255) |
| `11` | n s f | chip tune n, subtune s (1-based, 0 = file default) |
| `12` | t | chip stop, fade t |
| `13` / `14` | - | chip pause / resume (sample-exact, no fade) |
| `15` | n s f t | fade the current tune out over t, then start n (preloaded while fading) |
| `16` | s | restart current tune at subtune s |
| `17` | pct | chip tempo percent 10-255 (0 = 100); trackers, VGM, GME |
| `18` | n f | MIDI song n |
| `19` | t | song stop, fade t |
| `1A` / `1B` | - | song pause / resume |
| `1C` | n f t | song switch with fade |
| `1D` | pct | song tempo |
| `20` | t f | music stream track t (MP3/WAV/OGG; 1.4 branch `feature/flac-multichannel`: also FLAC and AAC `.m4a`/`.aac`, see `OUTPUTS.md`) |
| `21` / `22` / `23` | - | stream stop / pause / resume |
| `28` | n bytes[n] | n raw MIDI bytes for the live GM synth (running status, sysex allowed) |
| `29` | - | MIDI panic |
| `2A` | - | raw MIDI mode: every byte goes to the synth until `F5` |
| `30` | slot type | attach live chip (slot 0-3) with its default clock |
| `31` | slot n (reg val)[n] | register writes, port 0 |
| `32` | slot n data[n] | SN76489 data bytes (the chip's own byte stream) |
| `33` | slot n (reg val)[n] | register writes, port 1 (OPL3 high bank; Sega PSG: `06 xx` = Game Gear stereo) |
| `34` | slot vol pan | live chip slot volume and pan (0 left, 128 centre, 255 right) |
| `35` | slot | reset chip (silence) |
| `36` | - | frame tick (tick mode, see below) |
| `37` | reg val | one register write to the selected slot |
| `38` | slot | select slot for `37` and `39` |
| `39` | data | one SN76489 data byte to the selected slot |
| `0D` | v pan | **1.3** pan of voice v: 00 left, 80 centre (the sample's own stereo), FF right; equal power |
| `0E` | s vol pan out | **1.3** sfx s on an auto voice at vol and pan, on output out (0-8, FF = all present outputs) |
| `0F` | out lvol rvol | **1.3** output volume left / right (multichannel: left-side speakers / right-side speakers, centre + sub = average) |
| `3A` | v out | **1.3** move voice v to output out (FF = all present); keeps its pan / position |
| `3B` | bus out | **1.3** route a bus to output out (bus 1 stream, 2 MIDI songs, 3 live MIDI, 4 chip music, 5 live chips; 0 = all); **1.4** out FF = all wired outputs (not Bluetooth) |
| `24` | bus maskH maskL | **1.4** multi-route (CAPS2 `0040`): route a bus to a SET of outputs: bit n = output n (0-8), `8000` = all wired outputs; mask 0 ignored. `24 02 01 01` = songs on 0 and HDMI |
| `25` | bus mode pos | **1.4** bus placement (CAPS2 `0080`) on 5.1/7.1 outputs, bus as `3B` (0 = all): mode 0 front L/R (default, reset; pos 0), 1 room angle pos (00 front, 40 right, 80 back, C0 left; the stereo pair turned there, L/R 30° either side), 2 one speaker pos 0-7 ((L+R)/2), 3 speaker mask pos (bit n = speaker n; left-side speakers L, right-side R, centre/sub (L+R)/2; `FB` = all but sub, `FF` = all). `25 02 01 80` = songs from behind, `25 02 03 FB` = songs on every speaker, `25 02 02 02` = songs on the sub, `25 00 00 00` = reset. See `docs/OUTPUTS.md` |
| `26` | bus mode pH pM pL | **1.4** seek (CAPS2 `0100`) in what plays on bus 1 (stream music) or 2 (songs); other buses: ignored (logged). mode 0: position in ms (24 bit, up to 4:39:37), mode 1: hundredths of a percent of the length (0-10000; more = 10000). Paused stays paused. At/past the end: a track/song that loops wraps (position modulo the length), one that plays once ends (`STREAM_END` / `SONG_END`). Percent of an unknown length (raw ADTS `.aac`, a FLAC without a length) is ignored (logged). Songs: the channel state at the position is chased (bank/program, controllers, RPNs, pitch bend, pressure, tempo) and held notes restart, except on channel 10. `26 01 00 02 49 F0` = music to 2:30, `26 02 01 13 88` = song to 50% |
| `27` | bus nH nL f mode pH pM pL | **1.4** play at a position (CAPS2 `0100`): bus 1 = stream track n (1-9999, as `20`/`28`), bus 2 = song n (1-255, as `18`); f bit 0 = loop; mode and position as `26`. Past the end: a looped one wraps, a once one ends at once (music: `STREAM_END`; song: not started, logged). `27 01 00 04 00 00 02 49 F0` = `MUSIC 4,0,2:30`, `27 02 00 61 01 01 09 C4` = `LOOP 97,25%` |
| `3C` | s vol spk out | **1.3** sfx s (mono) on ONE speaker: 0 FL, 1 FR, 2 LFE (sub), 3 FC, 4 RL (surround left), 5 RR, 6 RLC (back left), 7 RRC |
| `3D` | s vol angle out | **1.3** sfx s at a room angle, clockwise: 00 front, 40 right, 80 back, C0 left (pans between the two nearest speakers) |
| `3E` | out spk vol | **1.3** volume of one speaker on one output |
| `3F` | v angle | **1.3** move voice v to a room angle (as `3D`) |

**1.3 outputs.** Output 0 = the `-D` device (always present, stereo); 1-4 = USB DACs by Pi USB socket
(`-U`); 5 = Bluetooth A2DP headset/speaker, SBC, music only (`-a`, off by default; `docs/BLUETOOTH.md`);
8 = HDMI LPCM up to 7.1 (`-H`, off by default); 6-7 spare. "All outputs" (`FF`) never includes output 5:
reach it by number (`3B 02 05` routes songs there; BASIC `ROUTE 2,BT`). A sound for an absent output is
dropped silently (the voice still runs and still posts VOICE_END). `01`, `02`, `07` and `80`-`FF` always
start their voice on output 0 at centre (`02` also resets a re-used voice's output and position).
Speaker numbers are the HDMI 7.1 slot order; on other devices the daemon maps them through the
device's ALSA channel map. A missing back speaker plays on the surround on that side (and the other way
round); other missing speakers, and every speaker on a stereo output, fold onto the front pair (left
speakers left, right speakers right, centre and sub in the middle). Room pan on a stereo output is
`sin(angle)` as a pan. Buses on a multichannel output play on FL/FR (1.4: unless placed with `25`). `26 MONO` applies to output 0
only; master volume and ducking apply to every output; each output has its own limiter.
Examples: sub only and rear-left only at the same time on HDMI: `3C 05 FF 02 08  3C 06 FF 04 08`;
explosion on every output, hard left: `0E 07 FF 00 FF`; chip music to USB output 2: `3B 04 02`.

CoCo sound boards (CoCo PSG, Game Master Cartridge, Speech/Sound Cart PSG, Symphony 12, X-SID,
MEGA-mini OPL3, SuperSprite FM+, SirSound) map onto these types with their own clocks through
`LCCLOCK`; `coco/PRESETS.md` lists them and avbdrv1's `AVB_LCPRESET` sends them (assemble with `AVB_PRESETS=1`).

Live chip types: 1 SN76489 (Tandy/PCjr/BBC, 3.579545 MHz), 2 SN76494 (no /8 prescaler, default
clock 447.443 kHz; set your board's clock with `LCCLOCK`),
3 Sega PSG, 4 AY-3-8910 (1.789773 MHz), 5 YM2149 (2 MHz), 6 SID 6581, 7 SID 8580 (985.248 kHz),
8 OPL2 (3.579545 MHz), 9 OPL3 (14.31818 MHz), 10 YM2413 OPLL (3.579545 MHz).
AY/YM: `reg` 0-15. SID: `reg` 0-24. OPL2/OPLL: register number 0-FF. OPL3: port 0/1 = `31`/`33`.

### Timing of live chip writes

By default each write is played `LATENCY` ms (default 30) after it arrives, which smooths the
serial link's jitter. In tick mode (`TICKRATE` set, e.g. 6000 = 60.00 Hz) writes are grouped
by `36` ticks and replayed at exact 1/rate intervals: put one `36` after each frame's writes.
If the CoCo drifts more than 3 ticks from the Pi's clock the queue resyncs.

Link budget at 38400 baud: 3840 bytes/s, 64 bytes per 60 Hz frame. A full AY frame (14
registers as one `31` block) is 31 bytes; typical music changes 4-8 registers (11-19 bytes).

## Queries and setup frames

| CMD | Request DATA | Reply DATA |
|---|---|---|
| `01` VERSION | - | maj min capsH capsL |
| `02` STATUS | - | voicesH voicesL stream song chip duck events flags (b0 MIDI ready, b1 mono) |
| `03` CHIPSTAT | - | state tuneH tuneL sub subs fmt posH posM posL order row |
| `04` EVENTS | [max 1-8, default 4] | count, then count x (type a b c) |
| `05` SONGSTAT | - | state song vol tempo posH posM posL |
| `06` STREAMSTAT | - | state trkH trkL vol countH countL |
| `07` CHIPINFO | nH nL | fmt subtunes len title[len <= 24] (fmt 0 = no such tune) |
| `08` COUNTS | - | sfxH sfxL songs chipH chipL tracksH tracksL |
| `09` MIDISTAT | - | flags voices evH evM evL peakH peakL vol |
| `0A` LIVESTAT | - | type0 type1 type2 type3 writesH writesM writesL overflows |
| `0B` PING | any | same bytes |
| `0C` OUTPUTS | - | **1.3** 9 bytes: channels of outputs 0-8 (0 = absent), e.g. `02 00 02 06 00 00 00 00 08` |
| `10` ROUTES | - | **1.4** (CAPS2 `0040`) 10 bytes: route mask H L of buses 1-5 as in `24`, e.g. `00 01 01 01 00 01 00 01 00 01` |
| `11` PLACES | - | **1.4** (CAPS2 `0080`) 10 bytes: placement (mode pos) of buses 1-5 as in `25`, e.g. `00 00 01 80 00 00 03 FB 00 00` |
| `13` SPRASK | kind n pH pL | **1.4** (CAPS2 `0200`) sprite question, 8 bytes: four signed big-endian words w0-w3. kind 0 `WHERE n`: x y frame flags (b0 shown, b1 moving, b2 animating, b3 screen-space, b4 sheet loaded); 1 `HIT n,p`: pixels-touch(1/0) boxes-overlap(1/0) 0 0; 2 `HIT n`: lowest touching sprite (-1 none) count highest (-1) 0; 3 `HITTILE n,p`: hit(1/0) centre-tile (-1 off map) column row; 4 `TILEAT n`: centre-tile column row 0. p is a sprite (kind 1) or tile number 0-65535 (kind 3). w0 = `8000` (-32768) and the rest 0 = no answer (no renderer, renderer busy over 100 ms, unknown kind). Request lengths 2-4 (missing p bytes = 0); other lengths are ignored. See VIDEO.md |
| `14` BUSPAN | bus pan | **1.4** (CAPS2 `0800`) (no reply) balance of bus 1-6 (as `08`; 0 = all of 1-6): 00 left, 80 centre (default, bit-identical mix), FF right. The side the bus moves away from is scaled (linear), the other stays at unity. Not applied to 3-8 channel music |
| `15` SFXWAIT | [s] | **1.4** (CAPS2 `0800`) 4 bytes: once loops any s = how many one-shot and looping voices play sfx s (no request byte: any sfx, any = 1). In BASIC (`WAIT SFX [s]`) this reply is not sent: the Pi leaves BREAK (BUSY) after the line until once = 0, at most 10 s, then BREAK (READY) again |
| `16` SAVE | off nlen name[nlen] data[k] | **1.4** (CAPS2 `1000`) keep a blob on the Pi's persistent storage (`/sbdata/save/NAME.SAV`, or `AVB_SAVE_DIR`). name = 1-8 bytes `A-Z 0-9` (`a-z` taken as capitals; anything else: bad name). off 0: the blob becomes exactly data (k = 0 deletes it); off > 0: bytes off..off+k-1 are replaced, the rest kept, a gap is zeros. At most 4096 bytes per name, 64 names. `off` is still one byte (0-255): a patch starting at 256 or above uses frame `29` kind `03`. Reply 8 bytes = four signed words: status, size after, names free, 0. status 0 ok, 1 bad name, 2 too big (off + k > 4096), 3 store full (a new name when 64 exist), 4 storage error (no folder / can't write), 5 not saved. Written to NAME.TMP, flushed, renamed over (a power cut leaves the old or the new blob). BASIC `SAVE 'NAME',n,...` = off 0 + the numbers as big-endian words |
| `17` LOAD | off cnt nlen name[nlen] | **1.4** (CAPS2 `1000`) read bytes: reply `status size data[cnt]` (2 + cnt bytes, cnt 0-253, off still one byte 0-255; bytes past the end are 0; on an error status <> 0, size 0, data 0). The size byte is the true length if it is ≤ 255, or 255 if the blob is larger (use frame `29` LOADS for the 16-bit length) |
| `18` LOADW | word nlen name[nlen] | **1.4** (CAPS2 `1000`) read four words: reply 8 bytes, words word..word+3 of the blob (big-endian, signed; a word past the end, a bad name or no such name = `8000`). This is BASIC `LOAD 'NAME'[,i]`; the answer has the frame-13 shape, so the `AVBRX` helper reads it |
| `19` SAY | text[1-200] | **1.4** (CAPS2 `2000`) (no reply) speak printable ASCII text (other bytes = space). A separate speech program (flite by default) makes a WAV that plays as sfx 255 on an automatic voice at the `06` sfx volume, so `08 06 v`, frame `14` bus 6, `03 FF` / `0A`, frame `15` (255 or any) apply; frame 15 counts a sentence as playing from the moment it is received. Sentences play one after another, at most 4 waiting (more are dropped, logged); `03 FF` / `0A` drop the waiting ones. Ignored (logged) when CAPS2 `2000` is clear |
| `1A` JOY | n [part] | **1.4** (CAPS2 `8000`) USB gamepad n (0-3), part 0-2 (missing = 0). Reply 8 bytes, four signed big-endian words: part 0 = x y buttons dpad (sticks -127..127, x right / y down positive; buttons bit 0 A/south, 1 B/east, 2 C, 3 X/north, 4 Y/west, 5 Z, 6 TL, 7 TR, 8 TL2, 9 TR2, 10 SELECT, 11 START, 12 MODE, 13 THUMBL, 14 THUMBR, or BTN_TRIGGER.. bits 0-15 on a joystick; dpad 1 up 2 down 4 left 8 right), part 1 = rx ry lt rt (triggers 0-255), part 2 = pads-plugged-in 0 0 0. **REV-13:** `n 3 speed` (3 data bytes, part must be 3; speed 0 = 8) = part 3: dx dy buttons-pressed-since-the-last-part-3-question (cleared by it) buttons-held; dx/dy are steps -speed..speed (stick with a dead zone of 16 of 127, minimum step 1 beyond it; a d-pad press is a full step and wins). No pad n (or part > 3) = `8000 0 0 0`. Wrong length (not 1 or 2 bytes, or 3 bytes with a part other than 3): no reply. Same shape as frame `13`, so BASIC `JOY n[,part[,speed]]` (speed only with part 3) sends it on the printer line and `AVBRX` reads the answer. Pi: Linux evdev, `/dev/input/event*` rescanned every second (daemon user in group `input`; `AVB_JOY=off` disables, `AVB_JOY_DIR` moves the folder) |
| `1B` GRAB | - | **1.4** (CAPS2 `4000`) screenshot: the renderer saves the frame it is showing (the current canvas, all layers and effects) as `GRABnnnn.PNG` (`/sbdata/grab`, or `avbvideo --grab DIR` / `AVB_GRAB_DIR`; nnnn = highest there + 1, written as `.TMP` then renamed). Reply 8 bytes = four signed words: status number files free; status 0 saved, 3 full (`AVB_GRAB_MAX` files, default 100, or number 9999 used), 4 can't write; `8000 0 0 0` = no renderer or no answer within 1.5 s. Any data byte: no reply. BASIC `GRAB` (`GB`), answered after the line; `AVBRX` reads it. Internally the daemon asks the renderer `41 06 A0 seq 05 00 00 00` (ask kind 5); frame `13` refuses kinds above 4 (`8000`) |
| `1C` GAME | name[0-8] | **REV-8** (CAPS3 `0001`) choose the game folder: name = 1-8 bytes `A-Z 0-9` (`a-z` taken as capitals) selects `GAMES/NAME` (`/sbdata/games/NAME`, or `AVB_GAMES_DIR`) for frames `16`-`18`, `1D` and `29`; no name = back to the default folder (`/sbdata/save` / `AVB_SAVE_DIR`, as before REV-8). One game for the whole Pi (both links), kept until the next `1C` or a daemon restart. Reply 8 bytes = four signed words: status (0 ok, 1 bad name: the game is not changed), names saved in that folder, names free (64 - names), high-score entries. Nothing is made on disk until the first write; at most 256 game folders (a new one beyond that: status 3 on the write). A symlinked game folder is refused (status 4). On status 0 the named sound bank for that game is also loaded into RAM from `/sbdata/games/NAME/sfx` (cleared when the name is empty); play-by-name then uses the effective table (see frame `2B`). On status 0 the daemon also sends VDATA `8B` so the renderer uses `/sbdata/games/NAME/pic` (or the shared `/sbdata/pic` when the name is empty); a failed GAME does not clear the picture folder. BASIC `GAME 'NAME'` / `GAME` (`GM`) |
| `1D` HISCORE | kind ... | **REV-8** (CAPS3 `0001`) the current folder's top-10 table `HISCORE.TXT` (text, `score name` per line, best first, written as `.TMP` + rename). kind `00 i`: entry i (1-10) -> 32 bytes = 16 signed words: score/10000, score MOD 10000, name length L (0 = none), name chars 1-10 (0 past L), i, entries, status (0 ok, 5 no entry i; then the rest 0). kind `01 s3 s2 s1 s0 name[...]`: add score s (big-endian, 0-99999999) for name (printable ASCII, spaces at the ends dropped, cut to 10) -> 8 bytes: place (1-10, 0 = not in the table), entries after, status (0 ok, 1 bad name, 2 score too big, 3 too many game folders, 4 storage error), 0. Equal scores: the older entry stays above. kind `02`: clear the table -> `0 0 status 0`. Other lengths / kinds: no reply. BASIC `HISCORE 'NAME',score`, `HISCORE i`, `HISCORE CLEAR` (`HS`); the REV-8 `AVBRX` reads up to 16 words |
| `1E` CAPS3 | - | **REV-8** 2 bytes, big-endian CAPS3 word: bit `0001` = frames `1C` `1D` (game folders, high scores); bit `0002` = frame `1F` (wall clock: BASIC `DATE` / `TIME` / `CLOCK`); bit `0004` = frame `29` (file cabinet: DIR / LOADS / KILL / 4 KB blobs); bit `0008` = frame `2A` (BASIC `PAIR` / Bluetooth pairing); bit `0010` = frame `2B` (named sound library: BASIC `SFX 'NAME'` / `SOUNDS` / `WAIT SFX 'NAME'`); bit `0020` = frame `2E` (Bluetooth / USB HID: BASIC `KEY` / `MOUSE`); bit `0040` = frame `2F` (BASIC `REMOTE`); bit `0080` = frame `30` (Line Printer VII: BASIC `PRINTER` / `LP` / `PRINTER JOB`); bit `0100` = frame `31` (GET/PUT pictures: BASIC `GET` / `PUT` / `PAINT` / `DRAW` / `PSET` / `PRESET` / `KILPIC` / `IMAGES`, and `SPRITE n,x,y,'NAME'`); bit `0200` = frame `32` (sound banks: BASIC `SOUNDFONT` / `SOUNDFONTS` / `SOUNDFONT DEFAULT`, and `MIDI` as short `28`). Bit `0400` covers FASTPRINT and bit `0800` covers the [minimap, E2 markers and E3 sprite placement](VIDEO.md#overview-markers). Bit `1000` indicates PLAY with live MIDI enabled. (CAPS2 bit `0020` is the 115200 link, a different word.) An older Pi does not answer this frame: treat a timeout as `0000`. Data bytes: no reply |
| `1F` CLOCK | kind | **CAPS3 `0002`** the Pi's local wall clock (`localtime_r`, the daemon's time zone; this Pi is `America/Toronto`). kind `00` (`CLOCK` / `CK`) -> 16 bytes = 8 signed big-endian words: year, month (1-12), day, weekday (0=Sunday .. 6=Saturday), hour (0-23), minute, second, minutes from UTC (EST -300, EDT -240). kind `01` (`DATE` / `DT`) -> 8 bytes = year month day weekday. kind `02` (`TIME` / `TM`) -> 8 bytes = hour minute second weekday. Other lengths / kinds: no reply. BASIC uses the `AVBRX` helper (`USR0`); `TI` is already `TINT`, so `TIME`'s short form is `TM` |
| `12` POSITION | bus | **1.4** (CAPS2 `0100`) 10 bytes: bus state posB3..B0 totalB3..B0 (ms, big endian; state 0 stop 1 play 2 pause 3 loading). Bus 1 = stream (total 0 = unknown: ADTS, or an MP3 still being indexed), 2 = song (song time; the `1D` tempo does not change it), 4 = chip music (position only, total 0); other buses: all 0 |
| `29` FILES | kind ... | **file cabinet** (CAPS3 `0004`) the current folder (`/sbdata/save`, or `/sbdata/games/NAME` after frame `1C`). kind `00 i`: DIR. i omitted or 0 -> 8 bytes = four signed words: status 0, names saved, names free, 0. i 1-64 -> 32 bytes = 16 signed words: size in bytes, name length L (0 = no entry i), name chars 1-8 (0 past L), i, names, free, 0, 0, status (0 ok, 5 no entry; then L=0). Names are A-Z then 0-9; `HISCORE.TXT` is not listed; a `NAME.SAV` symlink is skipped. kind `01 nlen name [offH offL]`: LOADS -> 32 bytes: status, total length, 14 bytes starting at off (0 past the end; off default 0). kind `02 nlen name`: KILL -> 8 bytes: status, 0, names free, 0 (the same delete as frame `16` with no data). kind `03 offH offL nlen name data[k]`: SAVE at a 16-bit offset, same rules as frame `16`, reply 8 bytes: status, size after, names free, 0 (this is how a blob past the 1-byte `off` of frame `16` is written). Other lengths / kinds: no reply. BASIC `DIR` / `DIR i` (`DR`), `KILL 'NAME'` (`KL`), `LOADS 'NAME'[,i]` (`LS`); `SAVE 'NAME','text'` uses frame `16` (or kind `03` with `SAVE 'NAME',@off,'text'`) |
| `2A` PAIR | kind ... | **Bluetooth pairing** (CAPS3 `0008`). kind `00` [filter]: open or report the 60 s discoverable/pairable window. filter omitted or 0 = any HID; `01` keyboard, `02` mouse, `04` pad, `03` keyboard or mouse (`PAIR KEYS`). The filter is applied only when a window opens; a later kind `00` only reports. Reply is 8 bytes = four signed words for statuses 0-9: status, seconds left (0 if not listening), code_hi, code_lo. Status 10 (found, confirm) replies 32 bytes = 16 signed words: status 10, seconds left, name length L (0-16), 16 name characters packed two per word in words 3-10 (high byte first), type in word 11 (1 keyboard, 2 mouse, 3 combo, 4 pad). status 0 idle, 1 listening, 2 just paired, 3 timed out, 4 Bluetooth not ready (no `hci0`), 5 no list entry, 6 type this code on the device (DisplayPinCode / DisplayPasskey), 7 numeric confirm (`PAIR YES` / `PAIR NO`), 8 host PIN (`PAIR PIN n`), 9 failed, 10 found a candidate (show the name; `PAIR YES` bonds, `PAIR NO` ignores that address and keeps scanning). For statuses 6 and 7, code_hi is the code / 10000 with bit `0x80` set when the code has 6 digits, and code_lo is the code % 10000 (a 4-digit code has hi 0). The digits are for the CoCo screen only; they are never spoken and must not be logged as digits. A `PAIR` while the window is open only reports; statuses 6-8 and 10 are not consumed by kind `00`. After a 2, 3 or 9 has been read, the next kind `00` opens a new window. A passkey or a status-10 offer extends the window to now+window_sec. kind `01 i`: list. i 0 -> 8 bytes: status (0 or 4), count of paired devices, 0, 0. i 1-64 -> 32 bytes = 16 signed words: status (0 ok, 5 no entry, 4 not ready), name length L (0-16), 16 name characters packed two per word in words 2-9 (high byte first), i, count, three words of the 6-byte address, 1 if connected now. Names are alphabetical. **REV-21:** kinds `01` and `02` are answered from a list the pair thread keeps in memory (refreshed at start, when HID devices come and go, after pair / forget, every 15 s and on every window poll), so they no longer run `bluetoothctl` on the serial thread (that took about 2.2 s with 3 devices on the Pi 3, longer than the CoCo's `AVBRX` wait). kind `02 i`: forget device i (1-64) -> 8 bytes: status, 0, count after, 0 (REV-21: answered at once; the pair thread runs the removal afterwards and logs a failure). kind `03`: `PAIR YES` (status 7 or 10) -> 8 bytes, the resulting status. kind `04`: `PAIR NO` on status 7 -> status 9; on status 10 -> back to listening (the address is skipped). kind `05` + 4-byte big-endian uint32 PIN (0-999999): `PAIR PIN n` (status 8) -> 8 bytes. Other lengths / kinds: no reply. BASIC `PAIR` / `PAIR KEYBOARD` (`KB`) / `PAIR MOUSE` (`MS`) / `PAIR PAD` (`PD`) / `PAIR KEYS` (`KM`) / `PAIR i` / `PAIR FORGET i` / `PAIR YES` / `PAIR NO` / `PAIR PIN n` (no short word for PAIR itself). Pairing keys live on `/sbdata/bluetooth`. The daemon registers an in-process sd-bus KeyboardDisplay agent (`AVB_HAVE_SYSTEMD`); do not also start `bluetoothctl --agent`. During the window it keeps `StartDiscovery` running on a second sd-bus connection and offers the first matching HID device that is not already bonded as status 10 (it never auto-calls `Device1.Pair`). An already-bonded match is connected and reported as status 2 instead of status 10. Cancelling the window must not `Reject` an agent request for an already-bonded device (that can drop the keys). After `PAIR YES`, `Device1.Pair` runs and the existing passkey flow (statuses 6-8) still works. Classification: keyboard = Appearance `0x03C1` or CoD keyboard bit; mouse = `0x03C2` or CoD pointing; generic `0x0180` / gamepad / joystick / remotes = PAD, never keyboard. Phones and audio are ignored. Discovery stays on while a found name / passkey / confirm / PIN extends the window, and is stopped when the window closes. There is no one-shot `bluetoothctl scan`. A BLE remote with no QWERTY letter keys, once paired, is claimed as a `JOY` pad (frame `1A`: d-pad and Select/OK only) and is also read with frame `2F` (`REMOTE`) for every `EV_KEY` press. A QWERTY keyboard is not a pad (see `is_pad`). Keyboards and mice use frame `2E` |
| `2B` SFXLIB | kind ... | **named sound library** (CAPS3 `0010`). Names are resolved into RAM at start (shared folder `/sbdata/sfx` or `AVB_SFX_DIR`, plus named files in `BASE/sfx`) and again on a successful GAME (`/sbdata/games/NAME/sfx`); `SFX 'NAME'` never touches the disk at play time. kind `00` (`SOUNDS`): 8-byte reply = four signed words: status 0, names, mixer slots still free, how many of those names come from the current game folder. kind `01 i` (`SOUNDS i`, i 1-64): 32-byte reply = 16 signed words: slot, name length L (0 = no entry i), name chars 1-8 (0 past L), i, names, slots free, 1 if this name is from the game folder (0 = shared), 0, status (0 ok, 5 no entry). Names are alphabetical (the effective set: a game name overrides a shared one). kind `02 nlen name [vol [pan [out]]]` (`SFX 'NAME'`): play the named effect (same 16 voices and bus 6 as `SFX n`); no reply. Unknown name: log and ignore. kind `03 nlen name` (`WAIT SFX 'NAME'`): 4-byte reply, same layout as frame `15` (once, loops, 0, slot) so the UART wait hold can use it. Unknown name: no reply (must not wait for slot 0). Other lengths / kinds: no reply. BASIC `SFX 'NAME'` / `S 'NAME'`[,vol[,pan[,out]]], `WAIT SFX 'NAME'` / `WS 'NAME'`, `SOUNDS` / `SOUNDS i` (`SN`). Max 64 named sounds, 5 s / 2 MB per bank. Slots prefer 200-254; never 255; never overwrite an existing numbered slot. |
| `2E` HID | kind ... | **keyboard and mouse** (CAPS3 `0020`). Do **not** reuse frames `2C` or `2D` (they are the 115200 handshake). kind `00` (`KEY` / `KY`): 8-byte reply = four signed words: CoCo ASCII code (0 if the queue is empty), keys still waiting, modifiers (bit 0 Shift, 1 Ctrl, 2 Alt, 3 Caps Lock), connected flags (word 3, see below). Queue length 32, drop oldest, press only (typematic value 2 ignored). Enter 13, BREAK 3 (Esc or Ctrl+C), CLEAR 12 (Delete or Ctrl+L), left/backspace 8, right/tab 9, down 10, up 94, space 32. **Mouse kinds, renumbered 1 Dec 2026 (a deliberate breaking change before release; kind `00` is unchanged):** kind `01` (`MOUSE` / `MS`): position 0-255 x and y (clamped, never wraps, 128,128 in the middle); reply x, y, buttons (bit 0 left, 1 right, 2 middle), connected flags. kind `02` (`MOUSE 0`): the same position as 0-63 (32,32 in the middle). kind `03` (`MOUSE 1`): recenter, clear deltas, reply the 0-255 position (128,128) and the buttons like kind `01`. kind `04` (`MOUSE 2`): deltas since the last kind `04` (signed words, then cleared), plus current buttons. Internally one position 0-510 REL units: 0-255 is half, 0-63 an eighth. Before 1 Dec 2026: `01` = 0-63, `02` = deltas, `03` = recenter (reply 0-63). **Word 3 of every kind-`00`-`04` reply (REV-21, 1 Dec 2026; it was always 0, so older programs are unaffected): bit 0 = a keyboard is connected now, bit 1 = a mouse is connected now.** Capabilities and bus only, any brand: only USB and Bluetooth input devices count (the Pi's own `vc4-hdmi` CEC input on bus `0x1E` has REL_X/REL_Y but never counts); a keyboard+mouse node without LEDs (the MX Master 3 is one such node) counts as a mouse only; a combo keyboard with a Caps Lock LED counts as both. `MOUSE` (kind `01`) is the side-effect-free way to read them (`KEY` pops a key). `AVB_HID=off`: 0. Other lengths / kinds: no reply. A mouse is not a `JOY` pad. `AVB_HID=off` / `AVB_HID_DIR`. BASIC `KEY` / `KY`, `MOUSE` / `MS` / `MS 0` / `MS 1` / `MS 2`. One merged key queue, one shared pointer. |
| `2F` REMOTE | (no data) | **BLE remote buttons** (CAPS3 `0040`). No payload. Reply 8 bytes = four signed words: linux `KEY_*` code (0 if the queue is empty), presses still waiting, 0, number of connected remote-style pads (arrow keys + Select/OK/Enter, no QWERTY, no analog stick, `BUS_BLUETOOTH`). Queue length 32, drop oldest, press only (typematic value 2 and releases ignored). A USB gamepad does not feed this queue. `AVB_JOY=off` answers `0 0 0 0`. Other lengths: no reply. BASIC `REMOTE` / `RM`. Implemented in the existing joy watcher (`src/joy_linux.c`). |
| `30` PRINTER | (no data) | **Line Printer VII** (CAPS3 `0080`). Last-job query. No payload. Reply 32 bytes = 16 signed words: status (0 ok, 1 no job yet, 2 PDF failed), page count, PDF size high, PDF size low, then 16 bytes of name (0-padded), flags (bit 0 = `.prn` kept, bit 1 = debug on), then zeros. Other lengths: no reply. This is a *frame* `30`; short command `30` remains live-chip attach. BASIC `PRINTER JOB` / `LP JOB`. Capture itself is a BASIC text mode (`PRINTER` / `LP` [`'NAME'`]), not a frame; PDFs land in `/sbdata/print/`. See `docs/PRINTER.md`. |
| `31` PIC | kind ... | **GET/PUT pictures** (CAPS3 `0100`). This is a *frame* `31`; short command `31` remains LCREGS (framed short `B1`). kind `00` (`IMAGES`) -> 8 bytes: names, free (32 − names, min 0). kind `01 i` (`IMAGES i`, i 1-32) -> 32 bytes = 16 signed words: width, height, name length L, name chars, i, names, free, from-game (1 = game folder), status (0 ok, 5 no entry). kind `02 nlen name x1H x1L y1H y1L x2H x2L y2H y2L` (`GET`, nlen 1-8, length = 10+nlen): the daemon sends VDATA `41 (nlen+10) 86 nlen name x1 y1 x2 y2` and waits up to 1.5 s for renderer ask kind 6 (not via frame `13`) -> 8 bytes: status (0 ok, 1 bad name, 2 bad rect, 3 catalog full, 4 I/O, 5 not found; timeout `8000`), width, height, free slots. Corners are inclusive and swapped if inverted; GET reads only the draw layer. kind `03 nlen name` (`KILPIC`): VDATA `41 (nlen+2) 8C nlen name`, then the effective file is deleted -> 8 bytes: status, names, free. Other lengths / kinds: no reply. BASIC `GET` / `IMAGES` / `KILPIC` (`GT` / `KP`); `PUT` / `DRAW` / `PAINT` / `PSET` / `PRESET` / `SPRITE n,x,y,'NAME'` are video bytes, not this frame (VDATA `87`/`88`/`89`, VCMD `5A`/`5B`). Pictures are `NAME.PNG` in `/sbdata/pic` or `/sbdata/games/NAME/pic` after frame `1C`; a successful `1C` also sends VDATA `8B` so the renderer switches folders. Post-RC11 text VDATA packets use `41 len` followed by one of `93 scale` (TEXTSIZE 1–8), `94 r g b` (INKRGB), `95 xH xL yH yL text` (TEXTXY), `96 rowH rowL text` (CENTER), or `97 posH posL text` (PRINT@). Length includes the subcommand and excludes the two header bytes. Words are big-endian. Pixel coordinates are signed, rows are nonnegative signed words and cell offsets are unsigned. Text runs to the end of the payload without a terminator. After RC11, VCMD `40 01 m` selects MODE 0–12. HSCREEN 1/2 emits MODE 7 and HSCREEN 3/4 emits MODE 8. VDATA `41 02 91 p` selects PMODE 0–4 with a 256×192 drawing grid. VDATA `41 02 92 a` selects aspect 0 (square), 1 (4:3) or 2 (fill). See [canvas sizes](VIDEO.md#screen-resolutions). VDATA `41 04 8E R G B` selects a direct pen. `41 08 8F xH xL yH yL R G B` draws one direct pixel without changing the pen. Coordinates are signed big-endian words and channels are unsigned bytes. Other lengths for these two subcommands are ignored. Next free query frame was `32` (now sound banks, below). See `docs/VIDEO.md`. |
| `32` SOUNDFONT | kind ... | **Sound banks** (CAPS3 `0200`). A *frame* `32`; short `32` remains LCDATA (framed short `B2`). Answers are big-endian 16-bit words. kind `00` (`SOUNDFONT` / `SOUNDFONTS`) -> 32 bytes: number (0 = start-up bank not in `banks.txt`), state (0 ready, 1 loading, 2 failed: the previous bank is back), count, name length L, 8 name chars, size MB, gain x100, switches since start, default (`default.txt` line, 0 none). kind `01 i` (`SOUNDFONTS i`, 1-16) -> 32 bytes: i, present, size MB, L, 8 chars, count, current, gain x100, status (0 ok, 5 no entry). kind `02 n` (`SOUNDFONT n`, 0 = start-up bank) / kind `03 nlen name` (`SOUNDFONT 'NAME'`, 1-8 A-Z 0-9) -> 8 bytes: status (0 started or already in use, 1 bad name, 5 no such bank, 6 file missing, 7 busy), n (kind 03: 0), count, state. kind `04 n` (`SOUNDFONT DEFAULT n`) -> 8 bytes: status (0, 5, 6 = missing or not writable), n, count, default; writes `soundfonts/default.txt` (n 0 deletes it) for the next start. A switch stops the song and silences live MIDI until the bank is in; poll kind 00 until state 0. Banks: `soundfonts/banks.txt` beside the `-G` bank, `FILE GAIN NAME` per line (`src/sfbank.h`). Raw live MIDI from BASIC (`MIDI b1,...`) is the existing short `28 n bytes`. Do not use `2C`/`2D`. Next free query frame is `33`. |
| `38` CONTROL | selector and parameters | CAPS3 `4000`. Physical UART at 38400 only. [Native controls](NATIVE_CONTROL.md) for reset, power, modem, printer and debug. No binary reply. |
| `37` SOUND | 5 or 1 | CAPS3 `2000`. Queue pitch, duration (each 1–255, duration in 1/15 s), volume, pan (each 0–255), voice (1–8). One byte stops voice 1–8 or all (0). No reply. FASTPRINT status 2 invalid, 4 full. Short `37` remains LCW. |
| `36` PLAY | compact ASCII | CAPS3 `1000`. Send the [PLAY body](BASIC.md#play-from-color-basic) without the PLAY prefix, uppercase without spaces, 1–96 bytes, e.g. `T4O2CDE`, `LOOP2,32,L4CG`, `STOP2`. No reply. Short `36` remains LCTICK. FASTPRINT uses a standalone line and reports 2 invalid, 3 MIDI disabled, 4 full. |
| `20` CUE | id kind ... | (no reply) kind 0: chip time msH msM msL; 1: chip order row; 2: song time msH msM msL. id 0-7 |
| `21` CUECLEAR | - | (no reply) |
| `22` EVMASK | maskH maskL | (no reply) bit (type-1) enables event type; default all |
| `23` LCCLOCK | slot type hz(4, big endian) | (no reply) attach with a custom clock |
| `24` TICKRATE | centiHzH centiHzL | (no reply) 0 = off (latency mode) |
| `25` LATENCY | msH msL | (no reply) |
| `26` MONO | 0/1 | (no reply) L+R downmix of the whole mix (Pi 3 cassette feed uses the left channel) |
| `27` CHIP16 | nH nL sub flags | (no reply) chip tune 1-65535 |
| `28` STREAM16 | tH tL flags | (no reply) |

State: 0 stop, 1 play, 2 pause, 3 loading; bit 7 = looping. Format: 1 SID, 2 VGM/VGZ,
3 tracker (MOD/XM/S3M/IT/MPTM and the other libopenmpt formats), 4 GME (NSF/NSFE/GBS/SAP/AY/KSS/
SPC/HES), 5 AdPlug (RAD/IMF/DRO/HSC/A2M/...), 6 YM, 7 PMD (NEC PC-98/PC-88: PMD `.M/.M2/.MZ` and
FMP `.OPI/.OVI/.OZI`), 8 MDX (Sharp X68000), 9 Musica (CoCo Musica / Musica II `.MUS`), 10 Orchestra-90
(CoCo Orchestra-90 CC `.ORC/.ASC` or the CoCo editor file), 11 BWII (CoCo Bells & Whistles II
`.BW2/.BWII`, or a `.BIN` editor save). Order/row are FF when the format has none. A client should treat unknown
format numbers as "other".

Capability bits (VERSION): 0001 SID, 0002 VGM, 0004 tracker, 0008 GME, 0010 AdPlug, 0020 YM,
0040 PMD, 0080 MDX, 0100 live chips, 0200 events, 0400 MIDI synth available, 0800 Musica, 1000
Orchestra-90, 2000 Bells & Whistles II, 4000 BASIC text mode on the UART (1.2), 8000 outputs / pan /
speakers / routing (1.3, always set). A library format bit is set only if the daemon was built with that
library; 0800, 1000 and 2000 are always set (the players are part of AV_Banger, src/cocomus.cpp). A full build with the
MIDI synth off reports BBFF over the socket and FBFF on the UART with BASIC mode on (1.2: 3BFF / 7BFF).

## Events

Events are queued on the Pi (32 deep; `7F` OVERFLOW is posted when it fills) and read with
`EVENTS`. `STATUS` byte 6 says how many are waiting, so a game can poll cheaply.

| Type | Name | a | b | c |
|---|---|---|---|---|
| 1 | CHIP_END | tune low | tune high | subtune |
| 2 | CHIP_LOOP | tune low | tune high | loop count |
| 3 | SONG_END | song | 0 | 0 |
| 4 | SONG_LOOP | song | loop count | 0 |
| 5 | STREAM_END | track low | track high | 0 |
| 6 | CUE | cue id | bus (4 chip, 2 song) | 0 |
| 7 | VOICE_END | voice | sfx | 0 (only for `02` with flag b2) |
| 8 | LOAD_FAIL | bus (4 chip) | number low | number high |
| 7F | OVERFLOW | - | - | - |

A user stop (`12`, `19`, `21`, `0A`) does not post an END event.

## Chip music files

`~/cocomixer/chip/NNN-anything.ext`, NNN = tune number (the lowest-sorting name wins if two
share a number). Extension routing: `.sid .psid .rsid .mus .str .prg` (incl. 2SID/3SID) sidplayfp;
`.vgm .vgz .s98 .dro .gym` AV_Banger register player and ymfm (see limits below); `.nsf .nsfe .gbs .spc .sap .kss .ay .hes` game-music-emu;
`.ym` StSound; `.rad .imf .wlf .hsc .d00 .cmf .a2m ...` AdPlug; `.m2 .mz .opi .ovi .ozi` 98fmplayer
(PMD/FMP); `.mdx` mdxmini; `.m` is PMD only if the file has a PMD header, otherwise AdPlug (Ultima 6); anything
else libopenmpt accepts (`.mod .xm .s3m .it .mptm .669 .med .okt .stm .ult ...`) the tracker backend.
PMD/FMP: FM, SSG and PCM parts play (PCM files such as `.PPC/.PVI/.PZI` sit beside the song); the
YM2608 rhythm section is silent because AV_Banger uses no ROM.
MDX: the PDX sample bank named in the MDX header must be in `chip/`, unnumbered, with the exact
(case-sensitive) name, e.g. `chip/050-tune.mdx` + `chip/TUNE.PDX`. Without it only the FM parts
play. CHIPINFO reads the title from the MDX header (no PDX load).
CoCo files (players written for AV_Banger, no ROM): `.mus` is Musica when the file is a
CoCo DECB binary of Musica's shape (5-byte header, 1024 bytes of wave tables, a tempo block, 9-byte
note blocks), otherwise it stays Sidplayer (SID). Musica plays at its native 6171.6 Hz rate
(PLAY.BIN: 145 CPU cycles per DAC sample), resampled; the Musica II title lines are the CHIPINFO
title. `.orc` and `.asc` are Orchestra-90 CC Music Language text (PC/CompuServe copies, CR LF or
CR); a digit-prefixed file with **no extension** is Orchestra-90 when it is the packed CoCo
editor buffer (bit 7 set on the first byte of every line). The title is the first `/` comment.
Orchestra-90 timing: the manual gives no absolute time base, so AV_Banger times the cartridge
demo (William Tell, NQ=66) at the manual's "approximately one minute" (NQ=C0 = about 108 quarter
notes per minute). A `.orc` that does not compile reports LOAD_FAIL.
Bells & Whistles II (*THE RAINBOW*, June 1987): `.bw2` and `.bwii` are claimed by name (a bad or
truncated file reports LOAD_FAIL). A `.bin` is BWII only when it is an exact editor save (DECB, load
`$2E00` "music+config" or `$4000` "music", exec `$A027`, valid 5-byte blocks to an end block), so
other CoCo `.bin` programs are not claimed. A config-only save has no music and reports LOAD_FAIL.
It plays at the Fast Play rate (1.789773 MHz / 295 cycles = 6067.0 Hz), resampled, so pitches are
about 42 cents flat of the article's table (which assumed 288 cycles). A music-only save uses the
program's cold-start tables. A backward music jump ends a one-shot play (CHIP_END) or loops (CHIP_LOOP).
The format has no title; CHIPINFO gives the file name. Details: `docs/BWII_FORMAT.md`.
Optional: `chip/Songlengths.md5` (HVSC, for SID "play once"). No ROM files are needed. A few RSID
tunes that rely on the original C64 BASIC/KERNAL, and OPL4 wavetable (sample) parts of VGMs, may
be silent or wrong.

### Register playback coverage

The player accepts VGM and gzip-compressed VGZ for TI/Sega PSG, AY, YM2413,
YM2151, YM2203, YM2608 FM/SSG, YM2612, YM3526, YM3812, YMF262 and YMF278B FM.
It supports basic YM2612 PCM banks and DAC writes. Other chip commands,
stream-control extensions, sample ROM blocks and OPL4 PCM are unsupported.
The other readers cover uncompressed S98 v1/v3, DOSBox DRO v1/v2 and
unpacked GYM. Unsupported commands can fail to open. The VGM capability
bit identifies this family of formats, not every device or file revision.
Files expand to at most 32 MiB with at most two million timed events.
Retest your own music before replacing a working installation.

## Link modes (1.2, serial port only)

The socket never changes. On the UART, `avbangerd` 1.2 (`-A on`, default) runs a small state
machine (`src/avbmode.c`). The Pi's TX line is also the CoCo's printer "ready" input (RS-232 status, bit 0
of `$FF22`, 0 = ready): a mark (idle) line reads BUSY, a held BREAK reads READY.

| Mode | Pi UART | TX / CoCo "ready" | Leaves when |
|---|---|---|---|
| AUTO (power-on) | 38400 | mark (busy) + a 100 µs READY pulse every 250 ms (`-W`) | a valid frame or short command → FAST; slow text → DETECT; ML hello → FAST |
| DETECT | 38400 | mark | ≤ 120 ms classifying: 600 or 9600 → BASIC; otherwise back |
| FAST | 38400 | mark, no pulses | 5 s without commands, or `0A` stop-all → AUTO; slow text → DETECT; ML hello → FAST |
| BASIC | 600 or 9600 | BREAK held (ready) | REV-16: the speed is **sticky** after the first good line or `BAUD n`: no idle timeout (`-I 0` default; `-I SEC` brings one back). `RESET` line, garbage at another speed (3+ bad bytes in one burst, or 2 bad bursts within 10 s with no good line between) → AUTO; ML hello → FAST. 1.4 USB adapters (lossy-break rules, `docs/SERIAL.md`): after the speed is lost (or an `-I` idle) AUTO listens at the old speed around each READY pulse, alternating with the other speed, for at most 15 s |
| COCOMP3 (1.3, `-Y`) | 9600 | BREAK held; replies bit-banged inverted on GPIO14 | BASIC 9600 line → BASIC; ML hello → FAST; framing errors (after 300 ms), 60 s idle (`-Y auto:SEC`) → AUTO. `-Y on`: home mode |
| MODEM (REV-17b) | the current BASIC baud, then `n` after `MODEM n` (300–115200 standard rates) | one READY pulse on entry, `OK` at the old speed, then (REV-17f) READY held again (BREAK on Pi TX) while in command mode when modem was entered from BASIC, so Disk BASIC `PRINT #-2,"AT+EXIT"` can leave; READY is lifted for each modem output (mark gap, bytes, drain) and not held while a call is online (mark idle, like a real modem). A bad `n` is `ERROR` at the old speed, no switch, stay in BASIC | Hang-up stays in command mode at the same speed (`ATH` / `ATZ` / `AT&F` / `NO CARRIER`) so the user can redial. `AT+EXIT` returns to previous BASIC at the entry baud. A `RESET` line or a BREAK hangs up and goes to AUTO 38400 (a lone BREAK is still the ML hello → FAST). No idle timeout |

**CoCoMp3 (1.3).** With `-Y auto` (default), a 9600-baud DY-SV5W frame burst in AUTO/FAST makes the Pi hold
BREAK at once and lock COCOMP3 at 9600. In BASIC 9600, a strictly valid `AA` frame does the same, and in BASIC 600
a byte ≥ `80` does. The `AA CMD LEN DATA SM` frames (and DFPlayer `7E FF 06 … EF` frames, `-k`) are handled by
`src/dy.c`, never by the 1.x parser. Details, polarity and the command table: `docs/COCOMP3.md`.

**Detecting BASIC.** The UART receives with `PARMRK|INPCK`, so breaks and framing errors arrive as
marked events. 600-baud characters look like 2 or more breaks per character at 38400, 9600-baud characters
like a short burst of framing errors and `80`/`F8`-type bytes. A burst of `80`/`F8`-family bytes after a
READY pulse also counts as 9600 (some 9600 characters give no errors at all; a USB adapter may deliver a
whole line as one batch of a dozen-plus clean bytes — there is no 4-byte cap; the window is 100 ms on USB,
10 ms on the GPIO UART). Unframed protocol 1.x shorts (`80`–`FF`, `01 n`) are not executed from AUTO; only
a `7E` frame, or shorts after the ML hello (in FAST), are honoured. The Pi changes its baud
rate (`tcsetattr`, input flushed) and re-asserts BREAK after every change (`TIOCSBRK`/`TIOCCBRK`).

**Text lines.** A line ends with CR or LF and holds printable characters only (max 96). Spaces are
ignored, case doesn't matter, and `:` `;` `,` separate commands. Each command becomes the protocol bytes
shown here and is executed exactly like a short command:

| Text | Bytes | Text | Bytes |
|---|---|---|---|
| `SONG n` / `M n` | `18 n 00` | `STOP` | `0A` |
| `LOOP n` / `L n` | `18 n 01` | `STOP SONG` | `19 00` |
| `SFX n` / `S n` | `01 n` | `STOP SFX` | `03 FF` |
| `VOL n` / `V n` (0-15) | `08 00 n*17` | `PAUSE` / `RESUME` | `0B` / `0C` |
| `BASIC MODE` | (hello, nothing) | `RESET` | back to AUTO |
| `BAUD n` / `BD n` (n = 600, 9600) | **REV-16** (nothing sent): the Pi switches its UART to n after this line, holds BREAK (READY) again and keeps n as the sticky speed; other n = not understood | | |
| `MODEM` `[n]` | **REV-17b** (nothing sent): enter Hayes telnet modem mode. Plain `MODEM` keeps the current baud; `MODEM n` replies `OK` at that speed then switches the UART to `n`. A bad `n` is `ERROR`, no switch. A BASIC line that starts with `AT` enters at the current speed. Not taken in AUTO/FAST (those bytes are protocol 1.x). See `docs/MODEM.md` | | |

1.3 adds arguments separated by commas. **A comma followed by a digit separates arguments; any other
comma still separates commands**, so every 1.2 line means what it meant (`S5,S6` = two commands, `S5,200` =
sfx 5 at volume 200). Volumes and pans are 0-255, outputs 0-8 or 255 (= FF, all), angles in degrees:

| Text | Bytes |
|---|---|
| `S n,vol` / `SFX n,vol` | `07 n vol` |
| `S n,vol,pan[,out]` | `0E n vol pan out` (out default 0) |
| `PAN v,pan` | `0D v pan` |
| `BAL out,l,r` / `OUTVOL out,l,r` | `0F out l r` |
| `OUT v,out` | `3A v out` |
| `ROUTE bus,out` | `3B bus out` (out 255 = all wired) |
| `ROUTE bus,o1,o2,...` | **1.4** `24 bus maskH maskL` (2-9 outputs; 255 sets `8000`, `BT` bit 5) |
| `SPK n,vol,spk[,out]` | `3C n vol spk out` (out default 8 = HDMI) |
| `ROOM n,vol,deg[,out]` | `3D n vol deg*256/360 out` (out default 8) |
| `SPKVOL out,spk,vol` | `3E out spk vol` |
| `ANGLE v,deg` | `3F v deg*256/360` |

The line that triggered detection loses its first character or so. If it does not parse, the Pi tries
the prefixes S M V L B R P O A and accepts the line if exactly one fits (at 600 it also checks the number
of low pulses of the lost character).

**Machine-code hello.** A single BREAK with no data around it (60 ms is long enough at every speed) in any mode puts the link in
FAST. `AVB_HELLO` (`coco/avbdrv1.asm`, `AVB_WAKE=1`) sends 60 ms of BREAK and waits 100 ms. A
machine-code program that doesn't send the hello works in AUTO and FAST, so after BASIC it needs a
`RESET` line or the hello (REV-16: BASIC no longer times out; after BASIC 9600 the program's 38400 frames
read as garbage drop BASIC within a few frames, after BASIC 600 they are invisible: a 38400 byte is shorter
than half a 600-baud bit). The MODEM mode (REV-17b) never negotiates 115200 itself (`MODEM 115200` is only a UART speed switch, not the `2C`/`2D` handshake): after a 115200 Protocol-1 session, BREAK returns AUTO at 38400, then `BASIC MODE` at 9600 or 600 and `MODEM n` as usual. A bit-banger terminal typically uses 300–9600; 19200+ is for a future ML terminal. For CoCoWar (and any CoCo 3 program that wants 115200): the Pi always starts at
38400 (`-b 38400`); 115200 is negotiated only from AUTO or FAST at 38400, and only when `AVB_LINK115200=1`
(already set on the live unit; no further Pi flag, and do not start the daemon at `-b 115200`). At startup
send the hello/wake first so sticky BASIC becomes FAST at 38400, then the `2C` request, switch the CoCo port
to 115200, and confirm with `2D` within 500 ms. 

**Replies and READY pulses.** A reply is sent only to a query. In AUTO or FAST it is sent at once. A reply
clears any BREAK first. In BASIC the only queries are the collision words `WHERE`, `HIT`, `HITTILE` and
`TILEAT` (frame `13`, below). The answer to the last question on a line goes out after the whole line has
been handled: the Pi releases BREAK (READY off, the line at mark), waits 20 ms, sends `FF` and then the
reply frame at the BASIC speed (600 or 9600, 8N1), waits until the bytes have left (a USB adapter
included), and then holds READY again. The `FF` gives a receiver whose line idled at space a clean stop
level before the `7E` start bit. The CoCo reads this with the `AVBRX` helper (`coco/basic/AVBRX.ASM`,
BASIC.md). avbdrv1 waits for a reply with the line low counting as a
start bit, so the Pi skips a READY pulse while input is pending or the RX pin (GPIO 15, `-g`; needs
`/dev/gpiomem` access, for example the `gpio` group) was active within the last 3 ms. Without the GPIO guard,
a query whose reply would arrive in the pulse window can fail in roughly 0.5% of the cases; CoCoWar sends
one VERSION query at start-up.

`-A off` restores the 1.1 link behaviour exactly (no pulses, no text, no cap `4000`, no CoCoMp3 mode); the
1.3 byte commands, `VERSION 01 03` and cap `8000` stay (the 1.4 build reports minor 4).

**Remaining unassigned space.** Short commands: `1E 1F 2B-2F 50-7D`.
Query/setup frames: `14-15 32-7F` (frame `1A` is JOY, `1B` is GRAB, `2F` is REMOTE, `30` is PRINTER, `31` is PIC). Videos use shorts `40-4F` and frames `0D-0F` and `13`; the 115200
link uses frames `2C 2D` (do not reuse them); HID KEY/MOUSE uses frame `2E` (CAPS3 `0020`); REMOTE uses frame `2F` (CAPS3 `0040`); Line Printer VII uses frame `30` (CAPS3 `0080`); GET/PUT pictures use frame `31` (CAPS3 `0100`); multi-route uses short `24` and frame `10`; bus placement uses short `25`
and frame `11`; positions use shorts `26` `27` and frame `12`. Sound banks use frame `32` (CAPS3 `0200`). FASTPRINT uses `0400` and minimaps use `0800`. PLAY uses `1000`. SOUND uses `2000`. The next free CAPS3 bit is `4000`.

## 1.4 graphics

With major 1 and minor at least 4, query frame 0D for the big-endian CAPS2 word.
Bit 0 enables sending video; bit 1 means the renderer is ready. Bit `0020` = the 115200 link
(`2C`/`2D`) can be negotiated; bit `0040` = multi-route (`24`, `3B bus FF`, frame `10`), always set
from this build on, also with `-v off`; bit `0080` = bus placement (`25`, frame `11`), always set from
the bus-placement build on; bit `0100` = positions (`26`, `27`, frame `12`), set from the Nov 19 2026
seek build on; bit `0200` = sprite questions (frame `13`), always set from the Nov 25 2026 collision build
on; bit `0400` = sprite paths and screen effects (`40 14` SPRPATH, `40 20` SPRSTOP, `41 len 83` PATHDEF,
`40 05` FADE, `40 0B` TINT), always set from the Nov 25 2026 path/fx build on (so a 1.4 Pi with all of them
reports `07C3`, or `07E3` with the 115200 link; the collision build `03C3`/`03E3`; older builds `01C3`/`01E3`); bit
`0800` = BASIC short words and sound (`08` bus 6, frames `14` BUSPAN and `15` SFXWAIT, BASIC `VOL bus,n`, `BUSPAN`,
`VOICEVOL`, `WAIT SFX`), always set from the Nov 25 2026 alias/sound build on (`0FC3` / `0FE3`); bit `1000` =
SAVE / LOAD (frames `16` `17` `18`, BASIC `SAVE` `LOAD`), always set from the Nov 26 2026 save/say build on;
bit `2000` = SAY (frame `19`, BASIC `SAY`), set when that Pi has a speech program (flite / espeak-ng):
**`1FC3`** / **`1FE3`** without speech, **`3FC3`** / **`3FE3`** with it; bit `4000` = sprite scale / rotation and GRAB (`41 03 84 n s`
SPRSCALE, s/16 size, 0 = 16; `41 03 85 n a` SPRROT, a/256 turn clockwise; BASIC `SCALE` / `ROTATE`; HIT / HITTILE / WHERE
flag 64 honour them; frame `1B` GRAB screenshots), always set from the Nov 26 2026 REV-7 build on; bit `8000` = USB gamepads (frame `1A`, BASIC `JOY`),
always set from the REV-7 build on (frame 1A answers `8000` while no pad is plugged in). A REV-7 Pi reports **`DFC3`** / **`DFE3`**
(**`FFC3`** / **`FFE3`** with speech). CAPS2 is now full; later features are in CAPS3 (frame `1E`, 2 bytes; no answer
from an older Pi = `0000`): bit `0001` = game folders and high scores (frames `1C` `1D`, BASIC `GAME` `HISCORE`), always set
from the REV-8 build on; bit `0002` = wall clock (frame `1F`, BASIC `DATE` / `TIME` / `CLOCK`), always set from the
clock build on; bit `0004` = file cabinet (frame `29`, BASIC `DIR` / `KILL` / `LOADS` / `SAVE 'NAME','text'`), always set from the 29 Nov 2026 file-cabinet build on; bit `0008` = Bluetooth pairing (frame `2A`, BASIC `PAIR`), always set from the 30 Nov 2026 PAIR build on; bit `0010` = named sound library (frame `2B`, BASIC `SFX 'NAME'` / `SOUNDS` / `WAIT SFX 'NAME'`), always set from the 30 Nov 2026 sfx-library build on; bit `0020` = keyboard and mouse (frame `2E`, BASIC `KEY` / `MOUSE`); bit `0040` = BLE remote buttons (frame `2F`, BASIC `REMOTE`); bit `0080` = Line Printer VII (frame `30`, BASIC `PRINTER` / `LP` / `PRINTER JOB`), always set from the 30 Nov 2026 printer build on; bit `0100` = GET/PUT pictures (frame `31`, VDATA `86`/`87`/`88`/`89`/`8B`/`8C`, VCMD `5A`/`5B`, BASIC `GET` / `PUT` / `PAINT` / `DRAW` / `PSET` / `PRESET` / `KILPIC` / `IMAGES` / `SPRITE n,x,y,'NAME'`), always set from the 30 Nov 2026 get/put build on. Frames `16` `17` `18` keep their layout (the per-name cap is now 4096 bytes; frame `16`/`17` offsets stay one byte).
CAPS2 bits only ever get added; test the bit you need, never compare the whole word. Bits 2-4 stay reserved for video. Queries 0E and 0F
return a 14-byte video status or a 7-byte sprite status (supply one sprite ID for 0F). 0F answers
`flags xH xL yH yL frame z` (flags b0 shown, b1 moving, b2 animating); before the collision build the
renderer never filled it in and it was all zeros.
Short 40 uses a subcommand length table; 41 uses a one-byte payload length.
The daemon consumes the entire command even with video disabled. See VIDEO_PLAN.md §5–6.

**Length change in the path/fx build:** `40 0B` (TINT) was a reserved sub with 0 argument bytes and now
takes 4 (`r g b a`). An older Pi would frame `40 0B` as 2 bytes and read `r g b a` as new commands, so
**send TINT only when CAPS2 bit `0400` is set**.

**Length change in the get/put build:** `40 5A` (PAINT) and `40 5B` (PRESET) were reserved subs with 0
argument bytes and now take 7 (`x y color border flag`) and 4 (`x y`). **Send them only when CAPS3 bit
`0100` is set**. `40 5C`-`5F` stay reserved at length 0. PUT/DRAW/GET/SPRPIC use new VDATA ids (`87`/`88`/`86`/`89`)
whose length is in the 41 length byte, so they do not change an old 40-sub table slot.

PATHDEF body: `83 id` then 1-63 points `xH xL yH yL` (signed words, world pixels), so len = 2 + 4×points.
Zero points deletes the path and stops sprites on it. SPRPATH `40 14 n id speed mode`: speed in 1/16 pixel per
tick (0 = 16), mode 0 once (stops on the last point), 1 loop (back to the first point), 2 ping-pong. SPRPOS,
MOVE with t > 0 and SPRSTOP `40 20 n` stop a path. FADE `40 05 kind t`: kind 0 in from black, 1 out to black,
2 in from white, 3 out to white, over t ticks (0 = at once); an out-fade holds until a fade in, MODE or VRESET.
TINT `40 0B r g b a` blends the whole screen towards r,g,b by a/255, before FADE; a = 0 is off. WHERE flags add
32 = on a path, and 2 (moving) is also set while on a path; `0F` SPRINFO flags add b3 = on a path.


## Experimental fast PRINT tunnel (frame 33, CAPS3 0400)

See [serial timing](SERIAL.md) for link details. Existing
2C/2D link negotiation is unchanged. All payloads here are inside normal 7E frames.

- Request `00`: explicitly open/reset the helper session; reply `00 00 01 60`
  (success, reserved, tunnel version 1, maximum line length 96).
- Request `01 seq text...`: submit one complete printable ASCII line, no CR/LF,
  zero to 96 bytes. Validate the whole line before dispatching any commands.
- Request `02 seq`: poll the cached result, including a pending WAIT.
- Submit/poll replies always contain 36 data bytes: `status seq query_cmd query_n`
  followed by 32 zero-padded query bytes. Last query wins, `query_n <= 32`.
- Status: 0 complete, 1 WAIT pending, 2 invalid line/request, 3 unsupported stream
  mode or commands after WAIT, 4 prior WAIT pending, 5 invalid/conflicting sequence,
  6 WAIT expired after 10 seconds.
- Identical last sequence and payload return the cached result without side effects.
  The same sequence with a changed payload returns 5. A new session probe clears
  this cache. This is a one-request cache, not a durable transaction log.
- No automatic client replay after a timeout: the operation might have executed.
  WAIT must be last on a compound line. BAUD hints leave the negotiated link alone.

The helper currently requires this feature before installing its output hook; it
does not transparently accelerate ordinary BASIC against an older daemon.

Frame 33 diagnostic subcommand `03` (no further bytes) returns the fixed raw frame
`7E 05 2C 00 01 C2 00 51 BB` without a baud change or session mutation. The opcode
is intentionally 2C to reproduce the ACK byte-for-byte; diagnostics must compare
the raw response.

Frame 33 subcommand `04` requests confirmed-high-speed UART exit: reply frame 33
with status byte 0 means accepted, 3 means unavailable. The ACK is sent at 115200;
after drain plus 2478 us guard the UART returns to 38400. Control clients cannot
change UART speed.

## Optional CoCo 3 text mirror (framed34)

AVBMIR3 waits 12 ms after the rate acknowledgement before sending the
115200 confirmation. With token `51` (hex), a valid MIRROR ON frame
as the first six bytes after confirmation selects checksummed frames only
until link exit or reset. Hiding the display keeps this protection active.
This prevents misclocked restart bytes from playing samples. Clients that need
compact audio commands should use a different nonzero token or send a normal
query before enabling the mirror.

Framed34
accepts00 enable (enable=0/1), or01 row plus32 raw VDG cells (row0-15).
Its reply is one status byte:0 enqueued,2 invalid,3 unsupported/unavailable
renderer,4 unavailable/full ring. Enable verifies internal renderer query7
magic4D31. Existing short opcode34 and LINKRATE2C/2D are unchanged. Mirror
commands do not consume or replace the frame33 cached result/sequence.

Mirror latency revision: framed34 also accepts `02 offset-hi offset-lo data`,
1–128 data bytes, offset+count<=512. Invalid/empty/oversized spans return status2.
Shared-ring41 sub90 carries the span verbatim; renderer kind7 capability is4D32.
Legacy fixed-row updates remain accepted. No frame33 result/sequence changes.

Mirror scroll/batch revision: framed34 payload `03 scroll [hi lo count data]...`,
2–240 bytes. Scroll0–15 rows upward, fill new cells0x60; each patch count1–128,
offset+count<=512. Zero-scroll empty batches are invalid. All records validated
before enqueue or mutation; one ACK per transaction, no automatic replay on
lost ACK. Renderer kind7 magic4D33. Legacy row/span formats remain supported.

### Experimental CoCo1/2 fast-PRINT rate control

Frame33 subcommands05/06/07 add a separate57600 handshake and legacy exit.
See [guarded Fast BASIC](FAST_BASIC12.md) for clock switching. Existing2C/2D and115200 packets are unchanged. These operations are
physical-UART-only and require the new daemon; unsupported peers reject them.
