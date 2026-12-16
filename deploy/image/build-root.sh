#!/bin/bash
# GPL-2.0-or-later. Runs ONLY in pi-gen's disposable chroot.
set -euo pipefail
[[ $(uname -s) == Linux && -f /opt/avb-build/Makefile && -f /opt/avb-build/SOURCE_REVISION ]]
[[ $(dpkg --print-architecture) == arm64 ]] || { echo 'ARM64 rootfs required'; exit 1; }
export DEBIAN_FRONTEND=noninteractive
# A resumed prototype may already have upstream stage0's header packages.
# Remove them before recording manual packages so their compiler dependencies
# can be collected by the final autoremove after the application build.
dpkg-query -W -f='${db:Status-Abbrev} ${binary:Package}\n' 'linux-headers-*' 2>/dev/null | \
 awk '$1 == "ii" {print $2}' > /tmp/avb-kernel-headers || true
if [[ -s /tmp/avb-kernel-headers ]]; then
 xargs -r apt-get purge -y -- < /tmp/avb-kernel-headers
fi
apt-mark showmanual > /tmp/avb-before-manual
apt-get update
apt-get install -y --no-install-recommends build-essential cmake pkg-config git curl nftables openssl python3 \
 zlib1g-dev libasound2-dev libsndfile1-dev libglib2.0-dev libsystemd-dev \
 libsidplayfp-dev libopenmpt-dev libgme-dev libadplug-dev libbinio-dev \
 libsdl2-dev libpng-dev libavformat-dev libavcodec-dev libavutil-dev libswscale-dev libswresample-dev alsa-utils flite libegl1 libgles2 libgbm1 libgl1-mesa-dri samba samba-vfs-modules avahi-daemon exfatprogs
cd /opt/avb-build
JOBS=2 tools/build_fluidsynth.sh
bash tools/build_mdx.sh
make -j2 avbangerd avbvideo avbctl
# Exercise the exact compiled output writer without opening an audio device.
gcc -std=gnu11 -O2 -ffunction-sections -fdata-sections tools/test_output_writer.c \
 -Wl,--gc-sections -lasound -lpthread -o /tmp/avb-test-output-writer
install -d /usr/share/avbanger
for mode in partial interrupted recover burst pacing; do
 /tmp/avb-test-output-writer "$mode"
