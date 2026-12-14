# AV_Banger 1.3: numbered outputs, pan, speakers and HDMI 7.1

AV_Banger 1.3 can play through more than one sound device at once: the Pi's normal output, up to
four USB DACs and (if you switch it on) HDMI with up to 8 channels (7.1). Every sound effect can be
panned, sent to one output or to all of them, put on a single speaker (for example only the
subwoofer, or only the rear-left speaker) or placed at an angle around the room. Whole buses
(stream, songs, live MIDI, chip music, live chips) can be moved to another output.

With no extra hardware nothing changes. Output 0 is the `-D` device, exactly as in 1.2, and every
1.2 byte and BASIC line does what it did before. The default CoCo driver is byte-for-byte the same.

## Output numbers

| Output | What | Channels |
|---|---|---|
| 0 | the `-D` device (default `plughw:0`, the Pi 3 headphone jack) | 2, always there |
| 1-4 | USB DACs, one per USB socket on the Pi (see the socket map) | 1-8, whatever the DAC has |
| 5 | Bluetooth headset/speaker, only with `-a` (music only, see `docs/BLUETOOTH.md`) | 2 |
| 6-7 | spare (always absent today) | - |
| 8 | HDMI, only with `-H` | 2, 6 or 8 (LPCM) |
| FF | "all outputs that are present" (play commands, `3A`, and 1.4 `3B`), except Bluetooth | |

`0C OUTPUTS` (a query frame) tells you what is there right now: 9 bytes, the channel count of
outputs 0-8, 0 = absent. From BASIC there is no reply channel, so just send; a sound for a missing
output is dropped silently.

## Bluetooth (output 5)

Off unless the daemon is started with `-a AA:BB:CC:DD:EE:FF` (a paired headset or speaker, through
BlueALSA, SBC only). It is meant for music: Bluetooth plays 150-300 ms late, plus about 125 ms of
AV_Banger buffering. "All outputs" (FF) leaves it out, so sound effects never land there by
accident; route music buses to it by number (`3B 02 05`, BASIC `ROUTE 2,BT`). A headset that is off or
drops out makes output 5 absent; the daemon retries every 3 s (10 s after a minute) on its own thread and the route comes
back with it. Setup (mini-UART overlay, `core_freq=250`, systemd core pinning, pairing), sound quality,
CPU and Wi-Fi notes: `docs/BLUETOOTH.md`.

## Wiring

* **USB DAC:** plug it into a USB socket on the Pi, then plug speakers or an amplifier into the DAC.
  Any USB Audio Class device works (no drivers, nothing to install): cheap USB "sound card" sticks,
  USB headsets, DACs, and multichannel USB boxes (5.1 / 7.1 USB sound cards, audio interfaces).
  A small hub on a socket is fine: the first sound card behind it becomes that socket's output.
* **HDMI:** HDMI cable from the Pi to an AV receiver (or a TV, for stereo). Speakers on the receiver.
* The Pi's own jack stays output 0. You can also point `-D` at a USB DAC if you prefer; then do
  not map that socket to another output (it would be busy; the daemon logs it once and moves on).

## USB socket map (Pi 3 Model B / B+)

On a Pi 3 the four USB-A sockets sit behind one internal hub chip (SMSC LAN9514 on the 3 B). Port
1 of that hub is the Ethernet chip, so the sockets are hub ports 2-5. Linux names them by path:

| Output | Linux port path (default `-U`) |
|---|---|
| 1 | `1-1.2` |
| 2 | `1-1.3` |
| 3 | `1-1.4` |
| 4 | `1-1.5` |

This was read on the test Pi 3 (kernel 6.18): `/sys/bus/usb/devices/1-1` is the hub, `1-1.1` is the
Ethernet adapter (smsc95xx), and the remaining ports are 2-5. The path is fixed by the socket,
so a DAC always gets the same output number no matter which order things are plugged in.

**Which physical socket is which** has not been checked on the board yet. To find out (once):

1. Watch the log: `journalctl -u cocomixer -f` (`-u avbanger` once the unit is switched, `docs/RENAME.md`)
2. Plug a USB DAC into one socket. Within a second the log says, for example,
   `usb audio: card 1 on port 1-1.3 -> output 2`. Write "2" on that socket with a marker.
3. Repeat for the other sockets.

Without a DAC, a USB stick shows the same thing: `ls /sys/bus/usb/devices/` before and after, the new
`1-1.N` entry is the socket. (`lsusb -t` shows it as `Port N` under the hub.)

**Changing the map:** `-U` takes the port paths for outputs 1, 2, 3, 4 in order, comma separated;
leave a place empty to skip an output. `-U off` turns USB outputs off.

