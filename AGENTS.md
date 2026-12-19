# AV_Banger contributor and AI handoff

## V1.4.0 release (sequence 13)

Start here, then read [release notes](docs/RELEASE_NOTES.md) and the version policy below. Keep this guide current. Preserve sequence 13 once signed and use a higher sequence for any future signed update.

- **Fresh-image Wi-Fi power save off.** `deploy/image/install-firstboot.sh` installs `/etc/NetworkManager/conf.d/99-avb-wifi-powersave-off.conf` (`wifi.powersave = 2`) so the Wi-Fi radio stays awake and Samba and SSH stay immediately reachable while idle. Signed updates do not install this file, so existing installations need a fresh V1.4.0 image.
- **Updater and recovery allow `avb-*` /etc drop-ins.** `avb-update` and `avb-recover` accept `/etc/NetworkManager/conf.d/99-avb-*.conf`, `/etc/udev/rules.d/99-avb-*.rules`, and `/etc/modprobe.d/avb-*.conf`. Recovery also refuses destinations reached through a symlink and recreates missing parent directories. This prepares fresh V1.4.0+ images so later signed updates can ship system drop-ins directly. The V1.4.0 update package itself carries no `/etc` files so V1.3.0's updater accepts it cleanly.
- **Opt-in fast serial links in `avbdrv1.asm`.** `AVB_LINK576 EQU 1` selects 57,600 baud on CoCo 2 and `AVB_LINK115 EQU 1` selects 115,200 baud 8N2 on CoCo 3 (`AVB_LINK_UP` / `AVB_LINK_DOWN`). Default builds stay at 38,400 baud and are byte-identical to V1.3.0. No Pi daemon changes are needed. See [buffered driver notes](coco/BUFFERS.md).
- **Verification status.** Hardware: a fresh V1.4.0 image passed on Pi 4 (READY shows `V1.4.0`, `iw dev wlan0 get power_save` reports `Power save: off` before and after reboot, Samba sharing works from Finder, and `cocomixer` and `avbvideo` stay active with zero restarts). Local simulation/unit tests: all `tools/image/test_*.py` suites (including `test_wifi.py`, `test_update.py`, `test_recovery.py`, `test_imager.py`, and `test_prepare.py`) and `coco/test_fast_links.py` (LWASM/MC6809) passed. Pending hardware checks: Pi 3 and Pi 5 fresh V1.4.0 qualification, and physical CoCo 2 (57,600) and CoCo 3 (115,200) testing of `avbdrv1.asm` fast links.

## V1.3.0 CoCo serial supplement

Read [6809 driver changes and rebuild checks](docs/SERIAL_6809.md). Three generators share `coco/avb_padding.py`. Keep the hand-coded 57,600 and 115,200 delays covered by `coco/test_avb_padding.py` and both RX timing tests. When changing AVBRX, use `coco/avbrx_data.py` for the twelve BASIC examples and verify AVBBANK's MIDI DATA after the reader. The XRoar and assembly checks passed. Physical checks are pending. The ZIP is a separate unsigned supplement. The signed sequence 12 inventory and original tag are unchanged.

## V1.3.0 release (sequence 12)

Start here, then read [release notes](docs/RELEASE_NOTES.md), [native controls](docs/NATIVE_CONTROL.md) and the version policy below. Keep this guide current. Build revision `dc3c42d0e1113adfb1d4ea87bed4911709e71663` identifies the tested binaries. The public tree at the release tag differs only in documentation and the HTTPS Imager manifest. Preserve sequence 12 and use a higher sequence for the next signed update.

Use the physical serial port at 38,400 baud and check CAPS3 mask $4000 before sending frame $38. Use AVB_TXINLINE for fixed commands, AVB_TXBUFF for generated buffers and AVB_QUERY for replies. Keep examples independent of the BASIC ROM. Run tools/test_native_control.py, tools/test_printer.py and tools/test_power_control.py before hardware tests. Never automate real power actions.

