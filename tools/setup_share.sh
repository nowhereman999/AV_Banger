#!/bin/bash
# setup_share.sh - AV_Banger network file share (Samba guest share + Bonjour/mDNS + Windows WS-Discovery).
# GPL-2.0-or-later. Run on the Pi as a user with sudo:
#   sudo tools/setup_share.sh [--name AVBanger] [--path /sbdata] [--no-hostname]   set up (or update) the share
#   sudo tools/setup_share.sh --off                                                 turn sharing off (packages stay)
# What it does:
#   * hostname -> NAME (avbanger.local on the network), /etc/hosts 127.0.1.1 line, cloud-init told to keep it
#   * apt installs samba, wsdd2 (Windows 10/11 "Network"), avahi-daemon (Mac Finder / Linux file managers)
#   * /etc/samba/smb.conf: one share NAME at PATH, NO PASSWORD (guest), writable, files owned by the Pi user;
#     backups, logs, test folders and deployment notes in PATH are hidden and unreachable (veto files)
#   * smbd/nmbd/wsdd2 run at nice 10 / low I/O priority so AV_Banger's audio always comes first
#   * smbd waits for sb-data.service (the /sbdata mount) when that service exists
# On a locked Pi (overlayroot: / is a tmpfs overlay over /media/root-ro) every file is written to the real
# SD card (/media/root-ro) and apt runs in a chroot there; reboot afterwards. On a normal Pi it applies live.
# WARNING: anyone on the home network can read, change and delete everything in the share.
set -euo pipefail
NAME=AVBanger; SHARE_PATH=/sbdata; OFF=0; SETHOST=1
while [ $# -gt 0 ]; do
  case "$1" in
    --name) NAME="$2"; shift 2;; --path) SHARE_PATH="$2"; shift 2;;
    --off) OFF=1; shift;; --no-hostname) SETHOST=0; shift;;
    -h|--help) sed -n 2,20p "$0"; exit 0;; *) echo "unknown option $1" >&2; exit 2;;
  esac
done
[ "$(id -u)" = 0 ] || { echo "run with sudo" >&2; exit 1; }
echo "$NAME" | grep -Eq '^[A-Za-z][A-Za-z0-9-]{0,14}$' || { echo "name: letters, digits, '-' only, max 15 (NetBIOS)" >&2; exit 2; }
PIUSER=${SUDO_USER:-$(getent passwd 1000 | cut -d: -f1)}
NB=$(echo "$NAME" | tr a-z A-Z)

ROOT=/; LOCKED=0
if mountpoint -q /media/root-ro && [ "$(findmnt -no FSTYPE /)" = overlay ]; then ROOT=/media/root-ro; LOCKED=1; fi
R() { echo "${ROOT%/}$1"; }
cleanup() {
  if [ $LOCKED = 1 ]; then
    rm -f "$(R /usr/sbin/policy-rc.d)"
    mountpoint -q "$(R /etc/resolv.conf)" && umount "$(R /etc/resolv.conf)" || true
    for m in run sys proc dev/pts dev; do mountpoint -q "$(R /$m)" && umount -l "$(R /$m)" || true; done
    # bind-only read-only remount, as sb-data-mount does: the SD card itself stays writable for /sbdata
    sync; mount -o remount,bind,ro /media/root-ro 2>/dev/null || echo "note: /media/root-ro stays rw until the reboot"
  fi
}
if [ $LOCKED = 1 ]; then
  mount -o remount,rw /media/root-ro; trap cleanup EXIT
  echo "locked Pi (overlayroot): writing to the SD card at $ROOT; reboot afterwards"
fi
inroot() { if [ $LOCKED = 1 ]; then chroot "$ROOT" "$@"; else "$@"; fi; }

if [ $OFF = 1 ]; then
  inroot systemctl disable smbd nmbd wsdd2 2>/dev/null || true
  rm -f "$(R /etc/avahi/services/smb.service)"
  [ $LOCKED = 1 ] || { systemctl stop smbd nmbd wsdd2 2>/dev/null || true; systemctl reload avahi-daemon 2>/dev/null || true; }
  echo "sharing off (packages and smb.conf kept; run without --off to turn it on again)"; exit 0
fi

[ -d "$(R "$SHARE_PATH")" ] || { echo "$SHARE_PATH does not exist" >&2; exit 2; }
avail=$(df -Pm "$(R /)" | awk 'NR==2{print $4}')
[ "$avail" -gt 200 ] || { echo "only ${avail} MB free on the root partition (need ~200)" >&2; exit 1; }

# --- packages (in a chroot of the SD card when locked; services are not started there)
if [ $LOCKED = 1 ]; then
  for m in dev dev/pts proc sys run; do mount --bind /$m "$(R /$m)"; done
  [ -f /etc/resolv.conf ] && [ -f "$(R /etc/resolv.conf)" ] && mount --bind /etc/resolv.conf "$(R /etc/resolv.conf)"   # live DNS for apt
  printf '#!/bin/sh\nexit 101\n' > "$(R /usr/sbin/policy-rc.d)"; chmod 755 "$(R /usr/sbin/policy-rc.d)"
