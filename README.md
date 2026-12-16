# AV_Banger V1.0.2

Give your Tandy Color Computer an HDMI display and sound engine with a Raspberry Pi. Write BASIC on the CoCo and let the Pi handle text mirroring, graphics, sprites, movies, music and sound effects.

**[Setup guide](docs/image/USER_SETUP.md)** · [BASIC commands](docs/BASIC.md) · [Video](docs/VIDEO.md) · [Release notes](docs/RELEASE_NOTES.md)

## Install on a Raspberry Pi

Use a spare microSD card of **16 GB or larger**. Writing the image erases the selected card. The same image targets Pi 3, 4 and 5. Both installation paths were tested on Pi 4. The serial recovery fix was tested on Pi 3. Pi 5 still needs hardware testing.

1. Download the [Raspberry Pi Imager manifest](https://github.com/nowhereman999/AV_Banger/releases/download/v1.0.2/AV_Banger.rpi-imager-manifest). Follow the [verification guide](docs/SIGNED_UPDATES.md#verify-the-initial-image) with the files from the [V1.0.2 release](https://github.com/nowhereman999/AV_Banger/releases/tag/v1.0.2).
2. Start Raspberry Pi Imager from your applications. Click **App Options → Content Repository → Edit → Use custom file**.
3. Open **Downloads**, select `AV_Banger.rpi-imager-manifest` and click **Open**, then **Apply & Restart**.
4. When the device list appears, choose your Pi, **AV_Banger V1.0.2** and the spare card. Set your username, password and optional Wi-Fi and SSH settings. Imager downloads the image for you.
5. Write and verify the card. With the Pi powered off, insert the card and connect HDMI and the CoCo serial adapter. Power on and wait for **READY**.

**Empty device list or greyed-out Next?** If you double-clicked the manifest, repeat steps 2 and 3 from inside Imager. See the [step-by-step guide](docs/image/USER_SETUP.md#load-the-manifest-in-imager).

**Already on V1.0.1?** Back up your media and custom disks. Copy the [signed updater](https://github.com/nowhereman999/AV_Banger/releases/download/v1.0.2/avbanger-update.avb) to the top level of the AVBanger share. Wait for the transfer to finish, eject the share and reboot. Confirm **V1.0.2** on READY. The six CoCo disks are unchanged.

**Already using V1.0 or an RC?** Back up your media and custom disks and follow the fresh installation steps above. Those versions cannot verify signed updates.

## Start mirroring

Download and unzip the [six CoCo disks](https://github.com/nowhereman999/AV_Banger/releases/download/v1.0.2/AV_Banger-1.0.2-CoCo-disks.zip). Back up customized disks and unload the destination disk before copying the matching image to your CoCo storage.

| CoCo | Disk by RAM size | Run after mounting |
|---|---|---|
| 1 | M1R16.DSK, M1R32.DSK, M1R64.DSK | `RUN"MIRROR"` |
| 2 | M2R16.DSK, M2R64.DSK | `RUN"MIRROR"` |
| 3 | AVBMIR3.DSK | `RUN"AVBMIR3"` |

Try `PRINT "HELLO HDMI"` on the CoCo. To pair or test a Bluetooth remote, enter `RUN"PAIR"`.

## File sharing and future updates

File sharing starts off. To enable it, press **Ctrl+Alt+F3** on the Pi, sign in and choose **5 Network file sharing → Password protected**.

The fresh image needs no additional update. For future [signed application updates](docs/SIGNED_UPDATES.md), copy the newer `avbanger-update.avb` to the top level of the AVBanger share, wait for the copy to finish and reboot. Check the version on READY. [Linux maintenance](docs/SECURITY_MAINTENANCE.md) is separate.

## Development and licences

[Developer and AI handoff](AGENTS.md) · [Source inventory](docs/DISTRIBUTION.md) · [Third-party notices](docs/LICENSES.md)

AV_Banger project code is [GPL-2.0-or-later](LICENSE). Third-party files retain their own terms.

Code from FAAD2 is copyright (c) Nero AG, www.nero.com
