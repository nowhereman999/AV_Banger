# AV_Banger V1.4.0

Give your Tandy Color Computer an HDMI display and sound engine with a Raspberry Pi. Write BASIC on the CoCo and let the Pi handle text mirroring, graphics, sprites, movies, music and sound effects.

[User & programmer manual (PDF, edition 19)](https://github.com/nowhereman999/AV_Banger/releases/download/v1.4.0/AV_Banger-V1.4.0-Ed19-Manual.pdf) · [Example programs](https://github.com/nowhereman999/AV_Banger/releases/download/v1.4.0/AV_Banger-V1.4.0-Ed19-Examples.zip) · [Manual source kit](https://github.com/nowhereman999/AV_Banger/releases/download/v1.4.0/AV_Banger-V1.4.0-Ed19-Manual-source.zip)

**Optional CoCo update** · [Smaller 6809 serial drivers and rebuilt disks](docs/SERIAL_6809.md) for V1.3.0. No Pi update is needed.

**New in V1.4.0** — Fresh images disable Wi-Fi power save (`/etc/NetworkManager/conf.d/99-avb-wifi-powersave-off.conf`) so Samba and SSH stay immediately reachable while idle, and prepare `avb-update` / `avb-recover` for future `avb-*` `/etc` drop-ins. `avbdrv1.asm` also adds opt-in 57,600 (CoCo 2) and 115,200 (CoCo 3) links (see [coco/BUFFERS.md](coco/BUFFERS.md)). Flash the fresh V1.4.0 image to get the Wi-Fi fix and updated recovery.

**[Setup guide](docs/image/USER_SETUP.md)** · [BASIC commands](docs/BASIC.md) · [Video](docs/VIDEO.md) · [Release notes](docs/RELEASE_NOTES.md)

## Try WAV, MIDI and chip music

The Pi image includes all three versions of **AVB Sunrise**. You can also [download the demo files](demo_media/).

Once the Pi shows **READY**, enter `PRINT #-2,"BASIC MODE"` once at the CoCo BASIC prompt. Skip this step if MIRROR is already running.

| Listen to | Type on the CoCo |
| --- | --- |
| WAV recording | `PRINT #-2,"MUSIC 201"` |
| MIDI performance | `PRINT #-2,"SONG 201"` |
| VGM chip tune | `PRINT #-2,"CHIP 201"` |

To hear one version at a time, enter `PRINT #-2,"STOP"` before trying the next.

### Play your own notes

AV_Banger supports background [PLAY](docs/BASIC.md#play-from-color-basic) and
[SOUND](docs/BASIC.md#sound-from-color-basic) commands. Try a scale while BASIC keeps running.

```basic
PRINT #-2,"PLAY T4O2L4CDEFGABO3C"
```

See [PLAYDEMO.BAS](coco/basic/PLAYDEMO.BAS) and [SOUND.BAS](coco/basic/SOUND.BAS) for standalone examples.

## Install V1.4.0 on a Raspberry Pi

Use a spare microSD card of **16 GB or larger**. Writing the image erases the selected card. The same image targets Pi 3, 4 and 5. Both installation paths were tested on Pi 4. PLAY and SOUND also passed on a Pi 3 development build. Pi 5 still needs hardware testing.

1. Download the [Raspberry Pi Imager manifest](https://github.com/nowhereman999/AV_Banger/releases/download/v1.4.0/AV_Banger.rpi-imager-manifest). Follow the [verification guide](docs/SIGNED_UPDATES.md#verify-the-initial-image) with the files from the [V1.4.0 release](https://github.com/nowhereman999/AV_Banger/releases/tag/v1.4.0).
2. Start Raspberry Pi Imager from your applications. Click **App Options → Content Repository → Edit → Use custom file**.
3. Open **Downloads**, select `AV_Banger.rpi-imager-manifest` and click **Open**, then **Apply & Restart**.
4. When the device list appears, choose your Pi, **AV_Banger V1.4.0** and the spare card. Set your username, password and optional Wi-Fi and SSH settings. Imager downloads the image for you.
5. Write and verify the card. With the Pi powered off, insert the card and connect HDMI and the CoCo serial adapter. Power on and wait for **READY**.

**Empty device list or greyed-out Next?** If you double-clicked the manifest, repeat steps 2 and 3 from inside Imager. See the [step-by-step guide](docs/image/USER_SETUP.md#load-the-manifest-in-imager).

## Start mirroring

Download and unzip the [six CoCo disks](https://github.com/nowhereman999/AV_Banger/releases/download/v1.4.0/AV_Banger-1.4.0-CoCo-disks.zip). Back up customized disks and unload the destination disk before copying the matching image to your CoCo storage.

| CoCo | Disk by RAM size | Run after mounting |
|---|---|---|
| 1 | M1R16.DSK, M1R32.DSK, M1R64.DSK | `RUN"MIRROR"` |
| 2 | M2R16.DSK, M2R64.DSK | `RUN"MIRROR"` |
| 3 | AVBMIR3.DSK | `RUN"AVBMIR3"` |

Try `PRINT "HELLO HDMI"` on the CoCo. To pair or test a Bluetooth remote, enter `RUN"PAIR"`.

## File sharing and future updates

File sharing starts off. To enable it, press **Ctrl+Alt+F3** on the Pi, sign in and choose **5 Network file sharing → Password protected**.

Flash a fresh V1.4.0 card to get the Wi-Fi power-save fix and updated `avb-recover` (signed updates from V1.3.0 cannot write `/etc/` or replace `avb-recover`). If you only want the application update on an existing [signed installation](docs/SIGNED_UPDATES.md), copy the [signed updater](https://github.com/nowhereman999/AV_Banger/releases/download/v1.4.0/avbanger-update.avb) to the top level of the AVBanger share, wait for the copy to finish, eject the share and reboot. Check for **V1.4.0** on READY. Already using the V1.2.0 disks? Keep them. For older disks, save any custom copies and replace the matching disk while it is unmounted. [Linux maintenance](docs/SECURITY_MAINTENANCE.md) is separate.

## Development and licences

[Developer and AI handoff](AGENTS.md) · [Source inventory](docs/DISTRIBUTION.md) · [Third-party notices](docs/LICENSES.md)

Coding agents such as Codex, Claude Code, and Cursor read `AGENTS.md` automatically when pointed at this repository. If you use another AI model in chat, attach or paste `AGENTS.md` (along with `coco/BUFFERS.md` for 6809 assembly or `docs/VIDEO.md` / `docs/PROTOCOL_V1.md` for new features) so it follows the wire protocol, test suites, and hardware timing rules.

AV_Banger project code is [GPL-2.0-or-later](LICENSE). Third-party files retain their own terms.

Code from FAAD2 is copyright (c) Nero AG, www.nero.com
