#!/usr/bin/env python3
"""Test provisioning, failure cleanup, and normal text fallback without root."""
import importlib.machinery,importlib.util,json,os,shutil,subprocess,tempfile,unittest
from pathlib import Path
from unittest.mock import patch
ROOT=Path(__file__).resolve().parents[2]
loader=importlib.machinery.SourceFileLoader('firstboot',str(ROOT/'deploy/image/files/avb-imager-firstboot'))
spec=importlib.util.spec_from_loader(loader.name,loader);firstboot=importlib.util.module_from_spec(spec);loader.exec_module(firstboot)
from make_manifest import manifest
SCRIPT="""#!/bin/sh
set +e
printf '%s' '/boot/this is user data'
rm -f /boot/firstrun.sh
sed -i 's| systemd.run.*||g' /boot/cmdline.txt
exit 0
"""
CMD='console=tty1 root=PARTUUID=test avb.expand=1 systemd.show_status=0 cfg80211.ieee80211_regdom=CA systemd.run=/boot/firstrun.sh systemd.run_success_action=reboot systemd.unit=kernel-command-line.target\n'
class Provisioning(unittest.TestCase):
 def setUp(self):
  self.tmp=tempfile.TemporaryDirectory();self.addCleanup(self.tmp.cleanup);self.root=Path(self.tmp.name)
  self.boot=self.root/'boot/firmware';self.boot.mkdir(parents=True)
  (self.boot/'cmdline.txt').write_text(CMD);(self.boot/'firstrun.sh').write_text(SCRIPT)
  self.state=self.root/'var/lib/avbanger'
  self.sync=patch.object(firstboot.os,'sync');self.sync.start();self.addCleanup(self.sync.stop)
 def assert_clean_request(self):
  cmd=(self.boot/'cmdline.txt').read_text()
  for value in ['root=PARTUUID=test','avb.expand=1','systemd.show_status=0','cfg80211.ieee80211_regdom=CA']:self.assertIn(value,cmd)
  self.assertNotIn('systemd.run',cmd);self.assertNotIn('kernel-command-line.target',cmd)
  self.assertFalse((self.boot/'firstrun.sh').exists())
 def test_success_and_repeat(self):
  self.assertTrue(firstboot.firstboot(self.root,validator=lambda:True));self.assert_clean_request()
  self.assertTrue((self.state/'imager-ready').exists());self.assertFalse((self.state/'imager-fallback').exists())
  self.assertTrue(firstboot.firstboot(self.root,runner=lambda *a,**kw:self.fail('re-executed'),validator=lambda:True))
 def test_strict_failure_stops_later_commands_and_falls_back(self):
  (self.boot/'firstrun.sh').write_text(SCRIPT.replace("printf '%s' '/boot/this is user data'",'false\necho SHOULD_NOT_RUN'))
  self.assertFalse(firstboot.firstboot(self.root,validator=lambda:True));self.assert_clean_request()
  self.assertNotIn('SHOULD_NOT_RUN',(self.state/'imager-setup.log').read_text())
  self.assertFalse((self.state/'imager-ready').exists());self.assertTrue((self.state/'imager-fallback').exists())
 def test_partial_settings_survive(self):
  marker=self.root/'saved-hostname';marker.write_text('avb-coco2')
  def runner(*a,**kw):raise subprocess.CalledProcessError(1,a[0])
  self.assertFalse(firstboot.firstboot(self.root,runner,lambda:True));self.assertEqual(marker.read_text(),'avb-coco2');self.assert_clean_request()
 def test_missing_account_falls_back(self):
  self.assertFalse(firstboot.firstboot(self.root,validator=lambda:False));self.assert_clean_request()
 def test_missing_script_falls_back(self):
  (self.boot/'firstrun.sh').unlink();self.assertFalse(firstboot.firstboot(self.root));self.assert_clean_request()
 def test_unknown_imager_script_falls_back_without_execution(self):
  (self.boot/'firstrun.sh').write_text('#!/bin/sh\necho unknown\n')
  self.assertFalse(firstboot.firstboot(self.root,runner=lambda *a,**k:self.fail('executed')));self.assert_clean_request()
 def test_storage_error_stops_without_clearing_request(self):
  def runner(*a,**kw):raise OSError(5,'I/O error')
  with self.assertRaises(OSError):firstboot.firstboot(self.root,runner,lambda:True)
  self.assertIn('systemd.run=',(self.boot/'cmdline.txt').read_text());self.assertFalse((self.state/'imager-ready').exists())
 def test_log_permissions_and_temp_cleanup(self):
  firstboot.firstboot(self.root,validator=lambda:True)
  self.assertEqual((self.state/'imager-setup.log').stat().st_mode&0o777,0o600)
  self.assertEqual(list((self.root/'run').iterdir()),[])
 def test_user_data_is_not_rewritten(self):
  adapted=firstboot.adapt_script(SCRIPT);self.assertIn("'/boot/this is user data'",adapted)
  self.assertIn('set -e',adapted)
 def test_real_initramfs_handoff_then_provisioning(self):
  # Run the installed hook's shell logic with only OS/mount/reboot calls mocked.
  # The real sed must preserve the original payload and unrelated boot settings.
  hook=(ROOT/'deploy/image/files/avb-imager-fixup').read_text()
  cmdline=self.root/'proc-cmdline';cmdline.write_text(CMD)
  functions=self.root/'functions'
  functions.write_text("findmnt() { echo /dev/test; }; resolve_device() { echo /dev/test; }; mount() { :; }; umount() { :; }; rmdir() { :; }; sync() { :; }; reboot() { :; }; sleep() { :; }; log_begin_msg() { :; }; log_end_msg() { :; }\n")
  sed=shutil.which('gsed') or shutil.which('sed')
  hook=hook.replace('sed -i',sed+' -i')
  hook=hook.replace('/scripts/functions',str(functions)).replace('/proc/cmdline',str(cmdline)).replace('/run/imager_fixup',str(self.boot))
  r=subprocess.run(['sh','-c',hook],capture_output=True,text=True)
  self.assertEqual(r.returncode,0,r.stderr)
  updated=(self.boot/'cmdline.txt').read_text()
  self.assertIn('systemd.run=/usr/local/libexec/avb-imager-firstboot',updated)
  self.assertIn('systemd.show_status=0',updated)
  self.assertEqual((self.boot/'firstrun.sh').read_text(),SCRIPT)
  self.assertTrue(firstboot.firstboot(self.root,validator=lambda:True))
  self.assert_clean_request()
  self.assertTrue((self.state/'imager-ready').exists())
  # No customization: hook must not mount/write/reboot anything.
  cmdline.write_text('console=tty1 root=PARTUUID=test\n')
  before=(self.boot/'cmdline.txt').read_bytes()
  r=subprocess.run(['sh','-c',hook],capture_output=True,text=True)
  self.assertEqual(r.returncode,0,r.stderr)
  self.assertEqual((self.boot/'cmdline.txt').read_bytes(),before)
 def test_recipe_replaces_stock_initramfs_fixup(self):
  recipe=(ROOT/'deploy/image/install-firstboot.sh').read_text()
  self.assertIn('install -m755 "$runtime/avb-imager-fixup" /usr/share/initramfs-tools/scripts/local-bottom/imager_fixup',recipe)
 def test_wifi_profile_enables_saved_radio_without_touching_ethernet(self):
  profile=self.root/'etc/NetworkManager/system-connections/preconfigured.nmconnection'
  profile.parent.mkdir(parents=True)
  profile.write_text('[connection]\ntype=wifi\n[wifi]\nssid=Test%Network\n')
  target=self.root/'var/lib/NetworkManager/NetworkManager.state'
  target.parent.mkdir(parents=True)
  target.write_text('[main]\nWirelessEnabled=false\nNetworkingEnabled=true\nWWANEnabled=false\n')
  self.assertTrue(firstboot.firstboot(self.root,validator=lambda:True))
  state=target.read_text()
  self.assertIn('WirelessEnabled=true',state)
  self.assertIn('NetworkingEnabled=true',state)
  self.assertIn('WWANEnabled=false',state)
  self.assertEqual(target.stat().st_mode&0o777,0o600)
 def test_no_wifi_profile_preserves_radio_choice(self):
  target=self.root/'var/lib/NetworkManager/NetworkManager.state'
  target.parent.mkdir(parents=True);target.write_text('[main]\nWirelessEnabled=false\n')
  firstboot.enable_configured_wifi(self.root)
  self.assertEqual(target.read_text(),'[main]\nWirelessEnabled=false\n')
 def test_non_wifi_profile_does_not_enable_radio(self):
  profile=self.root/'etc/NetworkManager/system-connections/preconfigured.nmconnection'
  profile.parent.mkdir(parents=True);profile.write_text('[connection]\ntype=ethernet\n')
  firstboot.enable_configured_wifi(self.root)
  self.assertFalse((self.root/'var/lib/NetworkManager/NetworkManager.state').exists())
 def test_malformed_wifi_profile_falls_back(self):
  profile=self.root/'etc/NetworkManager/system-connections/preconfigured.nmconnection'
  profile.parent.mkdir(parents=True);profile.write_text('invalid profile')
  self.assertFalse(firstboot.firstboot(self.root,validator=lambda:True))
  self.assertTrue((self.state/'imager-fallback').exists())
 def test_manifest(self):
  img=self.root/'test.img';img.write_bytes(b'AVB')
  m=manifest(img,'2026-12-05')['os_list'][0]
  self.assertEqual(m['init_format'],'systemd');self.assertEqual(m['url'],img.resolve().as_uri());self.assertEqual(m['extract_size'],3)
  self.assertEqual(m['capabilities'],[])
 def test_setup_routing_and_account_safety(self):
  # Execute the real menu's main function with side-effecting primitives mocked.
  script=(ROOT/'deploy/image/files/avb-setup').read_text()
  script=script.replace('[[ $EUID -eq 0 ]]','[[ 0 -eq 0 ]]').replace('chvt 1',':').replace('/bin/kill -s RTMIN+21 1',':').replace('/run/avb-setup-action.XXXXXX',str(self.root/'action.XXXXXX')).replace('/var/lib/avbanger',str(self.state))
  local=self.root/'setup';local.write_text(script)
  for ready,userconf,expected in [(True,False,'FINISH'),(False,False,'MENU'),(True,True,'BLOCKED')]:
   self.state.mkdir(parents=True,exist_ok=True);p=self.state/'imager-ready';p.unlink(missing_ok=True)
   if ready:p.write_text('1')
   body='source "$1"; finish_setup() { echo FINISH; }; message() { echo BLOCKED; }; clear() { :; }; getent() { return 0; }; systemctl() { return '+('0' if userconf else '1')+'; }; whiptail() { echo MENU >&4; echo 6 >&2; }; main --imager'
   r=subprocess.run(['bash','-c',body.replace('>&4','>&1'), 'bash',str(local)],capture_output=True,text=True)
   # whiptail's stdout is redirected to stderr by the actual menu capture.
   self.assertIn(expected,r.stdout+r.stderr)
   if expected=='FINISH':self.assertNotIn('MENU',r.stdout+r.stderr)
   if expected=='BLOCKED':self.assertNotIn('FINISH',r.stdout+r.stderr)
if __name__=='__main__':unittest.main(verbosity=2)
