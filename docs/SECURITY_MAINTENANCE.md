# AV_Banger Linux maintenance

The appliance is designed for offline use. The image masks the automatic APT timers.
An AV_Banger software update replaces application files only. It does not update
Linux, firmware, OpenSSL, Samba or FFmpeg. The initial card image is the trust anchor.
Use a trusted network. Keep the Pi offline when network access is unnecessary.

## Owner checklist

Once a month and whenever a relevant security advisory appears, back up the card
and media. Check the project's release page and the Raspberry Pi OS update guide.
Keep the working card intact and use a spare for system upgrades. Never upgrade
during a performance. For an online review on the spare with writable root,
use a local Pi console or an authenticated SSH session.

```sh
df -h / /sbdata
sudo apt update
apt list --upgradable
apt-get -s full-upgrade
```

Review proposed removals and disk usage. If space is tight, essential packages
would be removed, or a distribution change is involved, use a maintained fresh
image instead. When ready run `sudo apt full-upgrade` interactively, review
the final prompt and reboot. Use the configured authenticated repositories.
Do not disable signature checks or use rpi-update for routine maintenance.
An AV_Banger rollback cannot undo an OS change. Restore the backup card if needed.

After reboot check `systemctl --failed`, `sudo nft list table inet avb_guard`,
`systemctl is-enabled smbd ssh`, and the selected sharing mode. Check READY,
MIRTEST, MIDI, movies, shutdown and the F3 menu. Ensure the firewall is present
and sharing stays off if disabled. Keep the old card until those checks pass.

## Maintainer checklist

Review Debian and Raspberry Pi security notices monthly and promptly triage
critical issues. Build from a clean patched base for OS fixes. Verify package
versions, refresh matching source archives, review notices, and inspect for
private data. Repeat clean-boot, network, audio and rollback tests on Pi hardware.
Record the date, package inventory, outstanding issues and hardware results.
Publish a new version and sequence only after qualification. A derivative image
using an earlier root needs the same review before public release.

The packaged nftables policy permits loopback, return traffic, ICMP, DHCP and
private or link-local SSH, SMB and mDNS. It blocks IP forwarding and unsolicited
connections on other ports. It does not enable a service. Public IPv6 clients,
custom SSH ports and incoming modem calls require deliberate firewall changes
from a local console. Outgoing modem calls remain available. Plain Telnet cannot
protect credentials. Never forward SSH or SMB from an Internet router.

See [Raspberry Pi OS maintenance](https://www.raspberrypi.com/documentation/computers/os.html)
and the [Debian security tracker](https://security-tracker.debian.org/tracker/).
