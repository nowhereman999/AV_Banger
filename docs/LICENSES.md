# Third-party code and licences

AV_Banger project code is GPL-2.0-or-later. See LICENSE. Third-party
code and media retain their own notices. This inventory is not clearance
to distribute the linked executables or the complete operating system.
Review the bundled notices and provide corresponding sources
before distributing binaries. No CoCo ROMs are supplied.

IBM Plex Mono and the derived AVB Terminal Raster are under SIL OFL 1.1.
See assets/fonts/mirror-terminal/OFL.txt. The font is separate from
the GPL code. Code from FAAD2 is copyright (c) Nero AG, www.nero.com

| Component | Where it comes from | Licence | Used for |
|---|---|---|---|
| libsidplayfp 2.12 | system package | GPL-2.0+ | SID files |
| reSID 1.0, reSIDfp | `src/vendor/resid`, `src/vendor/residfp` (from libsidplayfp 2.12) | GPL-2.0+ | live SID chip |
| ymfm (Aaron Giles) | `src/vendor/ymfm`, commit 7c14828549bcfc0fde5347aa32518eb25386d68b | BSD-3-Clause | Yamaha FM and SSG, live registers and MDX |
| libopenmpt 0.7 | system package | BSD-3-Clause | trackers (MOD, XM, S3M, IT, ...) |
| game-music-emu 0.6.3 | system package | LGPL-2.1+ | NSF, GBS, SPC, SAP, AY, KSS, HES |
| AdPlug 2.3.3 + libbinio | system packages | LGPL-2.1+ | OPL formats (Nuked OPL3, LGPL-2.1) |
| StSound | `src/vendor/stsound` | MIT | YM files |
| 98fmplayer fmdriver + libopna (commit 4fa914e) | `tools/build_pmd.sh` (optional) | BSD-2-Clause | PC-98 PMD/FMP files (chosen over pmdmini, whose fmgen core is not GPL-compatible) |
| mdxmini 2.0.0 | `tools/build_mdx.sh` (optional; github.com/mistydemeo/mdxmini, tag v2.0.0) | GPL-2.0+ | X68000 MDX files. Its bundled `ym2151.c/.h` (no licence notice) is not compiled |
| CoCo Musica / Musica II player | `src/cocomus.cpp` (original AV_Banger code) | GPL-2.0+ | `.MUS` files. Written from the published file notes and a cycle count of the player's loop; no Musica or PLAY.BIN code or data and no ROM is used or shipped |
| Orchestra-90 CC compiler and synth | `src/cocomus.cpp` (original AV_Banger code) | GPL-2.0+ | `.ORC/.ASC` files. Written from the Orchestra-90 CC manual; the cartridge ROM is not used, read or shipped. Other Orchestra players were used only as a listening reference |
| Bells & Whistles II player | `src/cocomus.cpp` (original AV_Banger code) | GPL-2.0+ | `.BW2/.BWII/.BIN` editor saves. Written from the June 1987 *RAINBOW* article and a study of the program's driver (`docs/BWII_FORMAT.md`). No BWII code is included. The cold-start pitch table is computed from the article's published formula, not copied |
| coco2mid | `tools/coco2mid.py` (original AV_Banger code) | GPL-2.0+ | offline Lyra / UltiMusE 3 / CoCo MIDI Pro / Bells & Whistles II to MIDI conversion; no code or data from those programs |
| Line Printer VII 5x7 font | `src/lpvii_font.inc` (original AV_Banger code) | GPL-2.0+ | 96-character 5x7 ASCII for the LP VII emulator. Drawn for this project; no printer ROM and no third-party font is used or shipped |
| zlib | system package (already linked, `-lz`) | zlib | Flate compression of LP VII PDF page images |
| FluidSynth 2.6.2 | `tools/build_fluidsynth.sh` | LGPL-2.1+ | MIDI |
| minimp3 | `src/vendor/minimp3*.h` | CC0 | MP3 stream |
| stb_vorbis 1.24 (Sean Barrett) | `src/vendor/stb_vorbis.c` | MIT or public domain (Unlicense), the user's choice | OGG Vorbis stream / CoCoMp3 card files |
| dr_flac 0.13.5-dev (David Reid, mackron/dr_libs commit 09e1d68, 16 Nov 2026) | `src/vendor/dr_flac.h`, compiled by `src/flac_impl.c` (`DR_FLAC_NO_OGG`, `DR_FLAC_NO_STDIO`) | public domain (Unlicense) or MIT-0, the user's choice; both are GPL-compatible and need no attribution | FLAC stream (1.4, branch `feature/flac-multichannel`) |
| FAAD2 2.11.4 (M. Bakker, Nero AG and contributors; github.com/knik0/faad2, tag 2.11.4, released 1 Oct 2026, tarball sha256 `ee479ccb...aed43`) | `src/vendor/faad2` (`libfaad/` unmodified, `include/neaacdec.h`, `COPYING`, `AUTHORS`, `README`), built by the Makefile (`AAC ?= 1`; `make AAC=0` leaves it out) | GPL-2.0-or-later (every source file: "version 2 of the License, or (at your option) any later version"). Required notice (GPLv2 section 2c, as FAAD2 asks): **"Code from FAAD2 is copyright (c) Nero AG, www.nero.com"**. FAAD2 also says any non-GPL use is forbidden; AV_Banger is GPL-2.0+, so that is met | AAC stream: AAC-LC, HE-AAC (SBR), HE-AACv2 (PS), 1-8 channels (1.4, branch `feature/flac-multichannel`) |
| MP4 / ADTS reader | `src/aac.c` (original AV_Banger code) | GPL-2.0+ | `.m4a`/`.mp4` boxes (moov/trak/stsd/esds/stsz/stco/co64/stsc/elst, iTunSMPB) and ADTS framing; written from the ISO BMFF/MP4 and ADTS layouts, no code from other demuxers |
| CoCoMp3 / DY-SV5W compatibility | `src/dy.c`, `src/avbmode.c` (original AV_Banger code) | GPL-2.0+ | Written from the DY-SV5W datasheet, the DFPlayer Mini frame format and the CoCoMp3 library's documented behaviour (manual and cycle-commented listing). No library code is included. `coco/test_cocomp3_lib.py` runs the user's own copy, passed with `--lib`; the library is not in the repository |
| BlueZ (bluetoothd, bluetoothctl) | system package, only with the optional Bluetooth output (`-a`) | GPL-2.0+ | Bluetooth stack; a separate program, not linked. List / forget / adapter window for BASIC `PAIR` still call `bluetoothctl` with a timeout; the pairing agent itself is in-process (see libsystemd below) |
| libsystemd (`libsystemd-dev` to build) | system package, optional at build (`pkg-config libsystemd`; `-DAVB_HAVE_SYSTEMD`) | LGPL-2.1+ | In-process BlueZ KeyboardDisplay agent (`sd-bus`) for `PAIR` passkey / PIN / numeric confirm. When the library is missing the daemon still builds; statuses 6-9 are covered by the `AVB_PAIR_FAKE` tests |
| BlueALSA (bluez-alsa 4.x: daemon + ALSA plugin) | system package `bluez-alsa-utils` / `libasound2-plugin-bluez`, optional | MIT | A2DP + SBC encoding; avbangerd reaches it only through ALSA (`bluealsa:` PCM). Only SBC is enabled (`deploy/bluetooth/`); no AAC, aptX or LDAC |
| libsbc | system package (used by BlueALSA) | LGPL-2.1+ | SBC codec |
| SDL2 | system package, optional avbvideo executable | zlib | display, surfaces, renderer and bank loader thread |
| libpng | system package, optional avbvideo executable | PNG Reference Library license (libpng) | load PNG artwork and save headless captures |
| fdk-aac + fdkaac (Fraunhofer FDK AAC licence; nu774/fdkaac) | test-only, built on the dev box from source, optional (`FDKAAC=` for `tools/test_aac.py`) | FDK AAC licence (not GPL-compatible) | only encodes HE-AAC / HE-AACv2 test files; never shipped, linked or put on the Pi |
| flite 2.2 (CMU Language Technologies Institute, University of Edinburgh CSTR) | system package `flite` (`libflite1`) on the Pi, optional; **a separate program**, started per sentence (`flite -f text -o wav`) | CMU/Edinburgh permissive licence (BSD-like: keep the notice, mark changes, keep the authors' names, no endorsement); GPL-compatible. Not shipped, not linked | BASIC `SAY` / frame `19` text-to-speech (default engine). Voices are built into the program; no ROM, no data download |
| eSpeak NG 1.52 | system package `espeak-ng`, optional alternative (`AVB_TTS=espeak-ng`); **a separate program** (`espeak-ng -f text -w wav`) | GPL-3.0-or-later (a few files BSD/Apple permissive) | `SAY` alternative. Not linked and not shipped, see the speech note below |
| macOS `say` | Apple system program, travel kit on a Mac only, separate program | Apple (part of macOS) | `SAY` on the Mac travel kit when no flite is installed; nothing is redistributed |
| GeneralUser GS v2.0.3 (S. Christian Collins) | **not in git**; `tools/fetch_free_banks.py` downloads it from github.com/mrbumpy409/GeneralUser-GS (commit 684543d), sha256 `9575028c...8cfe`, 32,319,396 bytes | GeneralUser GS License v2.0 (permissive: use, modify, repackage) | optional song / live MIDI bank `GENUSER` |
| Fluid (R3) GM SoundFont (Frank Wen) | **not in git**; the Pi's Debian package `fluid-soundfont-gm` (`/usr/share/sounds/sf2`), or `fetch_free_banks.py` takes it from deb.debian.org `fluid-soundfont-gm_3.1-6_all.deb`; sha256 `74594e8f...1cb0`, 148,398,306 bytes | MIT | optional bank `FLUIDR3`; `-F` fallback |
| MuseScore_General.sf2 v0.2.0 | **not in git**; `fetch_free_banks.py` downloads it from ftp.osuosl.org/pub/musescore/soundfont/MuseScore_General/, sha256 `ee51d2c4...9bf3`, 215,614,036 bytes | MIT | optional bank `MUSESCOR` |
| Apple GS bank (`gs_instruments.dls`, Roland sounds licensed to Apple) | **never in git, bundles or images**; each user makes `AppleGS-vlc-compat.dls` from their own Mac (`docs/APPLEGS_BANK.md`) | Apple macOS licence: personal use on your own Mac's copy | the default song / live MIDI bank |
| MC6809 (Python) | test-only, pip | GPL-3.0+ | 6809 driver tests and a one-off Bells & Whistles II driver comparison in a throwaway venv; not shipped and not a dependency |

**Test files and music:**
- `testassets/gen/*` (made by `tools/make_test_tunes.py`) and `testassets/src/*` (the PMD, MDX,
  Musica, Orchestra-90 and Bells & Whistles II test tunes and their generators) were written for AV_Banger and are CC0.
  coco2mid's self-test files are generated in memory (CC0). No Musica, Orchestra-90, Lyra,
  UltiMusE or Bells & Whistles II archive tunes, and no BWII program files, are in the repository; use your own files.
- `testassets/private/` (the test MOD) and `testassets/thirdparty/` (HVSC SIDs, a StSound sample YM)
  are for local testing only, are excluded from git, and must not be published.

The built-in bitmap alphabet was drawn for AV_Banger. The demo shield and its
golden rendering in `testassets/video/` are supplied under CC0. Keep private game art out of release builds. The generated terminal font comes from IBM Plex Mono.

**REV-7 note, Nov 26 2026.** USB gamepads on the Pi are read with the kernel's evdev interface
(`linux/input.h`, a UAPI header under "GPL-2.0 WITH Linux-syscall-note", which allows use by any program);
no joystick library is linked. The travel kit reads controllers through SDL2's GameController API (zlib
licence, already linked for audio). GRAB writes PNGs with libpng (already used by avbvideo). Sprite
scale/rotation is our own integer code. The travel kit's audible CHIP links the same vendored chip code the
Pi uses (StSound MIT, reSID/reSIDfp GPL-2.0+, ymfm BSD-3-Clause).