fi
inroot env DEBIAN_FRONTEND=noninteractive nice -n 19 ionice -c3 apt-get update -q
inroot env DEBIAN_FRONTEND=noninteractive nice -n 19 ionice -c3 apt-get install -y -q --no-install-recommends \
  -o Dpkg::Options::=--force-confdef -o Dpkg::Options::=--force-confold samba wsdd2 avahi-daemon

# --- hostname
if [ $SETHOST = 1 ]; then
  echo "$NAME" > "$(R /etc/hostname)"
  if grep -q '^127\.0\.1\.1' "$(R /etc/hosts)"; then sed -i "s/^127\.0\.1\.1.*/127.0.1.1\t$NAME/" "$(R /etc/hosts)"
  else printf '127.0.1.1\t%s\n' "$NAME" >> "$(R /etc/hosts)"; fi
  if [ -d "$(R /etc/cloud/cloud.cfg.d)" ]; then
    printf '# AV_Banger (tools/setup_share.sh): keep the hostname %s\npreserve_hostname: true\n' "$NAME" > "$(R /etc/cloud/cloud.cfg.d/99-avbanger-hostname.cfg)"
  fi
  [ $LOCKED = 1 ] || hostnamectl set-hostname "$NAME" 2>/dev/null || hostname "$NAME"
fi

# --- smb.conf
[ -f "$(R /etc/samba/smb.conf.dist)" ] || cp -a "$(R /etc/samba/smb.conf)" "$(R /etc/samba/smb.conf.dist)"
cat > "$(R /etc/samba/smb.conf)" <<CONF
# AV_Banger network share - written by tools/setup_share.sh (original: smb.conf.dist)
# NO PASSWORD: anyone on the home network can read, change and delete files in [$NAME].
[global]
   workgroup = WORKGROUP
   netbios name = $NB
   server string = AV_Banger
   server role = standalone server
   map to guest = Bad User
   guest account = nobody
   usershare allow guests = no
   server min protocol = SMB2_02
   load printers = no
   printing = bsd
   printcap name = /dev/null
   disable spoolss = yes
   log file = /var/log/samba/log.%m
   max log size = 1000
   log level = 1
   logging = file
   # macOS: Time-Machine-free Apple extensions, metadata in xattrs (no ._ files on the Pi)
   vfs objects = fruit streams_xattr
   fruit:metadata = stream
   fruit:model = MacSamba
   fruit:posix_rename = yes
   fruit:veto_appledouble = no
   fruit:nfs_aces = no
   fruit:wipe_intentionally_left_blank_rfork = yes
   fruit:delete_empty_adfiles = yes

[$NAME]
   comment = AV_Banger sounds, music, songs and video
   path = $SHARE_PATH
   browseable = yes
   guest ok = yes
   guest only = yes
   read only = no
   force user = $PIUSER
   force group = $PIUSER
   create mask = 0664
   directory mask = 0775
   # system folders and notes in $SHARE_PATH: hidden and unreachable from the network
   veto files = /backups/pi-health/lost+found/cocowar-*/AV_BANGER_*_DEPLOYMENT_RESULT.txt/SOUNDBANGER_DEPLOYMENT_RESULT.txt/FLUIDSYNTH_USER_MASK_*/MD5SUMS/.DS_Store/
   delete veto files = yes
CONF
inroot testparm -s >/dev/null 2>&1 || { echo "testparm rejects smb.conf" >&2; exit 1; }

# --- Bonjour / mDNS (Mac Finder, GNOME Files, Dolphin)
mkdir -p "$(R /etc/avahi/services)"
cat > "$(R /etc/avahi/services/smb.service)" <<'AV'
<?xml version="1.0" standalone='no'?>
<!DOCTYPE service-group SYSTEM "avahi-service.dtd">
<!-- AV_Banger file share (tools/setup_share.sh) -->
<service-group>
  <name replace-wildcards="yes">%h</name>
  <service><type>_smb._tcp</type><port>445</port></service>
  <service><type>_device-info._tcp</type><port>0</port><txt-record>model=RackMac</txt-record></service>
</service-group>
AV

# --- services: low priority, after /sbdata
for s in smbd nmbd wsdd2; do
  d="$(R /etc/systemd/system/$s.service.d)"; mkdir -p "$d"
  { echo "# AV_Banger (tools/setup_share.sh): file sharing never competes with the audio"
    echo "[Service]"; echo "Nice=10"; echo "IOSchedulingClass=best-effort"; echo "IOSchedulingPriority=7"
    if [ $s = smbd ] && [ -f "$(R /etc/systemd/system/sb-data.service)" ]; then
      echo "[Unit]"; echo "# share only the real /sbdata (sb-data.service mounts it from the SD card)"
      echo "Requires=sb-data.service"; echo "After=sb-data.service"
    fi; } > "$d/avbanger.conf"
done
inroot systemctl enable smbd nmbd wsdd2 avahi-daemon >/dev/null 2>&1 || inroot systemctl enable smbd nmbd wsdd2 avahi-daemon

if [ $LOCKED = 0 ]; then
  systemctl daemon-reload; systemctl restart smbd nmbd wsdd2; systemctl reload-or-restart avahi-daemon
  echo "share //$NAME.local/$NAME is on"
else
  echo "done: reboot to use the new name and start the share (sudo reboot)"
fi
