#!/usr/bin/env python3
"""GPL-2.0-or-later. Prepare a disposable pi-gen tree, without root or live-device access."""
import argparse,hashlib,json,shutil,subprocess
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
from release_label import release_label
ROOT=Path(__file__).resolve().parents[2]
PIN=(ROOT/'deploy/image/pi-gen.lock').read_text().strip()
# Source allowlist excludes private media, dependencies, git credentials and local outputs.
SOURCE=['Makefile','src','avbvideo','assets/fonts','docs/LICENSES.md',
 'tools/build_fluidsynth.sh','tools/build_mdx.sh','tools/make_sfxlib.py',
 'tools/make_demo_media.py','tools/fetch_free_banks.py','tools/avbctl.c','tools/image/build_packages.py','tools/test_output_writer.c']
def run(*args,**kwargs):return subprocess.check_output(args,**kwargs)
def prepare(upstream,out,disks,version=None):
 upstream=upstream.resolve();out=out.resolve();disks=disks.resolve()
 if out.exists():raise ValueError('Output must be a new directory; builds are disposable')
 actual=run('git','-C',str(upstream),'rev-parse','HEAD',text=True).strip()
 if actual!=PIN:raise ValueError('pi-gen does not match pi-gen.lock')
 if run('git','-C',str(upstream),'status','--porcelain',text=True).strip():raise ValueError('pi-gen tree is modified')
 from make_update import OFFICIAL_DISKS
 names=list(OFFICIAL_DISKS)
 for name in names:
  if not (disks/name).is_file():raise ValueError('Missing disk '+name)
 shutil.copytree(upstream,out,ignore=shutil.ignore_patterns('.git','work','deploy'))
 # Kernel headers are build-host inputs, not appliance runtime dependencies.
 firmware=out/'stage0/02-firmware/01-packages'
 firmware.write_text('\n'.join(line for line in firmware.read_text().splitlines() if not line.startswith('linux-headers-'))+'\n')
 # Upstream stage2 Lite has developer extras. Omit these before package installation.
 omit={s.strip() for s in (ROOT/'deploy/image/prune-packages.txt').read_text().splitlines() if s.strip() and not s.startswith('#')}
 for p in list((out/'stage2').rglob('*-packages*')):
  if not p.is_file():continue
  lines=[]
  for line in p.read_text().splitlines():
   if line.startswith('#'):lines.append(line);continue
   lines.append(' '.join(x for x in line.split() if x not in omit))
  p.write_text('\n'.join(lines)+'\n')
 # ENABLE_CLOUD_INIT=0 skips its script, not its package list. Skip the whole substage.
 (out/'stage2/04-cloud-init/SKIP').touch()
 # The Lite package stage normally installs recommendations; explicitly avoid them.
 for p in list((out/'stage2').rglob('*-packages')):
  nr=p.with_name(p.name+'-nr')
  nr.write_text((nr.read_text() if nr.exists() else '')+'\n'+p.read_text());p.unlink()
 for p in (out/'stage2').glob('EXPORT*'):p.unlink()
 stage=out/'stage-avb';shutil.copytree(ROOT/'deploy/image/stage-avb',stage)
 files=stage/'00-install/files';files.mkdir()
 shutil.copytree(ROOT/'deploy/image/files',files/'runtime')
 shutil.copy2(ROOT/'deploy/image/build-root.sh',files/'build-root.sh')
 shutil.copy2(ROOT/'deploy/image/install-firstboot.sh',files/'runtime/install-firstboot.sh')
 shutil.copy2(ROOT/'deploy/image/install-sharing-console.sh',files/'runtime/install-sharing-console.sh')
 revision=run('git','-C',str(ROOT),'rev-parse','HEAD',text=True).strip()
 with (files/'source.tar').open('wb') as f:
  subprocess.run(['git','-C',str(ROOT),'archive','HEAD',*SOURCE],stdout=f,check=True)
 if version is None:
  tags=run('git','-C',str(ROOT),'tag','--points-at',revision,'--list','release-*',text=True).splitlines()
  if len(tags)>1:raise ValueError('Multiple release tags. Specify --version.')
  version=tags[0] if tags else 'DEV'
 label=release_label(version,run('git','-C',str(ROOT),'show',revision+':VERSION',text=True))
 (files/'RELEASE_VERSION.md').write_text(label+'\n')
 (files/'source-revision').write_text(revision+'\n')
 (files/'disks').mkdir()
 for name in names:shutil.copy2(disks/name,files/'disks'/name)
 # Keep upstream userconf/Imager systemd provisioning. No public password or Wi-Fi credentials.
 (out/'config').write_text('''IMG_NAME='avbanger-test'
RELEASE='trixie'
TARGET_HOSTNAME='avbanger'
STAGE_LIST='stage0 stage1 stage2 stage-avb'
ENABLE_CLOUD_INIT=0
ENABLE_SSH=0
FIRST_USER_NAME='pi'
DISABLE_FIRST_BOOT_USER_RENAME=0
DEPLOY_COMPRESSION='gz'
COMPRESSION_LEVEL=3
''' + f"GIT_HASH='{PIN}'\n")
 manifest={'release_label':label,'status':'prepared-not-built','pi_gen':PIN,'source':revision,
  'target':'arm64 Pi3/Pi4/Pi5, USB serial; hardware unqualified',
  'source_sha256':hashlib.sha256((files/'source.tar').read_bytes()).hexdigest(),
  'disks':{n:hashlib.sha256((files/'disks'/n).read_bytes()).hexdigest() for n in names}}
 (out/'AVB_BUILD_INPUTS.json').write_text(json.dumps(manifest,indent=2)+'\n')
 return manifest
if __name__=='__main__':
 p=argparse.ArgumentParser(description=__doc__)
 for name in ['pi-gen','out','disks']:p.add_argument('--'+name,type=Path,required=True)
 p.add_argument("--version",help="Package version e.g. 20261211-rc8 (default: exact release tag or DEV)")
 a=p.parse_args();print(json.dumps(prepare(a.pi_gen,a.out,a.disks,a.version),indent=2))
