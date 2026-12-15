# AV_Banger V1.0.1

The Pi checks the release signature before unpacking any software update.
A signed release counter prevents replay and downgrade. The serial protocol
remains 1.4. See [signed updates](SIGNED_UPDATES.md) for the one-time migration.
File sharing starts disabled. Press Ctrl+Alt+F3 on the Pi keyboard or run
`sudo avb-config` over SSH. Option 5 enables password-protected or guest sharing.
The READY footer keeps the Pi model and RAM on the left and the version on the right.
The setup shortcut remains available. SMB addresses stay hidden while sharing is off.

Both installation paths display V1.0.1 on READY. The fresh image includes
the 21 reviewed Raspberry Pi OS package upgrades, including Samba security
fixes. The signed application update leaves Linux packages unchanged.
Follow the [maintenance procedure](SECURITY_MAINTENANCE.md) for existing
installations. V1.0 and earlier cards need a fresh image for signed updates.

The daemon and renderer run with tighter service permissions. The firewall
limits inbound connections, including incoming modem calls. See the
[maintenance procedure](SECURITY_MAINTENANCE.md) before changing network settings.
The updater now checks startup and restores backed-up application files after
a failure. Media checks limit PNG size, movie dimensions and FFmpeg inputs.
Verify the signed image inventory before flashing. Use a fresh card for migration.

## Verify after installation

Check READY for the expected version, then test audio before starting MIRROR.

```basic
PRINT #-2,"BASIC MODE"
PRINT #-2,"CHIP 201"
PRINT #-2,"STOP"
```

READY should stay visible. Start the mirror and run MIRTEST. For PAIR, replace your matching disk on
CoCo storage while unmounted. The Pi cannot update a separate card.

## Raspberry Pi 4 hardware defaults

V1.0.1 enables onboard Bluetooth on the Pi 4 serial device path missed
by the previous image. Upgrading can also clear a deliberate software block
on this adapter once. If you previously turned Bluetooth off, check your
setting after upgrading. Later changes are preserved. Pairing remains manual.

A local ALSA rule corrects a missing restore label only for the affected
alsa-utils file. The original package file and custom rules are preserved.
Reboot again after upgrading to load the corrected rule from startup.

On the tested Pi 4, wpa_supplicant reported unsupported frame registration
and bgscan signal monitoring. Wi-Fi reconnected and NetworkManager reported
signal strength. If your connection fails, check network status in setup.

## Local setup login

Sequence 7 removes the time limit for entering your Pi password in
Ctrl+Alt+F3 setup. Your password stays hidden while you type. Other consoles,
SSH and sudo keep their existing settings.

## Pair and test a Bluetooth remote

V1.0.1 adds `PAIR.BAS` to all six official mirror disks. The Pi updater
refreshes the disk images in the AVBanger share under `disks`. Back up any
custom disks first. Unload the disk on the CoCoSDC before copying the
matching image to your SD card or FlashAir.

Run `RUN"MIRROR"` on a CoCo 1 or 2 or `RUN"AVBMIR3"` on a CoCo 3.
Then enter `RUN"PAIR"`. Press **P** to scan, check the offered name and
press **Y** to accept or **N** to skip. A connected remote goes straight
to the button tester. **Q** returns to BASIC.

## Bluetooth remote Power button

BASIC can read Power as 116 through `REMOTE` on the NVIDIA
SHIELD Remote. The rule covers Bluetooth key devices with “remote” in
their name that Linux does not classify as full keyboards. Keyboard,
HDMI-CEC and physical Pi power controls keep their existing behavior.

**If a remote was connected during the update, reboot the Pi once more
before pressing Power.** Linux can keep watching an already connected
device until it reconnects. A fresh image includes the rules at first boot.
