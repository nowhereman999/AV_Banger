# AV_Banger V1.4.0

**Wi-Fi power save disabled by default.** Fresh V1.4.0 images install `/etc/NetworkManager/conf.d/99-avb-wifi-powersave-off.conf` (`wifi.powersave = 2`) so the Pi Wi-Fi radio stays awake and Samba and SSH remain immediately reachable while idle.

**Flash the fresh V1.4.0 SD image this time.** Signed updates from V1.3.0 cannot write files under `/etc/` or replace the independent boot supervisor `avb-recover`. Flashing a fresh V1.4.0 card installs both the Wi-Fi power-save fix and the updated updater and recovery tools. The V1.4.0 signed update package (`avbanger-update.avb`, sequence 13) carries no `/etc/` files so V1.3.0 installations can still upgrade cleanly, but they will not receive the Wi-Fi power-save file or the updated `avb-recover` without a fresh flash.

**Future system drop-in support.** `avb-update` and `avb-recover` now allow-list narrowly named `avb-*` drop-ins under `/etc/NetworkManager/conf.d/99-avb-*.conf`, `/etc/udev/rules.d/99-avb-*.rules`, and `/etc/modprobe.d/avb-*.conf` (while rejecting non-`avb-` files, symlinks, and path traversal). Future V1.4.1+/V1.5.0+ signed updates can ship system drop-ins directly to fresh V1.4.0+ installations.

**Opt-in fast serial links in `avbdrv1.asm`.** Assembly programmers can opt in to 57,600 baud on CoCo 2 (`AVB_LINK576 EQU 1`) or 115,200 baud 8N2 on CoCo 3 (`AVB_LINK115 EQU 1`) using `AVB_LINK_UP` / `AVB_LINK_DOWN` with no Pi daemon changes. Default builds (`AVB_LINK576=0`, `AVB_LINK115=0`) remain at 38,400 baud and are byte-identical to V1.3.0. See [coco/BUFFERS.md](../coco/BUFFERS.md). Local LWASM/MC6809/XRoar simulations passed; physical CoCo 2 and CoCo 3 verification is pending.

# AV_Banger V1.3.0

**Optional CoCo serial supplement.** [Optimized drivers and disks](SERIAL_6809.md) save space in the legacy 38,400-baud drivers, CoCo 2 and 3 high-speed helpers and BASIC reply reader. All twelve embedded BASIC readers are updated. The signed Pi image and update remain unchanged. The supplement passed emulator testing and awaits physical testing.

Printer debugging now defaults to off. Successful jobs keep only the PDF unless you enabled debugging. Saved settings still apply. Failed conversions keep the raw print file.

[Native serial controls](NATIVE_CONTROL.md) let 6809 programs reset the session, request shutdown or reboot, enter modem or printer mode and toggle printer debugging. Check CAPS3 bit $4000 at 38,400 baud. Existing BASIC commands are unchanged. The six official CoCo disks are unchanged from V1.2.0.

# AV_Banger V1.2.0

After updating the Pi, copy the matching disk from the AVBanger share’s disks folder to your CoCo storage while the disk is unmounted. Save any customized copy under a different name first. All six official disks have changed.

The [6809 driver](../coco/BUFFERS.md) adds counted and inline transmission,
optional assembler macros and a transmit-only build. The standard receiver
finishes on a complete frame. Existing applications must be reassembled
to use the new driver. The Pi wire protocol stays at 1.4.

The CoCo 3 MIRROR helper allows time for the USB adapter to change speed.
The Pi filters stray sound commands during MIRROR restarts and restores
38,400 baud after a silent USB wake signal that resembles 600-baud BASIC.
If the Pi restarts while the CoCo 3 is still running, run `RUN"AVBMIR3"`
again. The loader can now release its own stale printer hook and reconnect
when the old link fails to acknowledge shutdown. If another program has
changed the hook, the loader stops and displays `CHECK PRINTER HOOK`.

# AV_Banger V1.1.0

[SOUND](BASIC.md#sound-from-color-basic) adds background CoCo-style tones.
Try `PRINT #-2,"SOUND 89,15"` for one second. Eight tone voices have
independent queues, volume and pan and can play alongside PLAY and SFX.

Send `PRINT #-2,"PLAY T4O2L4CDEFGABO3C"` for a piano scale while BASIC
continues. [PLAY](BASIC.md#play-from-color-basic) supports eight voices,
General MIDI instruments, loops, synchronised starts, individual volume,
pan and stop controls, and surround placement through live MIDI bus 3.
Existing CoCo helpers work. The original BASIC PLAY keyword is unchanged.
The standalone examples are [PLAYDEMO.BAS](../coco/basic/PLAYDEMO.BAS)
and [SOUND.BAS](../coco/basic/SOUND.BAS).

The fresh image and signed update use sequence 10 and display V1.1.0 on READY.
The serial protocol stays at 1.4. Check CAPS3 masks
`1000` for PLAY and `2000` for SOUND (hex).
The six official mirror disks are unchanged. Both demos are separate source files.

# AV_Banger V1.0.2

Sequence 9 fixes a restart problem with the MosChip MCS7715 adapter.
If you power-cycle a CoCo 3 while connected at 115200 baud, AV_Banger
can recognize the initial 38400 VERSION request even when this adapter
loses the BREAK indication. The Pi 3 recovered on the first launch
after a CoCo-only power cycle in hardware testing. No game changes
or new CoCo disks are required.

V1.0.2 also adds a live minimap, a scrolling camera outline and colour-coded
contacts. Games can track up to 256 remembered positions without spending
sprite slots. One command sets a sprite’s position, artwork and minimap
colour. Games choose which sightings to retain under fog. See the
[capability check and packet layouts](VIDEO.md#overview-markers).

The Pi 3 and Pi 4 now initialize onboard Bluetooth independently. The first
upgrade can enable a previously blocked onboard Pi 3 radio once. If you
prefer it off, disable it again after the upgrade. Subsequent boots respect
your choice.

Use the signed updater on V1.0.1 or a fresh image for V1.0 and earlier.
Both paths use V1.0.2 on READY. The six official CoCo disks are unchanged.
Game assets are supplied separately. This application update leaves
Raspberry Pi OS packages unchanged.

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
