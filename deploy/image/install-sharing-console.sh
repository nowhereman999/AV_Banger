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
install -m755 "$runtime/avb-config" /usr/local/sbin/
install -m755 "$runtime/avb-sharing" /usr/local/libexec/
install -m644 "$runtime/avb-login.sh" /etc/profile.d/avb-login.sh
install -m644 "$runtime/avb-local-setup.service" /etc/systemd/system/
install -m644 "$runtime/avb-local-setup.issue" /etc/
systemctl mask autovt@tty3.service
# No share definition, advertisement or running file server on fresh cards.
sed '/^\[AVBanger\]/,$d' "$runtime/avb-smb.conf" > /etc/samba/smb.conf
rm -f /etc/avahi/services/avb-smb.service
systemctl disable smbd.service
if [[ -d /run/systemd/system ]] && ! systemd-detect-virt --chroot; then
 systemctl stop smbd.service
fi
cat > /etc/systemd/system/smbd.service.d/avb.conf <<'UNIT'
[Unit]
After=avb-identity.service cocomixer.service
RequiresMountsFor=/sbdata
[Service]
ExecStartPost=/usr/bin/touch /run/avb-smb-active
ExecStopPost=/usr/bin/rm -f /run/avb-smb-active
Nice=10
IOSchedulingClass=best-effort
IOSchedulingPriority=7
UNIT
testparm -s >/dev/null
systemctl enable avahi-daemon.service avb-console-keys.service getty@tty2.service
systemctl disable nmbd.service samba-ad-dc.service 2>/dev/null || true
