# AV_Banger V1.0

The product version is V1.0. The CoCo serial protocol stays at 1.4.

## Audio migration in this source revision

The register player now uses AV_Banger code and BSD-licensed ymfm.
Upgrading replaces the daemon that contained libvgm. The old engine
remains in the previous daemon saved for rollback. Rolling back restores
that engine. Older update archives may also contain it. Use a fresh card
if you need a system without those backups. See docs/PROTOCOL_V1.md
in the source for supported chips and format limits.

## What changes from RC12

The lower left of READY shows the Pi model and installed RAM.
The READY screen stays visible while music or sound effects play. The
Pi keeps showing the display, audio, network and serial status. A movie,
graphics or the text mirror takes over the screen. The six RC12 mirror
disks are unchanged. Separate showcase disks are excluded.

## Install and verify

For a fresh card, follow the setup guide. For an existing working RC3
through RC12 system with writable root, back up the card and any
customized disks. The withdrawn original RC6 requires a boot permissions
repair or a fresh card. Use only packages from a trusted source.

1. Verify the SHA-256 checksum. Remove older pending updates.
2. Copy avbanger-update.tar.gz to the root of AVBANGER and reboot once.
3. Check UPDATE_RESULT.txt for SUCCESS, 20261214-v1.0 and 42 updated files.
4. Before starting MIRROR, try the following on the CoCo.

```basic
PRINT #-2,"BASIC MODE"
PRINT #-2,"CHIP 201"
PRINT #-2,"STOP"
```

READY should stay visible. Start the mirror and run MIRTEST. Owners
upgrading a CoCo 3 from before RC11 should replace AVBMIR3.DSK on
their CoCo storage while unmounted. The Pi cannot update a separate card.

Use a trusted network only. The guest share allows writes and the
updater accepts local archives. A fresh installation and a direct
upgrade from RC11 both passed hardware testing. Pi 5 remains unverified.