The Pi 4 and CoCo 1 passed the signed upgrade and fresh install. READY, all 47 files, MIRROR, 100 CLOCK queries, automatic HDMI music and first-try MIRROR after cycling the CoCo were checked on the fresh card. A successful print produced a one-page PDF with debugging off and no raw file. The upgrade preserved an explicit debug setting. Modem command mode and exit passed. No live modem call was tested. Reboot and shutdown were exercised on the development build. Other Pi and CoCo models were not retested for this release.

Use the three Ed18 downloads on the V1.3.0 release page for the current manual, examples and build kit. Preserve the signed edition 17 files. Document checksum handling for each 6809 example and prefer the shortest equivalent wire command. Rebuild them from the matching source before the next release. Keep private test disks and machine details out of public downloads.

## V1.2.0 release (sequence 11)

Build revision `ef022c3f70d24aa15990d38e4710a945564d80f9` identifies the
tested image and updater. The public commit changes only documentation
and the Imager manifest. Preserve the tested binaries and disk images.

The Pi 4 passed the signed sequence 10 upgrade and a fresh installation.
Both showed V1.2.0 on READY. All 47 installed files matched. The CoCo 1
passed MIRROR, MIRTEST, PLAY and SOUND on both paths. After a CoCo-only
power cycle on the fresh card, MIRROR reconnected on the first attempt.
Pi 3 testing used the development daemon with a CoCo 3. CoCo 2 and Pi 5
still need hardware testing. Simulated upgrades covered sequences 7–10.

CoCo 3 hardware confirmed three quiet 115200 reconnects with the updated daemon.
The revised AVBMIR3 loader embeds coco/mirror3_recover.asm to handle exit
status 226 from a resident AFP3. Keep standalone removal conservative and
preserve hook ownership checks. After tools/build_mirror3.py run
tools/test_mirror3_stale.py with the same --out and local --rom-dir and
--xroar (patched serial test build). The 128K and 512K simulations passed.
CoCo 3 hardware reconnected at 115200 after both a cocomixer restart
and a full Pi 3 reboot. The reboot test succeeded on the first RUN.
AVBMIR3 and MIRTEST option 4 worked without resetting the CoCo.

CoCo 3 startup now allows 12 ms after the LINKRATE acknowledgement before the first 115200 transmission. Keep this separate from per-frame timing. The framed receiver returns at the checksum while the Pi still needs time to drain and switch speeds. CoCo 3 hardware confirmed 115200 baud with a Pi 3, MIRTEST options 4 and 2, music and three successful power-cycle reconnects. Those reconnects also triggered unwanted samples on the earlier daemon.

The daemon recognises AVBMIR3 by token $51 and a validated MIRROR ON as the first frame. Keep the framed-only latch until reset or exit, including when the display is hidden. Other game sessions need compact commands. A single READY-adjacent USB BREAK must receive follow-up traffic within 50 ms of tentative BASIC selection or return to FAST. Confirmed BASIC stays sticky. Run tools/test_mirror_startup.py, tools/test_mirror12_wake.py and tools/test_basic.py. On Linux also run tools/test_mirror3_serial.py and tools/test_moschip_recovery.py with a private daemon. Hardware acceptance requires quiet CoCo-only power cycles, first-try CLOCK tests and ordinary 600-baud BASIC.

V1.2.0 driver development starts in [coco/BUFFERS.md](coco/BUFFERS.md). Regenerate the driver and compatibility wrapper after editing the templates. Run test_buffers.py, offline driver tests at both clock rates, wrapper, video and MIRROR timing tests. Keep CoCo 1 at 38,400. Preserve the patchable entry bytes for the high-speed helpers. The standalone library uses 38,400 at both CPU speeds. The CoCo 1 and 3 hardware checks passed. CoCo 2 hardware remains untested. Check READY on both upgrade and fresh image before release.

## Release version policy

Use `MAJOR.MINOR.PATCH` for every new release. Choose the highest applicable
change since the last public release.

