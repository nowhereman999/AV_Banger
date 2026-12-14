#!/usr/bin/env python3
import runpy,unittest,subprocess,os,tempfile
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch
ROOT=Path(__file__).resolve().parents[2];FILES=ROOT/'deploy/image/files'
module=runpy.run_path(str(FILES/'avb-console-keys'))
Chord=module['Chord']
DisplayRequest=module['DisplayRequest']
class Maintenance(unittest.TestCase):
 def test_socket_group_matches_daemon_group_override(self):
  with patch.object(module['pwd'],'getpwnam',return_value=SimpleNamespace(pw_uid=999,pw_gid=986)), patch.object(module['grp'],'getgrnam',return_value=SimpleNamespace(gr_gid=29)) as group:
   self.assertEqual(module['display_identity'](),(999,29))
   group.assert_called_once_with('audio')
 def test_display_request_identity_payload_and_rate(self):
  r=DisplayRequest(123)
  self.assertFalse(r.accept(b'G',999,1))
  for data in (b'',b'GG',b'console',b'G\x00'):
   self.assertFalse(r.accept(data,123,1))
  self.assertTrue(r.accept(b'G',123,1))
  self.assertFalse(r.accept(b'G',123,1.5))
  self.assertTrue(r.accept(b'G',123,2))
 def test_update_contains_console_helpers(self):
  import sys
  sys.path.insert(0,str(ROOT/'tools/image'))
  import make_update
  self.assertIn('avb-console-keys',make_update.LIBEXEC_HELPERS)
  self.assertIn('avb-display',make_update.SBIN_HELPERS)
 def test_left_and_right_chords(self):
  for ctrl,alt in [(29,56),(97,100)]:
   c=Chord();self.assertFalse(c.event(1,ctrl,1));self.assertFalse(c.event(1,alt,1));self.assertTrue(c.event(1,60,1));self.assertFalse(c.event(1,60,2))
 def test_no_accidental_switch(self):
  c=Chord();self.assertFalse(c.event(1,60,1));c.event(1,29,1);self.assertFalse(c.event(1,60,1));c.event(1,56,1);c.event(1,29,0);self.assertFalse(c.event(1,60,1))
 def test_lost_events_discard_modifiers(self):
  c=Chord();c.event(1,29,1);c.event(1,56,1);c.event(0,3,0);self.assertFalse(c.event(1,60,1));c.event(0,0,0);self.assertFalse(c.event(1,60,1))
 def test_stop_before_console_and_no_daemon_restart(self):
  with tempfile.TemporaryDirectory() as td:
   p=Path(td);log=p/'log'
   for name in ['systemctl','chvt']:
    f=p/name;f.write_text('#!/bin/sh\nprintf "%s %s\\n" "'+name+'" "$*" >> "$LOG"\n');f.chmod(0o755)
   s=(FILES/'avb-display').read_text().replace('[[ $EUID == 0 ]]','[[ 1 == 1 ]]');script=p/'display';script.write_text(s)
   env=dict(os.environ,PATH=str(p)+':'+os.environ['PATH'],LOG=str(log))
   subprocess.run(['bash',str(script),'console'],env=env,check=True)
   self.assertEqual(log.read_text().splitlines(),['systemctl stop avbvideo.service','systemctl start getty@tty2.service','chvt 2'])
   log.write_text('');subprocess.run(['bash',str(script),'mirror'],env=env,check=True)
   self.assertEqual(log.read_text().splitlines(),['chvt 1','systemctl start avbvideo.service'])
   self.assertNotEqual(subprocess.run(['bash',str(script),'anything'],env=env,capture_output=True).returncode,0)
 def test_share_has_no_fixed_machine_identity(self):
  s=(FILES/'avb-smb.conf').read_text();self.assertIn('path = /sbdata',s);self.assertIn('force user = avb',s);self.assertNotIn('netbios name',s);self.assertNotIn('alex',s)
  self.assertIn('%h',(FILES/'avb-smb.service.xml').read_text())
 def test_export_clears_samba_identity(self):
  s=(ROOT/'deploy/image/build-root.sh').read_text();self.assertIn('find /var/lib/samba',s);self.assertIn('*.tdb',s);self.assertIn('*.ldb',s)
 def test_syntax(self):
  for p in [FILES/'avb-display',ROOT/'deploy/image/install-sharing-console.sh']:
   subprocess.run(['bash','-n',str(p)],check=True)
if __name__=='__main__':unittest.main()
