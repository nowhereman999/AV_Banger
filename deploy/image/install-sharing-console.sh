#!/bin/bash
# GPL-2.0-or-later. Image chroot or live install after runtime packages exist.
set -euo pipefail
runtime=${1:-/usr/share/avbanger/image}
getent passwd avb >/dev/null
[[ -d /sbdata ]]
install -d /usr/local/libexec /usr/local/sbin /etc/samba /etc/avahi/services /etc/systemd/system/smbd.service.d
install -m755 "$runtime/avb-console-keys" /usr/local/libexec/
install -m755 "$runtime/avb-display" /usr/local/sbin/
install -m644 "$runtime/avb-console-keys.service" /etc/systemd/system/
if [[ -f /etc/samba/smb.conf && ! -e /etc/samba/smb.conf.pre-avb ]]; then cp -a /etc/samba/smb.conf /etc/samba/smb.conf.pre-avb; fi
install -m644 "$runtime/avb-smb.conf" /etc/samba/smb.conf
install -m644 "$runtime/avb-smb.service.xml" /etc/avahi/services/avb-smb.service
cat > /etc/systemd/system/smbd.service.d/avb.conf <<'UNIT'
[Unit]
After=avb-identity.service cocomixer.service
RequiresMountsFor=/sbdata
[Service]
Nice=10
IOSchedulingClass=best-effort
IOSchedulingPriority=7
UNIT
testparm -s >/dev/null
systemctl enable smbd.service avahi-daemon.service avb-console-keys.service getty@tty2.service
systemctl disable nmbd.service samba-ad-dc.service 2>/dev/null || true
