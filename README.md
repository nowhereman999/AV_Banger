# AV_Banger V1.0.1

Use a Raspberry Pi as an HDMI display and sound engine for a Tandy Color Computer. Keep writing BASIC on the CoCo. The Pi handles text mirroring, graphics, sprites, music, movies and sound effects.

**Start here** · [Install and configure](docs/image/USER_SETUP.md) · [BASIC commands](docs/BASIC.md) · [Video](docs/VIDEO.md) · [Release notes](docs/RELEASE_NOTES.md)

**Working on the code?** Give your AI agent the [project handoff](AGENTS.md). Start with “Read AGENTS.md, explain the path my change affects, then implement it and run the relevant tests.”

[Image verification and recovery](docs/SIGNED_UPDATES.md) · [Linux maintenance and firewall](docs/SECURITY_MAINTENANCE.md)

## Install V1.0.1

**Coming from V1.0 or an RC?** Back up your media and custom disks and flash a fresh card. Older installers cannot verify signed updates.

1. Open the [release downloads](https://github.com/nowhereman999/AV_Banger/releases/tag/v1.0.1) and follow [verification and migration](docs/SIGNED_UPDATES.md).
2. Load the [Imager manifest](https://github.com/nowhereman999/AV_Banger/releases/download/v1.0.1/AV_Banger.rpi-imager-manifest) in Raspberry Pi Imager. It downloads the image and enables customisation.
3. Get the [six CoCo disks](https://github.com/nowhereman999/AV_Banger/releases/download/v1.0.1/AV_Banger-1.0.1-CoCo-disks.zip). Each includes `PAIR.BAS` for Bluetooth remote pairing and testing.

The image already includes sequence 7. The signed updater is for earlier signed installations only.

## First session

1. Use a spare card and the setup guide. Pi 3 and Pi 4 have had hardware testing. Pi 5 still needs verification. File sharing starts off. To enable it, press **Ctrl+Alt+F3** on the Pi keyboard or run `sudo avb-config` over SSH. Select **5 Network file sharing** and choose **Password protected**.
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

The fresh V1.0.1 image and signed upgrade passed Pi 4 hardware tests. The release keeps the 1.4 serial protocol. See [distribution notes and source inventory](docs/DISTRIBUTION.md), [third-party notices](docs/LICENSES.md) and the [GPL](LICENSE). AV_Banger project code is GPL-2.0-or-later. Third-party files retain their own terms.

Code from FAAD2 is copyright (c) Nero AG, www.nero.com
