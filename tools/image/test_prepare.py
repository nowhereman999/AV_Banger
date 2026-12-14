#!/usr/bin/env python3
# GPL-2.0-or-later. Image-content and boot-dependency tests without root or Pi access.
import argparse,importlib.util,json,os,subprocess,tarfile,tempfile,unittest
from pathlib import Path
spec=importlib.util.spec_from_file_location('prepare',Path(__file__).with_name('prepare.py'))
prepare=importlib.util.module_from_spec(spec);spec.loader.exec_module(prepare)
p=argparse.ArgumentParser();p.add_argument('--pi-gen',type=Path,required=True);p.add_argument('--disks',type=Path,required=True);a=p.parse_args()
class ImageRecipe(unittest.TestCase):
 @classmethod
 def setUpClass(cls):
  cls.tmp=tempfile.TemporaryDirectory();cls.tree=Path(cls.tmp.name)/'image'
  cls.manifest=prepare.prepare(a.pi_gen,cls.tree,a.disks,version="20261211-rc8")
 @classmethod
 def tearDownClass(cls):cls.tmp.cleanup()
 def test_release_stamp(self):
  label='V'+(prepare.ROOT/'VERSION').read_text().strip()+' RC8'
  self.assertEqual(self.manifest['release_label'],label)
  self.assertEqual((self.tree/'stage-avb/00-install/files/RELEASE_VERSION.md').read_text(),label+'\n')
  self.assertIn('files/RELEASE_VERSION.md',(self.tree/'stage-avb/00-install/00-run.sh').read_text())
 def test_source_is_allowlisted(self):
  with tarfile.open(self.tree/'stage-avb/00-install/files/source.tar') as t:
   names=t.getnames()
  self.assertTrue(any(n=='src/main_linux.c' for n in names))
  self.assertIn('tools/avbctl.c',names)
  for n in ('src/vendor/ymfm/LICENSE','src/vendor/ymfm/ymfm_opm.cpp','src/register_file.inc','src/mdx/ym2151.cpp','tools/build_mdx.sh'):
   self.assertIn(n,names)
  self.assertFalse(any('libvgm' in n for n in names))
  self.assertFalse(any(n.startswith(('soundfonts/','songs/','deps/','build/','.git/','.ssh/','testassets/')) for n in names))
 def test_no_cloud_or_desktop_build(self):
  config=(self.tree/'config').read_text()
  self.assertIn("STAGE_LIST='stage0 stage1 stage2 stage-avb'",config)
  self.assertIn('ENABLE_CLOUD_INIT=0',config)
  self.assertNotIn('linux-headers-',(self.tree/'stage0/02-firmware/01-packages').read_text())
  self.assertTrue((self.tree/'stage2/04-cloud-init/SKIP').exists())
  self.assertNotIn('FIRST_USER_PASS=',config)
  self.assertNotIn('WPA_PASSWORD=',config)
  packages=set()
  for f in (self.tree/'stage2/01-sys-tweaks').glob('*packages*'):packages.update(f.read_text().split())
  for bad in ['rpi-connect-lite','build-essential','gdb','rpicam-apps-lite','mkvtoolnix','ntfs-3g']:
   self.assertNotIn(bad,packages)
 def test_offline_boot_order_and_identity(self):
  files=self.tree/'stage-avb/00-install/files/runtime'
  for name in ['cocomixer.service','avbvideo.service']:
   unit=(files/name).read_text()
   for forbidden in ['network-online.target','NetworkManager.service','/home/example','dev-serial0.device']:
    self.assertNotIn(forbidden,unit)
   self.assertIn('User=avb',unit)
  identity=(files/'avb-identity.service').read_text()
  self.assertIn('ConditionPathExists=!/var/lib/avbanger/identity-ready',identity)
  cfg=(files/'boot-config.txt').read_text();self.assertIn('[pi3]\n',cfg)
  self.assertIn('dtoverlay=dwc2,dr_mode=host',cfg.split('[pi3]')[1].split('[all]')[0])
 def test_unique_identity_and_imager_name(self):
  import runpy
  initialize=runpy.run_path(str(prepare.ROOT/'deploy/image/files/avb-identity'))['initialize']
  for supplied in ['avbanger','my-coco-pi']:
   with tempfile.TemporaryDirectory() as temp:
    root=Path(temp);(root/'etc').mkdir()
    (root/'etc/hostname').write_text(supplied+'\n')
    (root/'etc/machine-id').write_text('a'*24+'12345678\n')
    (root/'etc/hosts').write_text('127.0.0.1 localhost\n127.0.1.1 '+supplied+'\n')
    calls=[];initialize(root,lambda *args,**kw:calls.append(args))
    expected='avb-12345678' if supplied=='avbanger' else supplied
    self.assertEqual((root/'etc/hostname').read_text().strip(),expected)
    self.assertIn(expected,(root/'etc/hosts').read_text())
    before=len(calls);initialize(root,lambda *args,**kw:calls.append(args));self.assertEqual(len(calls),before)
 def test_exported_revision_without_git(self):
  self.assertFalse((self.tree/'.git').exists())
  command='source "$1"; export GIT_HASH=${GIT_HASH:-"$(git rev-parse HEAD)"}; printf "%s" "$GIT_HASH"'
  result=subprocess.run(['bash','-ec',command,'bash',str(self.tree/'config')],cwd=self.tree,capture_output=True,text=True,check=True)
  self.assertEqual(result.stdout,prepare.PIN)
  self.assertEqual(result.stderr,'')
 def test_build_package_selection(self):
  import runpy
  select=runpy.run_path(str(prepare.ROOT/'tools/image/build_packages.py'))['is_build_package']
  for name in ['build-essential','gcc','g++-14-aarch64-linux-gnu','gcc-14-for-host','cpp-aarch64-linux-gnu','binutils-aarch64-linux-gnu','libasound2-dev:arm64','linux-headers-rpi-v8','make']:
   self.assertTrue(select(name),name)
  for name in ['gcc-14-base','libgcc-s1','libstdc++6','libegl1','libgles2','libgbm1','libgl1-mesa-dri','linux-image-rpi-v8','libasound2t64','python3']:
   self.assertFalse(select(name),name)
  result=subprocess.run(['python3',str(prepare.ROOT/'tools/image/build_packages.py')],input='ii  gcc\nrc  cmake\nii  libgcc-s1:arm64\nii  libasound2-dev:arm64\n',capture_output=True,text=True,check=True)
  self.assertEqual(result.stdout.splitlines(),['gcc','libasound2-dev:arm64'])
 def test_runtime_cleanup_guards(self):
  script=(self.tree/'stage-avb/00-install/files/build-root.sh').read_text()
  for needed in ['libegl1','libgles2','libgbm1','libgl1-mesa-dri','avb-build-packages-left','ctypes.CDLL','partial interrupted recover burst pacing']:
   self.assertIn(needed,script)
 def test_setup_console_status_is_disabled(self):
  import re
  for rel in ['deploy/image/install-firstboot.sh','deploy/image/files/avb-setup']:
   with self.subTest(script=rel), tempfile.TemporaryDirectory() as td:
    cmd=Path(td)/'cmdline.txt'
    cmd.write_text('console=tty1 root=PARTUUID=test rootwait quiet loglevel=3 systemd.show_status=1 avb.expand=1\n')
    source=(prepare.ROOT/rel).read_text()
    code=re.search(r"python3 - <<'PY'\n(.*?)\nPY",source,re.S).group(1)
    code=code.replace('/boot/firmware/cmdline.txt',str(cmd))
    subprocess.run(['python3','-c',code],check=True)
    tokens=cmd.read_text().split()
    self.assertEqual([t for t in tokens if t.startswith('systemd.show_status=')],['systemd.show_status=0'])
    self.assertIn('root=PARTUUID=test',tokens)
    self.assertIn('console=tty1',tokens)
    self.assertIn('avb.expand=1',tokens)
 def test_public_disks(self):
  self.assertEqual(set(self.manifest['disks']),{'AVBMIR3.DSK','M1R16.DSK','M1R32.DSK','M1R64.DSK','M2R16.DSK','M2R64.DSK'})
 def test_refuse_existing_output(self):
  with self.assertRaises(ValueError):prepare.prepare(a.pi_gen,self.tree,a.disks)
 def test_shell_syntax_and_python(self):
  for path in self.tree.glob('stage-avb/**/*.sh'):subprocess.run(['bash','-n',str(path)],check=True)
  files=self.tree/'stage-avb/00-install/files/runtime'
  for name in ['avb-identity','avb-launch','avb-usb-watch']:compile((files/name).read_text(),name,'exec')
 def test_only_final_stage_exported(self):
  self.assertEqual(list((self.tree/'stage2').glob('EXPORT*')),[])
  self.assertTrue((self.tree/'stage-avb/EXPORT_IMAGE').exists())
unittest.main(argv=['test_prepare'],verbosity=2)