```
-U 1-1.4,1-1.5,1-1.2,1-1.3     # different order
-U 1-1.3,,,                    # only one USB output (socket 1-1.3 = output 1)
-U off                         # no USB outputs
```

Other Pis have other paths (a Pi 4's USB 2 sockets are `1-1.1`-`1-1.4`, its blue USB 3 sockets are
on bus 2, e.g. `2-1`, `2-2`). The log line in step 2 gives the path for any board: a DAC on a port
that is not in the map is logged as `(not mapped to an output; see -U)`.

**Pi 3A+ (one USB socket).** The 3A+ has no internal hub: its single socket is the SoC's own port,
path `1-1`, so none of the default paths match. One DAC plugged straight in: `-U 1-1`. For more DACs use
a hub (a powered one is best); the DACs then sit at `1-1.N` (N = the hub's port), e.g.
`-U 1-1.1,1-1.2,1-1.3,1-1.4`. Hubs number their ports differently, so read the real paths from the log
line in step 2 and write the map from that. The 3A+ also has 512 MB RAM (test CPU and memory with your
DACs) and no Ethernet.

## Hot-plug

* The daemon looks at `/sys/class/sound` every 0.5 s (no udev rules, no new packages). A DAC that
  appears on a mapped socket is opened within about 1 s; one that disappears is closed within
  about 0.5 s (or at once, if a write fails first).
* Outputs are opened at 44.1 kHz, 16-bit, through ALSA `plughw`, so a DAC that only does 48 kHz is
  resampled by ALSA.
* While an output is absent, sounds sent to it are dropped silently: voices still run (and still
  post their VOICE_END events) and buses keep their position; you just don't hear them. Routes are
  remembered, so a re-plugged DAC plays its bus again straight away.
* A device that will not open (busy, broken) is logged once and retried every 5 s.

## Multichannel USB

The daemon asks the card how many channels it has (`hw:N`, up to 8) and opens that many. Which
channel is which speaker comes from the card's ALSA channel map; if a card has none, the ALSA
standard order is assumed (5.1 = FL FR RL RR FC LFE, 7.1 = FL FR RL RR FC LFE SL SR). The log shows
the result, e.g. `output 3: USB port 1-1.4 card 2, 6 ch at 44100 Hz [FL=0 FR=1 LFE=5 FC=4 RL=2 RR=3]`.
Speaker commands then hit the right channel on every device. Cards with more than 8 channels use
the first 8.

## HDMI 7.1

HDMI is output 8 and is **off** unless you start the daemon with `-H`:

| `-H` | Meaning |
|---|---|
| `off` (default) | no HDMI output |
| `on` or `8` | 7.1 (8 channels) |
| `6` | 5.1 |
| `2` | stereo |
| `8:PCM` | another ALSA device (probed for its channels, opened through `plug:`) |

The default device is `hdmi:CARD=vc4hdmi,DEV=0` (the Pi 3's HDMI under the KMS driver), opened as
`plug:'hdmi:CARD=vc4hdmi,DEV=0'`. If the receiver offers fewer channels than asked for, the daemon
uses what it offers; if it can't open at all (no HDMI cable, receiver off), output 8 stays absent
and the daemon tries again every 3 s, so switching the receiver on later works.

Only plain multichannel LPCM is sent. Nothing is encoded (no Dolby, no DTS); see "Why no Atmos".

### Pi setup

1. `/boot/firmware/config.txt` already has `dtoverlay=vc4-kms-v3d` on the test Pi (needed: it
   gives the `vc4hdmi` sound card). Leave `hdmi_drive` / `hdmi_force_edid_audio` alone; the KMS driver
   ignores them. If the Pi boots before the receiver is on, add `vc4.force_hotplug=1` to
   `/boot/firmware/cmdline.txt` (one line), or just power the receiver first.
2. Connect the receiver and switch it on, then check that the Pi sees it: `amixer -c vc4hdmi contents`
   lists an `HDMI Jack` control (should be `on`) and an `ELD` control (the receiver's audio
   capabilities; all zeros means no audio sink). With nothing connected, the test Pi shows the jack
   off and an empty ELD, and only stereo is offered.
3. Start the daemon with `-H on` (add it to `ExecStart` in the service). The log shows
   `output 8: HDMI plug:'hdmi:CARD=vc4hdmi,DEV=0', 8 ch at 44100 Hz [FL=0 FR=1 LFE=2 FC=3 RL=4 RR=5 RLC=6 RRC=7]`.
4. `avbctl outputs` (or the `0C` query) shows `output 8: 8 channels`.

### Receiver

* Pick the Pi's HDMI input. The front display should say something like **PCM 7.1**,
  **Multi Ch In** or **MULTI CH PCM**.
* Use a mode that plays each channel on its own speaker: **Direct**, **Pure Direct**, **Straight**
  or **Multi Ch In / Multichannel**. Avoid upmixing or "All Channel Stereo" modes, which smear the
  channels around. Do not use a **Dolby Surround / Neural:X / DTS Virtual** upmixer either.
* Set the speaker configuration in the receiver (7.1 or 5.1, sub on) and run its level calibration
  if it has one. If the receiver has no back speakers, it folds RLC/RRC into the surrounds.

### Speaker numbers and HDMI channel order

AV_Banger speaker numbers follow the HDMI (CEA-861) slot order that the Pi sends for 7.1
(speaker allocation 0x13):

| Speaker | Name | HDMI slot | BASIC/protocol name |
|---|---|---|---|
| 0 | front left | 0 | FL |
| 1 | front right | 1 | FR |
| 2 | subwoofer (LFE) | 2 | LFE |
| 3 | centre | 3 | FC |
| 4 | surround left (side) | 4 | RL |
| 5 | surround right (side) | 5 | RR |
| 6 | back left | 6 | RLC |
| 7 | back right | 7 | RRC |

How this was verified: the Linux HDMI codec driver (`sound/soc/codecs/hdmi-codec.c`,
`hdmi_codec_8ch_chmaps`) lists channel allocation 0x13 (7.1) as FL FR LFE FC RL RR RLC RRC, and that
is what `vc4hdmi` reports through ALSA's channel map. The daemon does not trust a fixed order: when
it opens HDMI it reads the channel map (`snd_pcm_get_chmap`) and puts each speaker on whatever slot
the driver says, and it logs the map. Only if no map is available does it fall back to the slot order
above (correct for HDMI). On the test Pi with nothing plugged in the map currently offers only FL,FR
(the receiver's EDID decides which allocations exist), so **the 7.1 map has to be confirmed with the
receiver connected** (step 3 above shows it).

For 5.1 (`-H 6`) the Pi uses allocation 0x0B (FL FR LFE FC RL RR); speakers 6 and 7 are then
missing. A speaker command for a speaker the output doesn't have uses the nearest one: back left/right
play on surround left/right (and the other way round); anything else that is missing (and every
speaker on a stereo output) folds onto the front pair: left-side speakers left, right-side right,
centre and sub in the middle. Room pan only uses the speakers that exist.

## Pan, speakers and room position

* **Pan** (`0D`, `0E`, BASIC `PAN` and `S n,vol,pan`): 00 = left, 80 = centre, FF = right, equal
  power, so the sound stays equally loud as it moves (centre plays at the normal level on both sides;
  hard left plays 3 dB louder on the left only). Pan 80 keeps a stereo sample's own stereo, exactly as
  1.2 played it; any other pan uses its mono sum (L+R)/2.
  On a multichannel output, pan uses the front left and front right speakers.
* **Bus balance** (`14`, BASIC `BUSPAN`/`BP`): a balance knob per bus (1 music, 2 songs, 3 live MIDI, 4 chip tunes,
  5 live chips, 6 sound effects; 0 = all): 00 left, 80 centre (the default), FF right; the far side gets quieter
  (linear), the near side stays at full, and a stereo source keeps its own left/right (no fold-down). It is applied
  before the bus is routed, so it is on every output the bus plays on. Test: `tools/test_song_pan.py`, `tools/test_mixer.py`.
* **One speaker** (`3C`, BASIC `SPK`): the sound (mono) goes to that speaker only. Two `SPK`
  commands play two sounds on two speakers at once, e.g. one on the sub and one on the rear-left.
  On a stereo output a left speaker plays on the left, a right speaker on the right, and centre/sub
  in the middle.
* **Room position** (`3D`, `3F`, BASIC `ROOM` and `ANGLE`): an angle clockwise from the front. The
  protocol uses one byte (00 front, 40 right, 80 back, C0 left); BASIC uses degrees (0, 90, 180,
  270). The sound pans between the two speakers nearest that angle (equal power). Speaker angles used: centre 0°,
  front right 30°, front left 330°, surround right 90° and left 270° (110° / 250° on 5.1, where they
  are the rear pair), back right 150° and back left 210°. The sub is never used by room pan. On a stereo
  output the angle becomes a pan (`sin(angle)`: front and back are centre).
* **Output volume** (`0F`, BASIC `BAL`/`OUTVOL`): left and right level of one output, 0-255 (FF = full).
  On a multichannel output the left value sets all left-side speakers (FL, RL, RLC), the right value
  all right-side speakers (FR, RR, RRC), and centre and sub get the average of the two.
* **Speaker volume** (`3E`, BASIC `SPKVOL`): level of one speaker on one output, 0-255; e.g. turn
  the sub down without touching the receiver. Both multiply with the master volume.

## Routing

* `3A v out` / BASIC `OUT v,o`: move a playing voice to another output (FF = all present outputs).
  It keeps its pan or position.
* `3B bus out` / BASIC `ROUTE bus,o`: send a whole bus to one output. Buses as in `08`:
  1 stream, 2 MIDI songs, 3 live MIDI, 4 chip music, 5 live chips; 0 = all five.
  CoCoMp3 tracks (1.3, `docs/COCOMP3.md`) play on bus 1 too, so `ROUTE 1,o` (sent earlier from BASIC or
  with `avbctl`; routes stay set) also moves them, for example to Bluetooth output 5.
  On a multichannel output a bus plays on front left / front right unless it is placed (1.4, below).
  1.4: `3B bus FF` = every wired output that is present (outputs plugged in later join; Bluetooth not).
* **1.4 multi-route** `24 bus maskH maskL` / BASIC `ROUTE bus,o1,o2,...`: send a bus to a SET of
  outputs. Bit n of the 16-bit mask = output n (0-8); bit 15 (`8000`) = all wired outputs, as `FF`;
  bits 9-14 are ignored and a mask with no output is ignored. Bluetooth only plays when bit 5 is set
  (`ROUTE 2,255,BT` = `24 02 80 20`). Examples: jack + HDMI `24 02 01 01` (`ROUTE 2,0,8`); plus USB 1
  `24 02 01 03` (`ROUTE 2,0,8,1`). Bus 0 = all five buses. Check `0D CAPS2` bit `0040` first: a Pi
  without it skips the command. Query frame `10 ROUTES` returns 10 bytes, the masks of buses 1-5
  (`00 01` = output 0 only, the default); `avbctl routes` prints them, `avbctl route 2 0 8 1` sets
  one. `3B` sets a single output and replaces the set; `3B` readers of the route (the 1.3 view) see
  the lowest output in the set.
  The bus is rendered once per block and added to each output in its set, so the outputs stay
  sample-aligned (except Bluetooth, 150-300 ms later plus buffering: keep sound effects off it). Cost:
  one extra add per extra output per bus. Measured on the Pi 3 (mixer only, stream + live MIDI + live
  chips): 5.2% of one core with every bus on output 0, 5.4% with every bus on 0 + HDMI, 5.6% on 0 + USB 1
  + HDMI, 5.7% on 0 + two USB DACs + HDMI, so about 0.1-0.25% per extra output. The output's own limiter
  and ALSA writes it has anyway once it is present. The default (every bus on output 0 only) gives
  bit-identical output (`tools/test_mixer.py` compares with the 1.2 mixer).
* **1.4 bus placement** `25 bus mode pos` (CAPS2 `0080`) / BASIC `BUSROOM`, `BUSSPK`, `BUSFILL`,
  `BUSFRONT`: where a whole bus (songs, chip music, the stream, ...) plays on a surround output. See
  "Music around the room" below.
* `01`, `02`, `07` and `80`-`FF` always start their voice on output 0, centre. `02` also resets a
  re-used voice to output 0, so 1.2 programs are not affected by a 1.3 program that ran before.
* Mono mode (`26 MONO`) applies to output 0 only; master volume and ducking apply everywhere.
  The limiter works separately on each output.

## Music around the room (1.4 bus placement)

Sound effects can be put anywhere with `ROOM`/`SPK`; 1.4 does the same for whole buses, so songs,
chip music, the MP3/OGG/FLAC stream, live MIDI or live chips can play behind you, on one speaker, or on
every speaker. One command, `25 bus mode pos` (bus 1 stream, 2 MIDI songs, 3 live MIDI, 4 chip
music, 5 live chips, 0 = all five):

| mode | pos | BASIC | what you hear on a 5.1 / 7.1 output |
|---|---|---|---|
| 0 front | ignored (send 0) | `BUSFRONT bus` | L on front left, R on front right: the default, and the reset |
| 1 room | angle 00-FF (00 front, 40 right, 80 back, C0 left) | `BUSROOM bus,deg` | the stereo pair turned to that angle: L and R sit 30° either side of it, each panned between its two nearest speakers (equal power). Left stays on the listener's left (behind = L on back left, R on back right) |
| 2 speaker | 0-7 (as `3C`) | `BUSSPK bus,spk` | (L+R)/2 on that one speaker, e.g. the sub only |
| 3 speakers | mask, bit n = speaker n | `BUSSPK bus,s1,s2,...` / `BUSFILL bus[,1]` | a set of speakers. Speakers on both sides: left-side speakers (FL, SL, BL) get L, right-side (FR, SR, BR) get R, centre and sub (L+R)/2. Speakers on ONE side only: the stereo runs front to back instead, L on the front-most, R on the rear-most, (L+R)/2 on one in between (SR+BR: L on SR, R on BR; FR+SR+BR: L FR, both SR, R BR); a single side speaker, centre and sub get (L+R)/2, so no channel is ever lost. `FB` = every speaker but the sub ("surround fill", `BUSFILL bus`), `FF` = with the sub (`BUSFILL bus,1`), `C0` = back pair, `30` = side pair. One bit = mode 2 |

Examples (songs = bus 2):

| | BASIC | bytes |
|---|---|---|
| songs from behind | `BUSROOM 2,180` | `25 02 01 80` |
| songs from the right | `BUSROOM 2,90` | `25 02 01 40` |
| songs on every speaker (no sub) | `BUSFILL 2` | `25 02 03 FB` |
| ... with the sub too | `BUSFILL 2,1` | `25 02 03 FF` |
| songs on the sub only | `BUSSPK 2,2` | `25 02 02 02` |
| songs on the back pair only | `BUSSPK 2,6,7` | `25 02 03 C0` |
| songs on the right side (stereo front-to-back) | `BUSSPK 2,5,7` | `25 02 03 A0` |
| chip music on the centre speaker | `BUSSPK 4,3` | `25 04 02 03` |
| everything back to normal | `BUSFRONT 0` | `25 00 00 00` |

* Placement belongs to the bus, not the output: it applies on every output the bus is routed to
  (`ROUTE`). Route first, then place, in any order; both stay until the Pi restarts or you change them.
* A one-side set the output reduces to one speaker (SR+BR on 5.1 = SR twice) plays (L+R)/2 there.
* Missing speakers are handled as for sound effects: on 5.1, back left/right use the surrounds (and
  the other way round), room angles use only the speakers there are, and a speaker the output lacks
  folds onto the front pair (left side left, right side right, centre and sub both).
* **Stereo outputs** (the 3.5 mm jack, a stereo DAC, a stereo TV over HDMI): room angle becomes a
  balance that keeps the stereo image: front (0°) and back (180°) are plain stereo, 90° puts both
  channels on the right, 270° both on the left, in between the image is squeezed towards that side.
  A speaker set with both sides (e.g. `BUSFILL`) is plain stereo; one side only, or one speaker,
  folds to that side (centre/sub = both). So `ROUTE 2,0,8:BUSROOM 2,180` gives songs behind you on
  the receiver and normal stereo on the jack. A mono output always gets (L+R)/2.
* Loudness: each speaker in a fill gets the full channel, so `BUSFILL` is louder than front-only
  (the output limiter catches peaks); lower the bus with `08 bus vol` if needed. Room positions keep
  each channel's power constant as it moves.
* Query frame `11 PLACES` returns 10 bytes, mode and pos of buses 1-5 (`00 00` = front); `avbctl
  places` prints them; `avbctl busroom 2 0x80`, `busspk 2 2`, `busspk 2 6 7`, `busfill 2 [sub]`,
  `busfront 0` set them. Bad values (mode > 3, speaker > 7, empty set, bus > 5) are ignored. A Pi
  without CAPS2 bit `0080` skips the four bytes.
* Cost: a bus that is not placed (or whose placement is the plain front pair on that output, e.g.
  room 0 on 7.1, or room 180 on a stereo output) takes exactly the old path, bit for bit. A placed bus
  is one multiply-add per speaker it reaches per sample. Measured with `rev-tools/place_bench.py`
  (mixer only, stream + live MIDI + live chips on output 0 + HDMI 7.1) on the x86-64 dev box: 0.39%
  of a core unplaced; one bus placed (behind, at 45°, sub only, or fill): no measurable change
  (0.35-0.36%, within noise); every bus at 45° (four speakers each): 0.43%, 0.48% while ducked. The
  multi-route bench gives 0.41% on the box against 5.4% measured on the Pi 3, so expect roughly
  +0.5-1% of one Pi 3 core in the worst case and nothing measurable for one placed bus (estimated, not
  measured on the Pi).
* Needs a 5.1/7.1 output to hear: HDMI into an AV receiver (the test monitor only offers 2 channels,
  so on it placement falls back to the stereo rules above) or a 5.1/7.1 USB box.

## Multichannel music: FLAC, AAC, 5.1 and 7.1 files (1.4, branch `feature/flac-multichannel`)

The music stream (bus 1: numbered tracks, `music_play_file`, CoCoMp3 card files) plays these files:

| Format | Channels | Bits | Decoder | Notes |
|---|---|---|---|---|
| MP3 | 1-2 | - | minimp3 | unchanged |
| WAV (PCM, `WAVE_FORMAT_EXTENSIBLE` too) | 1-8 | 8, 16, 24 | `src/wav.c` | the channel mask (`dwChannelMask`) says where each channel goes; a missing or odd mask = the default layout below. 24-bit is new (top 16 bits are used) |
| FLAC | 1-8 | 8-24 (any rate) | dr_flac (`src/vendor/dr_flac.h`, public domain / MIT-0) | streamed from the file, never loaded whole; seeks (CoCoMp3 resume) are exact |
| Ogg Vorbis | 1-8 (more: downmixed to stereo by stb_vorbis as before) | - | stb_vorbis | Vorbis channel order (FL C FR ...) is read as such |
| AAC (`.m4a`/`.mp4`/`.m4b`, raw ADTS `.aac`) | 1-8 | - (AAC-LC, HE-AAC/SBR, HE-AACv2/PS; 8-96 kHz) | FAAD2 2.11.4 (`src/vendor/faad2`, GPL-2.0+) + `src/aac.c` (MP4/ADTS reader) | each channel's speaker comes from the decoder (AAC order C L R ... is read as such); gapless .m4a; see "AAC" below |

Track lookup for track t: `%03u.mp3`, `%05u.mp3`, `%03u.wav`, `%05u.wav`, `%03u.ogg`, `%05u.ogg`,
`%03u.flac`, `%05u.flac`, `%03u.m4a`, `%05u.m4a`, `%03u.aac`, `%05u.aac` (the first that exists wins, so
an old `004.mp3` still beats a new `004.m4a`); by path the extension decides (`.flac`; `.m4a` `.mp4`
`.m4b` `.aac` = AAC), otherwise the file is sniffed (`RIFF`, `OggS`, `fLaC`, `....ftyp` = MP4, an ADTS
header `FFF` with layer 0 = AAC, else MP3). The CoCoMp3 card lists `.m4a` and `.aac` too (not `.mp4`,
which is usually video). Every rate is resampled to the mixer rate as before (linear).

**Mono and stereo files are untouched**: they take exactly the old path (stereo ring, same resampler,
same mixing, bus placement and routes as before), bit for bit (`tools/test_multichannel.py` compares
WAV/OGG/MP3 output with 92563c5). A stereo FLAC plays bit-identical to the same WAV.

**3-8 channel files** keep their channels through the ring and the mixer puts each one on its speaker.
Default layouts (WAV/FLAC order): 3 = FL FR FC, 4 = FL FR BL BR, 5 = + FC, 6 (5.1) = FL FR FC LFE BL BR,
7 (6.1) = FL FR FC LFE BC SL SR, 8 (7.1) = FL FR FC LFE BL BR SL SR.

| Output | What each channel does |
|---|---|
| 7.1 (HDMI) | one to one: FL FR FC LFE, SL/SR on the side pair, BL/BR on the back pair. A 5.1 file's surrounds (BL/BR, ITU 110°) go on the side pair (90°) and the back pair stays silent; a 6.1 back centre goes on both backs at -3 dB |
| 5.1 (USB) | FL FR FC LFE one to one; side and back of a 7.1 file are folded onto the surrounds at -3 dB each (SL+BL -> surround left) |
| stereo (jack, stereo DAC/TV, Bluetooth) | ITU-style downmix: L = FL + 0.707 FC + 0.707 SL + 0.707 BL + 0.316 LFE (+0.5 BC), R likewise. If a row adds up to more than +3 dB the whole matrix is scaled down to +3 dB (a 5.1 file: x0.52, about -5.7 dB; 7.1: x0.41); the output's peak limiter catches the rest |
| mono | (L+R)/2 of that stereo downmix |
| anything else | a channel whose speaker is missing goes where a 5.1/stereo output would put it (centre -> FL+FR at -3 dB, LFE -> FL+FR at -10 dB, surrounds -> the surround pair or the front pair at -3 dB) |

* The whole stream still follows its bus: `ROUTE 1,...` picks the outputs (the jack gets the
  downmix while HDMI plays 7.1), the bus volume (`08 01 vol`) and ducking (`09`) apply to every channel.
* **Bus placement does not apply** to a 3-8 channel file: it already says where each channel goes.
  `BUSROOM 1,...` etc. stay set and apply again when the next stereo track starts.
* Sound effects (`sfx/NNN.wav`) loaded from a 3-8 channel WAV are stored as the same stereo downmix.
* **AAC** (`src/aac.c`): an `.m4a`/`.mp4` is read through its sample table (first AAC audio track;
  `moov` before or after `mdat`; QuickTime `wave` boxes ok). Fragmented MP4 (`moof`), ALAC or MP3 inside
  MP4 and encrypted tracks are refused with a log line (`music: bad aac FILE (reason)`). Raw ADTS
  `.aac` is indexed by a header scan when it opens (an ID3v2 tag in front is skipped; damaged bytes
  are skipped to the next good header). Gapless: the encoder priming in the edit list (`elst`) or the
  iTunes `iTunSMPB` tag is removed and the padding at the end is cut, so a looped `.m4a` joins
  sample-exact with no gap (ffmpeg's default 1/1000 s movie timescale makes the end exact to 1 ms;
  `-movie_timescale 48000` or iTunes/fdkaac files are exact). HE-AAC's SBR delay (961 samples) is
  removed too. ADTS has no such data: it starts aligned (FAAD2 drops the usual 1024-sample priming) but
  a loop keeps the last frame's padding (up to ~23 ms of silence at 44.1 kHz) and HE-AAC ADTS starts
  ~68 ms late, so use `.m4a` for loops. Seeks (CoCoMp3 resume, start positions) are sample-accurate for
  both: the decoder restarts one frame early and drops the overlap. Mono plays as L = R (as mono FLAC);
  a mono HE-AACv2 file comes out as stereo (parametric stereo).
  Built with `make AAC=0` the decoder is left out: AAC files are skipped with
  `music: bad aac FILE (AAC support not built in (make AAC=0))`, everything else is unchanged.
* `avbctl`/the log: `music: playing track 3 (flac, 8 ch)`, `music: playing track 4 (aac, 6 ch)`. Nothing new on the wire: no command or caps
  bit changed (a CoCo cannot tell, and does not need to, whether a track is stereo or 7.1).
* Cost (x86-64 dev box, `tools/mixtest/mcbench.c`, mixer at 44.1 kHz, stream on the jack + HDMI 7.1,
  noise-like 7.1 48 kHz 24-bit test content, 7.9 Mbit/s FLAC): decode + resample 0.37% of one core
  for FLAC, 0.60% for 7.1 Ogg, 0.08% for 7.1 WAV (stereo MP3 0.11%, stereo WAV 0.02%); mixing the 8
  channels onto both outputs 0.50% (a stereo stream: 0.27-0.29%). The multi-route bench ran 13x slower
  on the Pi 3 than on this box, so a 7.1 FLAC should cost roughly 5% (decode) + 3% (extra mixing) of
  one Pi 3 core, about 7-8% in all over a stereo MP3, and 7.1 Ogg about 10%. **Estimated, not measured
  on the Pi.**
* AAC cost (same box and bench, FAAD2 at -O3, music-like noise + tones, 60 s, mixer 44.1 kHz): stereo
  AAC-LC 256k 44.1 kHz 0.21% of one core to decode (128k: 0.16%; HE-AAC 64k 0.20%, HE-AACv2 48k
  0.19%), stereo MP3 0.09%; 7.1 AAC-LC 768k 48 kHz 0.70% (7.1 FLAC 0.33%, 7.1
  Ogg 0.55%). FAAD2 is float code (MDCT, SBR filterbanks), which the Pi 3's A53 runs relatively slower
  than the mixer, so scaled by 13-20x: stereo AAC about 3-4% of one Pi 3 core to decode (2-3% more
  than MP3), 7.1 AAC about 9-14% to decode plus the same ~3% extra mixing as 7.1 FLAC. Decoding runs
  in the music thread, not the audio thread. **Estimated, not measured on the Pi.**
* SD card / streaming: 7.1 48 kHz 24-bit FLAC is typically 4-8 Mbit/s (0.5-1 MB/s; PCM would be 9.2
  Mbit/s), far below what the Pi's SD card reads, but the ring still holds only 32768 frames (0.74 s
  at 44.1 kHz, the same time for 2 or 8 channels; 512 KB now), so an SD stall longer than that
  starves (the stats line shows `starves`). Keep big multichannel files on `/sbdata` (local SD), not
  on a network mount; the decoder reads in 4-8 KB pieces as it goes. There is no network streaming.

## Limits, CPU and latency

* **How many:** up to 4 USB outputs plus HDMI, all at the same time. 3-4 USB DACs is the practical
  limit on a Pi 3: all four sockets and the Ethernet share one USB 2.0 link, and the Pi 3's USB
  controller handles isochronous audio with a lot of interrupts. Stereo DACs only need ~180 kB/s each,
  so bandwidth is not the problem; interrupt load is. Test with the DACs you actually have.
* **CPU:** everything is rendered once per 10 ms block by the audio thread; each extra output adds
  one pass over the voices that play on it, a limiter pass and a small writer thread. Measured on the
  x86-64 dev box with 16 looped voices playing everywhere: 1.7 % of a core for output 0 alone,
  3.2 % with 4 USB outputs, 3.7 % with 4 USB + HDMI 7.1 (test sinks, so no USB driver work). A Pi 3
  core is roughly 6-10 times slower, so expect something like 15-35 % of one core in the worst case,
  plus the USB driver. **Check `top` on the Pi with real DACs.**
* **Latency:** output 0 is unchanged (10 ms periods, 4 periods). Outputs 1-8 get a ring buffer of
  at least 2.5 periods, or the negotiated ALSA FIFO size when larger (bounded to half
  the ring). A typical four-period FIFO therefore gets four periods of ring headroom.
  This rides through whole-FIFO refill bursts; exact latency depends on the device.
* **Clocks:** every device has its own crystal. The daemon keeps each output's ring at the level it
  started with (within a quarter period) by dropping or repeating a single frame now and then: about
  4 per second for a 100 ppm difference, at most one every 20 ms (enough for 1100 ppm); inaudible.
  Writer threads ask for real-time priority just below the audio thread. It also means two outputs are not sample-locked: don't use two stereo DACs
  as one 4-channel device; use a multichannel USB box or HDMI for that.
* The stats line (`-S`) shows `outs_under` (ring and ALSA underruns) and `outs_fix` (drift corrections).

## Why there is no Dolby Atmos

Atmos needs Dolby's own encoder (Dolby TrueHD or Dolby Digital Plus with Atmos metadata). Dolby
licenses it; there is no free (GPL-compatible) encoder, and AV_Banger only uses GPL-2.0-or-later
or more permissive code. Atmos speakers in the ceiling are fed by the receiver from that encoded
metadata; plain multichannel PCM over HDMI has no height channels. So AV_Banger sends plain LPCM, at most 8
channels (7.1), which every multichannel receiver plays without any decoding, and room pan places
sounds around the listener on that horizontal ring. No DTS or Dolby Digital either, for the same
reason.

## Testing without hardware

`tools/test_outputs.py` runs a private daemon with a fake `/sys/class/sound` tree
(`COCOMIXER_TEST_SYSFS`), fake devices (`COCOMIXER_TEST_USBDEV=null`, clocked by the wall clock,
optional `COCOMIXER_TEST_SKEW_PPM` clock error) and per-output capture files
(`COCOMIXER_TEST_OUTCAP`). `tools/test_mixer.py` checks the mixer itself, including that output 0
is bit-identical to the 1.2 mixer for 1.2 commands. Neither touches real hardware.

## HDMI continuity correction — 5 Dec 2026

Nonblocking ALSA writes may accept fewer frames than requested, return EAGAIN,
or temporarily accept zero. The writer now retains the unwritten stereo or
multichannel frames and their offset across waits/recovery instead of pulling
the next block and discarding the remainder. EINTR retries without losing data.

The consumer no longer drops a whole chunk merely because its queued ring fill
exceeds 4.5 periods during a normal producer/consumer burst. Backlog is bounded
by the producer, while small clock differences still use single-frame drift
corrections. Startup headroom accounts for the negotiated device FIFO capacity.

Silent regression command on Linux:

```
gcc -std=gnu11 -O2 -ffunction-sections -fdata-sections tools/test_output_writer.c -Wl,--gc-sections -lasound -lpthread -o /tmp/test-output-writer
for t in partial interrupted recover burst pacing; do /tmp/test-output-writer "$t"; done
```

The tests mock ALSA calls and never open a sound device. Old code demonstrably
loses frames in the partial-write and burst cases; corrected code passes all five.
The full output integration suite passes on the Pi with ALSA null and fake devices,
including routing, multichannel output, hot-plug, Bluetooth and +/-500ppm drift.
Its Bluetooth-disabled assertion now checks the audio writer specifically; the
unrelated pairing-adapter startup message is not evidence of an audio output.
Physical HDMI playback remains a required validation after deployment.

## Automatic HDMI default (December 2026)

On Linux, buses without an explicit ROUTE selection prefer output8 when the
selected HDMI device advertises audio and its PCM is open. Otherwise they use
output0. The image launcher selects the built-in Headphones PCM by stable ALSA
name for output0; if absent (for example Pi5), output0 is a silent null sink.
It never guesses an analogue device from ALSA card number0.

Music, songs, MIDI and chip buses follow this automatic default independently.
Sound effects without an output argument, including panned/named SFX, also
follow it; already-playing automatic effects move when the default changes.
ROUTE selects fixed destinations for the addressed buses (0 addresses all five).
Explicit SFX/OUT destinations remain fixed too, including explicitly choosing0.
Automatic detection never replaces these choices. Restarting the daemon resets
routing to automatic; BASIC RESET and re-running MIRROR do not clear explicit
routes. ROUTE continues to address music buses, not the separate SFX voices.

With HDMI audio available, MUSIC201 and SFX'BEEP' need no ROUTE command.
The existing HDMI connector-selection limitations still apply: changing which
Pi HDMI socket is used may require restarting the daemon to reselect its PCM.
