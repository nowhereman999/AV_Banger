# AV_Banger V1.3.0 distribution

[Release downloads](https://github.com/nowhereman999/AV_Banger/releases/tag/v1.3.0) include the microSD image, Imager manifest, cumulative update, six CoCo disks, manual, examples, source archives and a [signed checksum inventory](SIGNED_UPDATES.md). Download only what you need. The source archives are for developers. No additional source download is required to run the Pi.

## What was tested

Sequence 12 uses build revision `dc3c42d0e1113adfb1d4ea87bed4911709e71663`.
The public **AV_Banger-1.3.0-source.zip** contains the same application and build code,
with public documentation, package inventories and an HTTPS Imager manifest.
The image and signed updater are unchanged from the Pi 4 tests.
The fresh image uses the same OS package versions as V1.2.0. Follow the
[maintenance guide](SECURITY_MAINTENANCE.md) for existing installations.

## Rebuilding

- Follow [AGENTS.md](../AGENTS.md) for the app, helper disks and image recipe. The tested image was assembled from a clean base with the sequence 12 payload. A new pi-gen build can differ as dependencies change.
- Extract **AV_Banger-1.3.0-library-sources.zip** into the source root before running the library build scripts. It supplies the MDX and PC-98 build inputs and the FluidSynth 2.6.2 tarball. The unused upstream YM2151 core is excluded. AV_Banger uses its own adapter and [ymfm](../src/vendor/ymfm/LICENSE). The upgrade replaces the running daemon. An earlier daemon can remain in the rollback backup or in previously downloaded updates.
- [OS packages](OS_PACKAGES.tsv) maps installed packages to source versions. [Source archive index](OS_SOURCES.tsv) lists each source file, its release archive number, length, SHA-256 and upstream URL. Download the corresponding **AV_Banger-1.3.0-OS-source-NN.tar** files. Extract them into one folder. Each source package stays together. On Debian, run `dpkg-source -x` on the desired .dsc in the sources directory with its companion files alongside it. Check package-specific build instructions before compiling.

## Notices

AV_Banger project code is [GPL-2.0-or-later](../LICENSE). The Pi OS, included libraries, artwork, music and firmware retain their individual licences. See [third-party inventory](LICENSES.md), the individual source packages and /usr/share/doc on the Pi. Raspberry Pi boot firmware is for Raspberry Pi use under [its own terms](notices/raspi-firmware.txt). Firmware archives include binary firmware where supplied by the distribution.

Code from FAAD2 is copyright (c) Nero AG, www.nero.com

Additional notices include [98fmplayer](notices/98fmplayer.txt), [MDX authors](notices/mdxmini-authors.txt), [FluidSynth](notices/FluidSynth.txt), [GeneralUser GS](notices/GeneralUser-GS.txt), [IBM Plex](../assets/fonts/mirror-terminal/OFL.txt) and [StSound](../src/vendor/stsound/LICENSE). The GeneralUser GS author permits software use and describes uncertainty about the origins of some samples. No Apple sound bank or CoCo ROM is included.
