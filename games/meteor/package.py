from pathlib import Path
import hashlib,zipfile,shutil,sys
from build_keys import disk_binary
w=Path(sys.argv[1]);r=Path(__file__).resolve().parents[2]
readme='''METEOR DEFENDER -- CoCo 1 32K / AV_Banger

On the Pi, install the assets from this archive once using:
  sudo bash install.sh
The installer verifies SHA256SUMS, backs up existing game files, and copies
only the Meteor Defender files to /sbdata. No service restart is needed.

On the CoCoSDC / FlashAir:
  DRIVE0,"M1R32"
  RUN"MIRROR"
  RUN"METEOR"

SPACE starts; hold SPACE to fire. Hold A/D to move; release to stop. Q stops game audio and returns
to the text mirror. R retries after losing. Three missed meteors end a game.
Each hit scores 10 points; each 100 points increases difficulty (9 waves max).
Use Q instead of BREAK for clean audio shutdown. After BREAK, stop audio with
PRINT #-2,"STOP". RUN"METEOR" starts again while the mirror helper is installed.

Designed for a 1920x1080 HDMI display, native MODE 4. The CoCo runs the BASIC
logic; the Pi stores and renders all PNG assets and plays the WAV files.
Bank 42 and music track 202 are reserved by this demo. The game explicitly
routes audio to HDMI and sets music volume to 5/15. It does not restore prior
routing/volume settings. The mirror files on M1R32.DSK are preserved.

Original generated artwork and audio: CC0. Code: GPL-2.0-or-later.
No ROMs, fonts, or third-party game assets are included.
'''
(w/'METEOR.TXT').write_text(readme+'\nKeep METKEY.BIN on the disk alongside METEOR.BAS; it is the fast game input routine.\n')
(w/'METKEY.BIN').write_bytes(disk_binary())
for n in ('keys.asm','build_keys.py'):shutil.copy2(r/'games/meteor'/n,w/n)
shutil.copy2(r/'games/meteor/METEOR.BAS',w/'METEOR.BAS')
files=sorted(p for p in (w/'assets').rglob('*') if p.is_file() and p.name!='preview.png')
(w/'SHA256SUMS').write_text(''.join(hashlib.sha256(p.read_bytes()).hexdigest()+'  assets/'+str(p.relative_to(w/'assets'))+'\n' for p in files))
(w/'install.sh').write_text('''#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
[ "$(id -u)" -eq 0 ] || { echo 'Run with sudo bash install.sh'; exit 1; }
sha256sum -c SHA256SUMS
backup="/sbdata/backups/meteor-$(date +%Y%m%d-%H%M%S)"
mkdir -p "$backup"
while read -r checksum relative; do
  target="/sbdata/${relative#assets/}"
  if [ -f "$target" ]; then
    mkdir -p "$backup/$(dirname "${relative#assets/}")"
    cp -p "$target" "$backup/${relative#assets/}"
  fi
  install -d -o avb -g avb "$(dirname "$target")"
  install -m 644 -o avb -g avb "$relative" "$target"
  printf '%s  %s\\n' "$checksum" "$target" | sha256sum -c -
done < SHA256SUMS
echo "Meteor Defender installed. Backup: $backup"
echo 'No services restarted. Run MIRROR, then METEOR on the CoCo.'
''')
with zipfile.ZipFile(w/'METEOR.ZIP','w',zipfile.ZIP_DEFLATED) as z:
 for p in files:z.write(p,'assets/'+str(p.relative_to(w/'assets')))
 for name in ('SHA256SUMS','install.sh','METEOR.TXT','METEOR.BAS','M1R32.DSK','METKEY.BIN','keys.asm','build_keys.py'):z.write(w/name,name)
print('Package:',(w/'METEOR.ZIP').stat().st_size)
