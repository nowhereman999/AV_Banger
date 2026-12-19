#!/bin/bash
# GPL-2.0-or-later. Install into the disposable Linux image root, never the host.
set -euo pipefail
runtime=/usr/share/avbanger/image
install -d /usr/local/libexec /etc/modprobe.d
install -m755 "$runtime/avb-load-wifi" /usr/local/libexec/avb-load-wifi
install -m644 "$runtime/avb-wifi.conf" /etc/modprobe.d/avb-wifi.conf
install -d /etc/NetworkManager/conf.d
install -m644 "$runtime/avb-wifi-powersave.conf" /etc/NetworkManager/conf.d/99-avb-wifi-powersave-off.conf
[[ -f "$runtime/avb-expand" && -x /opt/avbanger/avbangerd ]]
install -m755 "$runtime/avb-init-banner" /usr/share/initramfs-tools/scripts/init-top/avb-boot-start
install -m755 "$runtime/avb-expand" /usr/share/initramfs-tools/scripts/local-premount/avb-expand
install -m755 "$runtime/avb-expand-hook" /etc/initramfs-tools/hooks/avb-expand
# Replace stock partition-only and online growth with the offline checked sequence.
rm -f /usr/share/initramfs-tools/scripts/local-premount/resize_early
systemctl disable rpi-resize.service || true
systemctl mask rpi-resize.service systemd-growfs-root.service
install -m755 "$runtime/avb-setup" /usr/local/libexec/avb-setup
install -m755 "$runtime/avb-imager-firstboot" /usr/local/libexec/avb-imager-firstboot
# Imager's systemd format invokes /boot/firstrun.sh; FAT is at /boot/firmware.
install -m755 "$runtime/avb-imager-launch" /boot/firstrun.sh
# Stock imager_fixup redirects around our validator and removes all systemd.*
# settings. Replace it before update-initramfs builds every supported kernel.
install -m755 "$runtime/avb-imager-fixup" /usr/share/initramfs-tools/scripts/local-bottom/imager_fixup
install -m644 "$runtime/avb-setup.service" /etc/systemd/system/avb-setup.service
install -d /etc/systemd/system/userconfig.service.d /etc/systemd/system/getty@tty1.service.d
cat > /etc/systemd/system/userconfig.service.d/avb-console.conf <<'UNIT'
[Unit]
Before=avb-setup.service
[Service]
StandardInput=tty
StandardOutput=tty
StandardError=tty
TTYPath=/dev/tty1
TimeoutStartSec=infinity
UNIT
cat > /etc/systemd/system/getty@tty1.service.d/avb-setup.conf <<'UNIT'
[Unit]
After=avb-setup.service
UNIT
for service in cocomixer avbvideo; do
 install -d "/etc/systemd/system/$service.service.d"
 cat > "/etc/systemd/system/$service.service.d/avb-setup.conf" <<'UNIT'
[Unit]
Requires=avb-setup.service
After=avb-setup.service
UNIT
done
systemctl enable avb-setup.service
python3 - <<'PY'
from pathlib import Path
p=Path('/boot/firmware/cmdline.txt')
tokens=[t for t in p.read_text().split() if t not in ('quiet','resize','avb.expand=1','systemd.mask=avbvideo.service') and not t.startswith(('loglevel=','systemd.show_status=','fbcon='))]
# Keep explicit initramfs progress, double-size legible font, and no PID1 dialog overwrite.
tokens+=['avb.expand=1','fbcon=font:TER16x32','loglevel=4','systemd.show_status=0']
p.write_text(' '.join(tokens)+'\n')
PY
rm -f /var/lib/avbanger/imager-ready /var/lib/avbanger/setup-ready /boot/firmware/avb-storage-ready.txt