done | tee /usr/share/avbanger/OUTPUT_WRITER_TESTS.txt
rm /tmp/avb-test-output-writer
install -d /opt/avbanger/deps/fluidsynth/lib /usr/share/avbanger/licenses /usr/local/libexec
install -m755 avbangerd build/avbvideo avbctl /opt/avbanger/
cp -a deps/fluidsynth/lib/libfluidsynth.so* /opt/avbanger/deps/fluidsynth/lib/
# The daemon RPATH already includes $ORIGIN/deps/fluidsynth/lib.
ldd /opt/avbanger/avbangerd | tee /tmp/avb-ldd
! grep -q 'not found' /tmp/avb-ldd
cp SOURCE_REVISION /usr/share/avbanger/
cp deps/mdxmini/share/doc/COPYING /usr/share/avbanger/licenses/mdxmini.txt
cp deps/mdxmini/share/doc/AUTHORS /usr/share/avbanger/licenses/mdxmini-authors.txt
cp src/vendor/ymfm/LICENSE /usr/share/avbanger/licenses/ymfm.txt
cp docs/LICENSES.md /usr/share/avbanger/licenses/AV_Banger.txt
cp assets/fonts/mirror-terminal/OFL.txt /usr/share/avbanger/licenses/mirror-font-OFL.txt
getent passwd avb >/dev/null || useradd --system --home-dir /var/lib/avbanger --create-home --shell /usr/sbin/nologin avb
for group in audio dialout input video render; do usermod -a -G "$group" avb; done
install -d /sbdata/{sfx,music,songs,chip,soundfonts,video,pic,grab,save,modem,print,games,movies}
install -d /usr/share/avbanger/sbdata-seed/{sfx,music,songs,chip,soundfonts,video,pic,grab,save,modem,print,games,movies}
python3 tools/make_sfxlib.py /usr/share/avbanger/sbdata-seed/sfx
python3 tools/fetch_free_banks.py --dir /usr/share/avbanger/sbdata-seed/soundfonts --only GENUSER
# Only generated CC0 demo media; never copy a developer's /sbdata or home directory.
python3 tools/make_demo_media.py /usr/share/avbanger/sbdata-seed
python3 games/meteor/make_assets.py /usr/share/avbanger/sbdata-seed
rm -f /usr/share/avbanger/sbdata-seed/preview.png
cp -a /usr/share/avbanger/sbdata-seed/. /sbdata/
chown -R avb:avb /sbdata /var/lib/avbanger
runtime=/usr/share/avbanger/image
install -m755 "$runtime"/avb-{usb-watch,bootlog,identity,launch,edid-recovery,sbdata-seed,boot-banner} /usr/local/libexec/
install -m755 "$runtime/avb-power" /usr/local/sbin/
install -m755 "$runtime/avb-ro-root" /usr/local/sbin/
install -d -m755 /etc/avb-update
openssl pkey -pubin -in "$runtime/update-signing.pub" -noout
install -m644 "$runtime/update-signing.pub" /etc/avb-update/
install -m644 "$runtime/update-sequence" /etc/avb-update/sequence
install -m755 "$runtime/avb-recover" /usr/local/libexec/
install -m755 "$runtime/avb-update" /usr/local/sbin/
# Preseed the onboard radio and matching udev rule before the first boot.
python3 - <<'HARDWARE'
from pathlib import Path
import runpy
api = runpy.run_path('/usr/local/sbin/avb-update')
root = Path('/')
api['onboard_radios'](root, building=True)
api['alsa_restore'](root)
api['remote_power'](root)
HARDWARE
install -m644 "$runtime/avb-firewall.nft" /etc/avb-firewall.nft
install -m755 "$runtime/avb-status" /usr/local/bin/
install -m644 "$runtime"/*.service /etc/systemd/system/
cat "$runtime/boot-config.txt" >> /boot/firmware/config.txt
# Preserve root/PARTUUID/initramfs settings. Drop only serial console; USB is default.
python3 - <<'PY'
from pathlib import Path
p=Path('/boot/firmware/cmdline.txt')
tokens=[t for t in p.read_text().split() if not t.startswith(('console=serial','console=ttyAMA','console=ttyS'))]
for t in ['quiet','loglevel=3']:
 if t not in tokens:tokens.append(t)
p.write_text(' '.join(tokens)+'\n')
PY
bash "$runtime/install-firstboot.sh"
bash "$runtime/install-sharing-console.sh"
systemctl enable avb-update-health.service avb-firewall.service avb-usb-watch.service avb-bootlog.service avb-identity.service avb-sbdata-seed.service avb-updater.service cocomixer.service avbvideo.service avb-edid-recovery.service
systemctl mask NetworkManager-wait-online.service apt-daily.timer apt-daily-upgrade.timer
# Keep Bluetooth functionality, but never put discovery or networking ahead of audio.
install -d /etc/systemd/system/bluetooth.service.d
printf '[Unit]\nAfter=cocomixer.service\n' > /etc/systemd/system/bluetooth.service.d/avb-order.conf
# Keep runtime library packages; remove temporary compilers/headers and unused deps.
python3 - <<'PY' > /tmp/avb-runtime-packages
import subprocess,os
# SDL loads EGL/GLES/GBM and Mesa drivers dynamically; ldd cannot discover these.
packages={'nftables','openssl','samba','samba-vfs-modules','avahi-daemon','exfatprogs','alsa-utils','flite','python3','libegl1','libgles2','libgbm1','libgl1-mesa-dri'}
for executable in ['/opt/avbanger/avbangerd','/opt/avbanger/avbvideo','/opt/avbanger/avbctl','/opt/avbanger/deps/fluidsynth/lib/libfluidsynth.so']:
 output=subprocess.check_output(['ldd',executable],text=True)
 if 'not found' in output:raise SystemExit(output)
 for line in output.splitlines():
  fields=line.split();paths=[x for x in fields if x.startswith('/')]
  for path in paths:
   if path.startswith('/opt/avbanger/'):continue
   owners=subprocess.run(['dpkg-query','-S',os.path.realpath(path)],capture_output=True,text=True)
   if owners.returncode:
    owners=subprocess.run(['dpkg-query','-S',path],capture_output=True,text=True)
   if owners.returncode:raise SystemExit('Cannot identify runtime library: '+path)
   packages.update(l.rsplit(': ',1)[0] for l in owners.stdout.splitlines())
print('\n'.join(sorted(packages)))
PY
apt-mark showmanual > /tmp/avb-after-manual
comm -13 <(sort /tmp/avb-before-manual) <(sort /tmp/avb-after-manual) | xargs -r apt-mark auto
xargs -r apt-mark manual < /tmp/avb-runtime-packages
# Automatic marking alone can retain toolchains through recommendation chains.
# Explicitly purge installed build packages, including those inherited from a base.
dpkg-query -W -f='${db:Status-Abbrev} ${binary:Package}\n' | \
 python3 tools/image/build_packages.py > /tmp/avb-build-packages
xargs -r apt-get purge -y -- < /tmp/avb-build-packages
apt-get autoremove -y --purge
# Fail the build rather than silently shipping a toolchain again.
dpkg-query -W -f='${db:Status-Abbrev} ${binary:Package}\n' | \
 python3 tools/image/build_packages.py > /tmp/avb-build-packages-left
[[ ! -s /tmp/avb-build-packages-left ]] || { cat /tmp/avb-build-packages-left; exit 1; }
while read -r package; do
 [[ $(dpkg-query -W -f='${Status}' "$package") == 'install ok installed' ]]
done < /tmp/avb-runtime-packages
# Check libraries loaded by SDL at runtime as well as direct dependencies.
python3 - <<'CHECK_LIBS'
import ctypes
for library in ['libEGL.so.1','libGLESv2.so.2','libgbm.so.1']:
 ctypes.CDLL(library)
CHECK_LIBS
apt-get clean
for executable in /opt/avbanger/avbangerd /opt/avbanger/avbvideo /opt/avbanger/avbctl; do
 ldd "$executable" | tee /tmp/avb-final-ldd
 ! grep -q 'not found' /tmp/avb-final-ldd
done
# No private identity is allowed in an exported image.
# Samba creates a fresh machine SID/database on each installed Pi.
find /var/lib/samba -type f \( -name "*.tdb" -o -name "*.ldb" \) -delete
rm -f /etc/ssh/ssh_host_* /var/lib/avbanger/identity-ready
truncate -s0 /etc/machine-id
ln -sfn /etc/machine-id /var/lib/dbus/machine-id
rm -rf /var/lib/bluetooth/* /var/lib/NetworkManager/*lease* /var/log/*
# Explicit prototype: do not silently enable overlayroot before persistence is tested.
printf 'prototype\nrootfs=writable\nusb_modules=stock-unqualified\n' > /usr/share/avbanger/IMAGE_STATUS
find /lib/modules -mindepth 1 -maxdepth 1 -type d -printf '%f\n' > /usr/share/avbanger/KERNELS
systemctl list-unit-files --state=enabled --no-pager > /usr/share/avbanger/ENABLED_UNITS
# Inventory for size and package review; never silently call the prototype a release.
dpkg-query -W -f='${Package}\t${Version}\t${Installed-Size}\n' > /usr/share/avbanger/PACKAGES.tsv
rm -rf /opt/avb-build
