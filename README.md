# AV_Banger V1.0

Use a Raspberry Pi as an HDMI display and sound engine for a Tandy Color Computer. Keep writing BASIC on the CoCo. The Pi handles text mirroring, graphics, sprites, music, movies and sound effects.

**Start here** · [Install and configure](docs/image/USER_SETUP.md) · [BASIC commands](docs/BASIC.md) · [Video](docs/VIDEO.md) · [Release notes](docs/RELEASE_NOTES.md)

**Working on the code?** Give your AI agent the [project handoff](AGENTS.md). Start with “Read AGENTS.md, explain the path my change affects, then implement it and run the relevant tests.”

## Install V1.0

Use a spare microSD card and [Raspberry Pi Imager](https://www.raspberrypi.com/software/). The image targets Pi 3, 4 and 5. Pi 5 still needs a hardware test.

1. Download the [Imager manifest](https://github.com/nowhereman999/AV_Banger/releases/download/v1.0/AV_Banger.rpi-imager-manifest). In Imager 2.x open **App Options → Content Repository → Edit → Use custom file**. Select the manifest and choose **Apply & Restart**.
2. Select your Pi, **AV_Banger V1.0** and the spare card. Writing erases the selected card. Set your hostname, keyboard and user account. Wi-Fi and SSH are optional. Imager downloads the image for you.
3. Boot with HDMI connected and wait for READY. Leave power connected while storage expands. If account setup is missing or fails, use a USB keyboard to finish setup on the Pi.
4. Download and unpack the [six CoCo disks](https://github.com/nowhereman999/AV_Banger/releases/download/v1.0/AV_Banger-1.0-CoCo-disks.zip). Pick your disk below.

**Use only a trusted network.** Anyone on the local network can change the guest share, including the updater location. An attacker who can write there could install software with administrator privileges at boot. Keep the Pi offline on shared networks.

**Already running AV_Banger?** Read the [upgrade instructions](docs/RELEASE_NOTES.md) before downloading the [updater](https://github.com/nowhereman999/AV_Banger/releases/download/v1.0/avbanger-update.tar.gz). The [release page](https://github.com/nowhereman999/AV_Banger/releases/tag/v1.0) includes checksums, the full image and matching sources.

## First session

1. Use a spare card and the setup guide. Pi 3 and Pi 4 have had hardware testing. Pi 5 still needs verification. Use only a trusted network because guests can write to the media share, including the update location.
2. Connect HDMI and the CoCo serial cable. A PL2303 USB serial adapter worked directly on both tested Pi models. A MosChip adapter needed a hub on our Pi 4.
3. Wait for READY. To test audio before mirroring, type these lines at the CoCo prompt. READY should stay on screen.

```basic
PRINT #-2,"BASIC MODE"
PRINT #-2,"MUSIC 201"
PRINT #-2,"STOP"
```

4. Copy the matching disk to your CoCo storage while unmounted. Back up customized disks first.

| CoCo | Disk by RAM size | Program |
|---|---|---|
| 1 | M1R16.DSK, M1R32.DSK, M1R64.DSK | MIRROR |
| 2 | M2R16.DSK, M2R64.DSK | MIRROR |
| 3 | AVBMIR3.DSK | AVBMIR3 |

For example, on a 32K CoCo 1 with CoCoSDC, enter

```basic
DRIVE0,"M1R32"
RUN"MIRROR"
PRINT "HELLO HDMI"
```

The six release disks are separate from optional showcase disks. For a 32K CoCo 2 see the developer build instructions in [AGENTS.md](AGENTS.md).

## Release and licences

The fresh V1.0 card and a direct upgrade from RC11 passed hardware testing. The release keeps the 1.4 serial protocol. See [distribution notes and source inventory](docs/DISTRIBUTION.md), [third-party notices](docs/LICENSES.md) and the [GPL](LICENSE). AV_Banger project code is GPL-2.0-or-later. Third-party files retain their own terms.

Code from FAAD2 is copyright (c) Nero AG, www.nero.com