**Speech (SAY) note, Nov 26 2026.** AV_Banger never links a speech engine; `src/say.c` starts the
engine as its own process with a fixed argument list and swaps text and sound through two temp files. Two
programs talking through files, pipes or command-line arguments are separate works (FSF GPL FAQ, "mere
aggregation"), so the engine's licence does not apply to `avbangerd`, which stays GPL-2.0-or-later.
The default is **flite**, whose CMU licence is permissive, so even a future in-process use would be fine.
**eSpeak NG is GPL-3.0-or-later.** GPL-2.0-or-later code may be combined with it, because "or later"
lets our code be used under GPL-3, but the combined program could then only be passed on under
GPL-3.0-or-later: that is compatible one way only and is not "GPL-2.0-or-later or more permissive". As
a separate optional program the question doesn't arise, so it is offered as `AVB_TTS=espeak-ng` but not
linked, not vendored and not the default. Not used: MBROLA voices (non-commercial licence), SVOX Pico
(Apache-2.0, which is not GPL-2.0-compatible if linked), speech-chip emulations (they need a ROM dump),
SAM (no licence).

**Named sound library note, Nov 30 2026.** The sixteen built-in effects in `sfxlib/` (ALARM, BEEP,
BLIP, BONUS, BOOM, BOOP, COIN, CRASH, HIT, JUMP, LASER, POWER, RING, SWEEP, THUD, ZAP) were
synthesized for AV_Banger by `tools/make_sfxlib.py` (tones, noise and simple envelopes; no recordings
and no ROM). They are CC0. Users may drop their own WAVs into `/sbdata/sfx` or a game's `sfx` folder;
those stay the user's files.

**Songs note, Dec 2 2026 (REV: free songs).** The three third-party MIDI files that used to ship as `songs/01-song.mid`,
`02-song2.mid` and `03-song4.mid` (arrangements of Mission Impossible, Cloudbusting and Shine On You Crazy Diamond; the
sequences and the tunes are copyrighted) were removed from the tree. `songs/` now holds three original tunes,
**201 AVB Sunrise, 202 AVB March, 203 AVB Fanfare**, written for AV_Banger by `tools/make_demo_media.py` (melodies are note lists
in that script; chords are plain I-V-vi-IV style changes), released under **CC0-1.0** (text in `songs/CC0-1.0.txt`, no credit
needed). The same script writes `demo_media/chip/201-avb-sunrise.vgm` (SN76489) and a 44.1 kHz WAV (`MUSIC 201`, git-ignored).
`tools/test_demo_media.py` checks that `songs/` holds exactly these three files and that they are the generator's output.
The old files remain in earlier git history; anyone publishing the history should rewrite it (not done here).
`tools/calibrate_bank.py` used those three songs as its loudness/headroom reference; they are now private inputs
(`testassets/private/refsongs/` or `--songs DIR`, sha256-checked) and the tools fall back to songs 201-203 for the checks that
do not need the reference numbers. Banks already in `banks.txt` keep the gains measured earlier.

**What ships by default and what must not (review for the public SD image, Dec 2 2026).**

| Item | In git / default image? | Licence / verdict |
|---|---|---|
| `songs/201-203`, `demo_media/` | in git | original, CC0: fine |
| `sfxlib/*.wav` (16 named effects) | in git, installed to `/sbdata/sfx` by `deploy/sfxlib` | synthesized, CC0: fine |
| `testassets/gen`, `testassets/src`, `testassets/video` | in git (tests only) | written for AV_Banger, CC0: fine |
| `testassets/private/`, `testassets/thirdparty/` | git-ignored, never in an image | third-party (HVSC SIDs, a user MOD, a YM): do not publish |
| Sound banks | none in git; the image should fetch GeneralUser GS with `tools/fetch_free_banks.py` and set `default.txt` to `GENUSER` | GeneralUser GS licence (free incl. commercial); FluidR3_GM / MuseScore General MIT |
| Apple GS bank (`AppleGS-vlc-compat.dls`) | never in git; **without `soundfonts/default.txt` the daemon starts on it when present** | Apple/Roland licence for the owner's own Mac: must not be in a public image or in published recordings; the image must not contain it |
| Warcraft II songs 97-99 and effects 96-233 (CoCoWar extracts) | excluded from source and public images | Blizzard copyright: keep out of the public image, the repo and recordings |

**Sound banks note, Dec 1 2026.** No sound bank is in the repository. The free banks are fetched with
`tools/fetch_free_banks.py`, which pins each download's URL and sha256 and keeps the licence texts in
`soundfonts/licenses/` (`SOURCES.txt` lists version, licence, source and sha256). Full sha256:
GeneralUser GS `9575028c7a1f589f5770fccc8cff2734566af40cd26ed836944e9a5152688cfe`; FluidR3_GM
`74594e8f4250680adf590507a306655a299935343583256f3b722c48a1bc1cb0` (Debian package sha256
`9965fbcc6acee17d6f72b685d28c7f968ec64eba14645445b476d5c6cc2eee4c`); MuseScore_General
`ee51d2c4b1525e70f19a45909c4fd7a2e26d91d115fa89dbf5a6bc413d8b9bf3`. MIT (FluidR3, MuseScore_General): keep
the copyright notice with the file. MuseScore_General also asks that its acknowledgements (Frank Wen, Michael
Cowgill, S. Christian Collins, Ethan Winer, Michael Schorsch) stay with derivative works. GeneralUser GS: the
author allows use in software and repackaging, asks websites not to link straight to his download files (the
script uses his GitHub repository, which he offers for automated packaging), and notes he cannot be 100% sure
of every sample's origin (none from commercial libraries). Banks are data loaded by FluidSynth; they don't
change AV_Banger's GPL-2.0-or-later licence. The Apple bank is never redistributed: use only separately licensed banks.

## ymfm notice for source and binary distributions

~~~text
BSD 3-Clause License

Copyright (c) 2021, Aaron Giles
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this
   list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

3. Neither the name of the copyright holder nor the names of its
   contributors may be used to endorse or promote products derived from
   this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
~~~