- **Patch** for compatible bug and security fixes only, e.g. V1.1.0 → V1.1.1.
- **Minor** for backward-compatible features, including new BASIC commands.
  Reset patch to zero. PLAY and SOUND take V1.0.2 to V1.1.0.
- **Major** for incompatible changes to supported programs or interfaces.
  Reset minor and patch to zero, e.g. V1.1.0 → V2.0.0.

The signed update sequence is a separate, strictly increasing counter.
Never reuse a signed sequence for different content. Renaming an unsigned
candidate keeps its planned number. Change the serial protocol version
only when the protocol itself requires it. Use capability bits for optional
commands.

Set `VERSION` without the V prefix. Update the release notes, README,
command reference and handoff. Both release paths use
`tools/image/release_label.py` to generate `/usr/share/avbanger/RELEASE_VERSION.md`.
Rebuild and package the renderer in the image and cumulative updater.
Before publication verify the intended version on READY at lower right
after a fresh install and an upgrade. Record simulated and physical
checks separately. Keep the model and RAM at lower left.

## V1.1.0 release (sequence 10)

[SOUND](docs/BASIC.md#sound-from-color-basic) uses frame 37, CAPS3 2000
(hex), and eight fixed queues in mixer.c. Preserve SOUNDS, SOUNDFONT
and short 37. Run tools/test_mixer.py --ref v1.0.2, tools/test_basic.py,
tools/test_fastprint3.py and test-play-audio.

The Pi 4 passed the signed upgrade from sequence 9 and a fresh sequence 10
install. Both paths passed the running binary and recovery checks. The
CoCo 1 passed MIRROR, MIRTEST (PASS 100), PLAY and SOUND. On the fresh
card, the player also tested plain BASIC, overlapping audio and automatic
HDMI output. After 15 minutes idle, the mirrored cursor still flashed
and typing and backspace worked without restarting MIRROR.

On a Pi 3 development build, the CoCo 3 passed PLAY and SOUND with and
without MIRROR and returned the correct date in the single clock query.
The READY label was confirmed on both development systems. CoCo 2, Pi 5
and physical surround playback were not tested for this release.

Start with [PLAY](docs/BASIC.md#play-from-color-basic) and
[PLAYDEMO.BAS](coco/basic/PLAYDEMO.BAS). Keep PLAY on a line of its own
before alias expansion in avbmode.c. Detection can parse the line several
times. Only dispatch changes state. Frame 36 is distinct from short 36
(LCTICK). CAPS3 bit 1000 hex is for PLAY. Check play_score.h, play.c,
midi.c and both the regular and fast paths in proto1.c. The clock is
driven by rendered frames, never by UART traffic or wall-clock sleeps.

Local checks passed for the parser and sequencer with sanitizers,
both MIDI profiles using GeneralUser GS, virtual 7.1 rear and front
routing through the mixer, BASIC and FASTPRINT, and the
headless READY screen. Run `make test-play` and `make test-play-audio
BANK=/path/to/bank.sf2` with the private FluidSynth prefix set. Audio
testing writes stereo 44.1 kHz signed 16-bit PCM under build/.

For each release, verify the new READY label on fresh and upgraded cards,
run the standalone demos in plain BASIC and under MIRROR, test individual
stop, concurrent SONG and SFX, placement, MIRTEST and idle recovery.
Keep the public manifest pinned to the published release until publication.

## Follow a command through the system

- CoCo BASIC sends `PRINT #-2` to the serial port. The resident helpers in `coco/` and the builders under `tools/` accelerate the link. Read [serial timing](docs/SERIAL.md) and [guarded Fast BASIC](docs/FAST_BASIC12.md) before changing assembly. Preserve normal speed, receive timing and the startup retry. BASIC can wait indefinitely for input without sending keepalives.
- Start in `src/main_linux.c` for daemon startup and `src/avbmode.c` for BASIC. Follow graphics through `src/basic_video.inc`. Compare binary commands in `src/proto1.c` with the [protocol](docs/PROTOCOL_V1.md). Keep [BASIC](docs/BASIC.md) examples and parser tests in sync.
- `src/video_link.c` carries video to the separate renderer. See `avbvideo/main.c`, `scene.c` and `vdraw.c`. Audio-only commands can emit neutral fade or tint resets. They must leave READY visible. Actual graphics, movies and mirroring take over. Preserve the Pi model and installed RAM at lower left and version at lower right.
- For sound start with `src/mixer.c` and [outputs](docs/OUTPUTS.md). HDMI is preferred when available. Respect explicit routes and recheck audio after display changes.
- `deploy/image/files/` contains launchers, first boot, recovery and update services. `tools/image/` prepares and verifies packages. Preserve offline use, quick boot and local setup when Imager account creation fails. Never run the image provisioning script on a workstation.

## Local development

Use a clean checkout. For the renderer install a C compiler, make, pkg-config, SDL2 and libpng. Use Python 3 with Pillow for tests. Run from the repository root.

```sh
make avbvideo
make test-minimap
python3 tools/test_video_welcome.py
python3 tools/test_display_modes.py
python3 tools/test_rgb24.py
python3 tools/test_scalable_text.py
python3 -m unittest discover -s tools/image -p 'test_update.py'
```

The welcome test needs POSIX shared memory. For full Linux builds review the dependency list in `deploy/image/build-root.sh`. In a disposable build environment, review the third-party downloads first, then run

```sh
bash tools/build_fluidsynth.sh
bash tools/build_mdx.sh
bash tools/build_pmd.sh
make -j2 avbangerd avbvideo avbctl
python3 tools/test_basic.py
python3 tools/test_idle_frame.py
```

Build CoCo disks with lwtools installed. Keep the two output directories separate.

```sh
python3 tools/build_mirror12.py --out build/legacy
python3 tools/build_mirror3.py --out build/mirror3
python3 tools/test_fastprint3.py
```

The legacy builder also emits M2R32.DSK for development. Ship only the six disks listed in [README](README.md). Keep standalone demo disks out of the image, update, and release. The CoCo serial port must be dedicated to AV_Banger.

## Register audio migration

Use a clean build directory and rebuild the optional MDX archive. The
vendored ymfm source and notice are under `src/vendor/ymfm`. AV_Banger
implements TI/Sega PSG and register stream playback. Review
`src/soundchip.cpp`, `src/register_file.inc`, `src/mdx/ym2151.cpp` and
`src/livechip.cpp`. Run `python3 tools/test_register_audio.py` after
building MDX. Check a fresh Linux link map and run CHIP 201, a live register
test, real-world songs and simultaneous MIDI on both Pi 3 and Pi 4.
The update builder checks the audio marker and bundled licence. Never
publish a pre-migration image or reuse a daemon from the earlier V1.0 kit.
The V1.0.1 package inventory is in [distribution notes](docs/DISTRIBUTION.md).

The full Pi 4 build passed 25 offline register audio checks on 14 December
2026. Keep the parser guard named `require_stream` because Debian's GME
header defines `require` as an assertion macro. The Pi 4 link map included
ymfm and no libvgm. The Pi 4 hardware test passed CHIP 201 playback,
MIDI, sound effects and MIRTEST (100 CLOCK queries). Repeat on a fresh
image and check the Pi 3 separately.

## Image workflow

For recipe tests use a clean pi-gen checkout at the revision in `deploy/image/pi-gen.lock`. Set `PI_GEN` to that directory. Set `DISKS` to a staging folder containing the six matching disks. The script reads committed source with `git archive HEAD`. Local edits alone will not enter the source archive.

```sh
python3 tools/image/test_prepare.py --pi-gen "$PI_GEN" --disks "$DISKS"
python3 tools/image/prepare.py --pi-gen "$PI_GEN" --disks "$DISKS" --out build/pi-gen-v1 --version final
```

Use a new output path for each run. This prepares a base recipe. A fresh pi-gen build still needs comparison with the packaged payload. Run `tools/image/build.sh` only on a dedicated Linux build host. See `tools/image/make_update.py --help` for cumulative inputs and `tools/image/verify_ext4_payload.py --help` for offline verification. A local Imager manifest embeds the file location. Generate a separate manifest with an HTTPS URL for a published release.

## Hardware checks and next work

1. Use a spare card. Check first-boot expansion, automatic setup and the text fallback separately. Test READY with and without HDMI audio, then swap displays. Check console access with Ctrl+Alt+F2 and restore with `sudo avb-display mirror`.
2. Test MUSIC 201 and STOP before video. Confirm text, backspace, LIST and idle cursor. CoCo 1 uses 38,400 baud, CoCo 2 uses 57,600 and CoCo 3 negotiates 115,200. Test the matching disk and run MIRTEST where supplied. Expect PASS 100. Reboot only the Pi, wait for READY and retry the loader once.
3. For graphics, pause longer than a minute between commands. Check BREAK restores text. Test MIDI note release and explicit audio routing.
4. For future releases repeat the [licensing review](docs/LICENSES.md), collect matching sources and notices, verify archive checksums and test a real upgrade plus fresh boot. Pi 5 is unverified. Prior component tests do not qualify a new image.

Treat all machines as user-owned. This document grants no deployment or publishing permission. Never commit private keys, machine paths, network details, personal logs, local Imager manifests, customized cards or ROMs. Only publish HTTPS manifests. Verify both compressed and extracted image hashes. Preserve the frozen release files and use a new version for future changes. Use a clean build image. Keep private troubleshooting notes outside the repository.

## Release acceptance

Keep V1.0 and V1.0.1 sequence 7 immutable. Preserve the trusted public key.
Read [signed updates](docs/SIGNED_UPDATES.md) and [maintenance](docs/SECURITY_MAINTENANCE.md).
Raise the signed sequence for new builds. Update VERSION and the renderer's
RELEASE_VERSION.md input, rebuild and package the renderer for both paths.
Visually confirm the intended READY version on fresh and upgraded hardware.
Record simulated, file-based and physical results separately.

## V1.0.1 results

Local tests covered upgrades from sequences 2 through 6, recovery, payload
hashes, sharing, hardware defaults, EDID and signing. A spare Pi 4 also
passed an induced failed-update recovery during development.
On the Pi 4 the Finder upgrade from 5 to 7 passed startup checks and all 47
files matched. READY appeared and its version input read V1.0.1. The identical sequence 5
renderer displayed V1.0.1 on a signed upgrade. The exact footer on the
sequence 7 upgrade was not separately transcribed. The revised F3 login
worked after more than 90 seconds at Password. MIRTEST passed 100 and
SHIELD Power returned 116 without shutdown.

The BASIC regression suite passed. Run `tools/test_mirror_pair.py` with
`--out` pointing to a directory containing both builders' mirror disks,
`--rom-dir` and `--xroar` for the instrumented emulator. All six release
targets and development M2R32 passed simulated discovery, acceptance,
POWER 116 and exit. The older M2R64B and M2R64C also passed using their
existing helpers.

On 2026-12-15 the Pi 4 paired with an NVIDIA SHIELD remote through PAIR.
After reboot the remote reconnected automatically and PAIR went directly
to button testing. Power returned 116 and the Pi stayed on both before
and after reboot. The new boot logs showed AV_Banger claiming the remote
as pad 0. Bluetooth reported it bonded, trusted and connected. The remote
had no power-switch tag. Bluetooth, cocomixer and avbvideo were active.

### Fresh sequence 7 Pi 4 check

The tester confirmed V1.0.1 on READY after a fresh flash. Live SSH checks
confirmed sequence 7 at cfb2aed, the trusted key, all 47 payload files,
all six disk checksums, both remote rules, the F3 unit and banner, and
all 533 expected Linux package versions. No failed units or AV_Banger
service restarts. The daemon and renderer ran without effective capabilities
and with NoNewPrivs. Sharing was disabled. Wi-Fi connected and the clock
synchronized despite the known registration and bgscan warnings.

Insignia EDID recovery used checksum 0x80. Both EDID blocks passed checksum
validation. KMS reported 1080p60. The daemon selected stereo HDMI output 8
and the PL2303. Bluetooth was powered with no paired devices. See the physical results below.

The tester's privileged check confirmed the expected active firewall,
identity, Imager and setup completion markers, no pending rollback,
matching running binaries and advancing recovery heartbeats.

### Fresh sequence 7 Pi 4 physical follow-up

The tester confirmed the remaining fresh-card checklist passed, including
the extended F3 login wait, protected sharing, MIRROR, MIRTEST PASS 100,
HDMI music without an explicit route, SHIELD pairing and Power 116.
READY displayed V1.0.1 on the fresh card. Sequence 7 was tested on Pi 4.
Earlier Pi 3 results are separate. Pi 5 remains unverified.

## V1.0.2 release checks

Sequence 9 uses build revision `c8178f044e63c08d2d617b92f7057c527b941fff`.
The public checkout includes release documentation and the HTTPS
Imager manifest. Keep the shipped files unchanged. Use a higher signed
sequence and update the READY version input for the next release.

- Pi 4 hardware passed an upgrade from sequence 8 and a fresh install.
  Both showed V1.0.2 on READY. MIRROR, MIRTEST PASS 100, automatic HDMI
  audio and CoCo-only power cycling passed. On the fresh card the
  SHIELD remote paired, password-protected sharing allowed file creation
  and deletion, and separate guest and anonymous sessions were denied.
- Tests with a temporary key covered upgrades from sequences 7 and 8.
  The signed packages passed simulated startup and file comparisons.
  Pi 3 hardware testing covered individual fixes. A complete fresh
  sequence 9 install on Pi 3 and Pi 5 hardware testing remain open.
- The image and updater initialize Pi 3 and Pi 4 Bluetooth independently.
  Keep separate markers for 3f201000.serial and fe201000.serial. A blocked
  onboard Pi 3 radio can be enabled once during migration. Subsequent
  boots should respect the user's choice.

## V1.0.2 — minimap and sprite commands

Check CAPS3 mask `0800` before using E2 or E3. See the
[video commands](docs/VIDEO.md#overview-markers). Use
`make test-minimap` to exercise the renderer.

- Bank directives `minimap`, `minidot`, `minicolor` and `minimarker` define
  the inset, dot sizes and palette. Rebuild cached terrain on map or fog
  edits. Panning only needs to move the viewport outline and update dots.
- Hex `41 06 E2 id sheet frame tileX tileY` sets one of 256 independent
  overview markers. `41 02 E2 id` hides it. The game decides which contacts
  to publish or retain through fog. Reset and bank changes clear markers.
- Hex `41 09 E3 id xHi xLo yHi yLo sheet frame slot` binds a sprite at
  signed 16-bit coordinates with a minimap palette slot (0–15). Ordinary
  movement and pose updates retain the colour. The CoCo handles minimap
  clicks, dragging and orders.

### CoCo 3 serial restart in sequence 9

A live Pi 3 capture with MCS7715 showed a single 00, 159.6 ms of
silence, then E0 FC 00 1C FC across five reads over 1.9 ms. At 115200
this matches a 38400 VERSION query after an unmarked BREAK. See
docs/SERIAL.md and src/main_linux.c. No CoCo changes required.

On Linux run `python3 tools/test_moschip_recovery.py --bin ./avbangerd`.
Pi 3 and Pi 4 private PTY tests passed with the candidate, including
split reads, repeat negotiations, idle, embedded payloads, raw MIDI,
partial matches, marked BREAK and explicit EXIT. Pi 4 BASIC daemon
suite passed. Mac ACK guard simulation passed. PL2303 hardware has
passed the CoCo-only restart test on Pi 4.

The sequence 8 binary failed the first VERSION assertion on a private
Pi 4 PTY. Sequence 9 passed that test and the fast PRINT suite.
A Pi 3 with the MCS7715 recovered the first VERSION request after
a CoCo 3 power cycle. Both launches reached the game menu at 115200
with the same daemon process. Keep pauses and valid binary data intact.
