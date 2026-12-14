# AV_Banger V1.0 distribution

[Release downloads](https://github.com/nowhereman999/AV_Banger/releases/tag/v1.0) include the microSD image, Imager manifest, cumulative update, six CoCo disks, source archives and SHA256SUMS.txt. Download only what you need. The source archives are for developers. No additional source download is required to run the Pi.

## What was tested

The release keeps the tested image and updater unchanged. The build identifier in the update is **a448f4e8abd7**. It refers to the original build checkout. This public repository starts from a clean snapshot with updated documentation, notices and an HTTPS manifest. The source ZIP named **AV_Banger-1.0-source.zip** is the exact build source snapshot. Its release status predates the successful on-device install and RC11 upgrade. The RC12 upgrade and rollback were tested in a simulation. Pi 5 remains unverified.

## Rebuilding

- Follow [AGENTS.md](../AGENTS.md) for the app, helper disks and image recipe. The card was assembled from the generic RC12 system with the V1.0 application payload. A new pi-gen build can differ as dependencies change.
- Extract **AV_Banger-1.0-library-sources.zip** into the source root before running the library build scripts. It supplies the MDX and PC-98 build inputs and the FluidSynth 2.6.2 tarball. The unused upstream YM2151 core is excluded. AV_Banger uses its own adapter and [ymfm](../src/vendor/ymfm/LICENSE). The upgrade replaces the running daemon. An earlier daemon can remain in the rollback backup or in previously downloaded updates.
- [OS packages](OS_PACKAGES.tsv) maps installed packages to source versions. [Source archive index](OS_SOURCES.tsv) lists each source file, its release archive number, length, SHA-256 and upstream URL. Download the corresponding **AV_Banger-1.0-OS-source-NN.tar** files. Extract them into one folder. Each source package stays together. On Debian, run `dpkg-source -x` on the desired .dsc in the sources directory with its companion files alongside it. Check package-specific build instructions before compiling.
- For the offline Imager workflow, download the .img.xz and make_local_manifest.py into the same directory and run `python3 make_local_manifest.py`. The generated file contains a local path. Use the HTTPS manifest for sharing.

## Notices

AV_Banger project code is [GPL-2.0-or-later](../LICENSE). The Pi OS, included libraries, artwork, music and firmware retain their individual licences. See [third-party inventory](LICENSES.md), the individual source packages and /usr/share/doc on the Pi. Raspberry Pi boot firmware is for Raspberry Pi use under [its own terms](notices/raspi-firmware.txt). Firmware archives include binary firmware where supplied by the distribution.

Code from FAAD2 is copyright (c) Nero AG, www.nero.com

Additional notices include [98fmplayer](notices/98fmplayer.txt), [MDX authors](notices/mdxmini-authors.txt), [FluidSynth](notices/FluidSynth.txt), [GeneralUser GS](notices/GeneralUser-GS.txt), [IBM Plex](../assets/fonts/mirror-terminal/OFL.txt) and [StSound](../src/vendor/stsound/LICENSE). The GeneralUser GS author permits software use and describes uncertainty about the origins of some samples. No Apple sound bank or CoCo ROM is included.
