# AV_Banger contributor and AI handoff

Read this first. V1.0.2 uses sequence 9. V1.0.1 uses sequence 7. The serial protocol is **1.4**. Keep older BASIC programs and assembly clients working. Check [release notes](docs/RELEASE_NOTES.md) and the current Git diff before editing. Record changes, test results and outstanding hardware checks here when the work changes this handoff.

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
python3 tools/image/prepare.py --pi-gen "$PI_GEN" --disks "$DISKS" --out build/pi-gen-v1 --version 20261215-v1.0.2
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
