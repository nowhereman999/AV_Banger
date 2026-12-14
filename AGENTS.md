# AV_Banger contributor and AI handoff

Read this first. V1.0 is the product version. The serial protocol is **1.4**. Keep older BASIC programs and assembly clients working. Check [release notes](docs/RELEASE_NOTES.md) and the current Git diff before editing. Record changes, test results and outstanding hardware checks here when the work changes this handoff.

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
The V1.0 package inventory is in [distribution notes](docs/DISTRIBUTION.md).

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
python3 tools/image/prepare.py --pi-gen "$PI_GEN" --disks "$DISKS" --out build/pi-gen-v1 --version 20261214-v1.0
```

Use a new output path for each run. This prepares a base recipe. The V1.0 test image was assembled from the RC12 base plus a cumulative update. A fresh pi-gen build still needs comparison with the packaged payload. Run `tools/image/build.sh` only on a dedicated Linux build host. See `tools/image/make_update.py --help` for cumulative inputs and `tools/image/verify_ext4_payload.py --help` for offline verification. A local Imager manifest embeds the file location. Generate a separate manifest with an HTTPS URL for a published release.

## Hardware checks and next work

On 14 December 2026 the tester confirmed both a fresh V1.0 installation
and a direct RC11 to V1.0 upgrade on hardware (build `a448f4e`).
The RC12 upgrade and rollback were simulated. Pi 5 remains unverified.

1. Use a spare card. Check first-boot expansion, automatic setup and the text fallback separately. Test READY with and without HDMI audio, then swap displays. Check console access with Ctrl+Alt+F2 and restore with `sudo avb-display mirror`.
2. Test MUSIC 201 and STOP before video. Confirm text, backspace, LIST and idle cursor. CoCo 1 uses 38,400 baud, CoCo 2 uses 57,600 and CoCo 3 negotiates 115,200. Test the matching disk and run MIRTEST where supplied. Expect PASS 100. Reboot only the Pi, wait for READY and retry the loader once.
3. For graphics, pause longer than a minute between commands. Check BREAK restores text. Test MIDI note release and explicit audio routing.
4. For future releases repeat the [licensing review](docs/LICENSES.md), collect matching sources and notices, verify archive checksums and test a real upgrade plus fresh boot. Pi 5 is unverified. Prior component tests do not qualify a new image.

Treat all machines as user-owned. This document grants no deployment or publishing permission. Never commit private keys, machine paths, network details, personal logs, local Imager manifests, customized cards or ROMs. Only publish HTTPS manifests. Verify both compressed and extracted image hashes. Preserve the frozen release files and use a new version for future changes. Use a clean build image. Keep private troubleshooting notes outside the repository.
