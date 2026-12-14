#!/usr/bin/env python3
"""Exercise setup actions with fake dialogs/services; never touch host settings."""
import os, subprocess, tempfile, unittest
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
SCRIPT=ROOT/'deploy/image/files/avb-setup'
class Setup(unittest.TestCase):
 def run_shell(self, body):
  with tempfile.TemporaryDirectory() as td:
   env=dict(os.environ,TESTDIR=td,SCRIPT=str(SCRIPT))
   pre='''source "$SCRIPT"
action_log="$TESTDIR/action.log"
message() { printf 'MESSAGE:%s\\n' "$1"; }
systemctl() { printf '%s\\n' "$*" >> "$TESTDIR/services"; [[ "$*" != *is-active* ]]; }
ssh-keygen() { echo keys >> "$TESTDIR/services"; }
raspi-config() { printf '%s\\n' "$*" >> "$TESTDIR/settings"; }
clear() { :; }
'''
   p=subprocess.run(['bash','-c',pre+body],env=env,text=True,capture_output=True)
   files={f.name:f.read_text() for f in Path(td).iterdir()}
   return p,files
 def test_hostname_validation(self):
  p,_=self.run_shell('for n in avb-coco2 a PI3; do valid_hostname "$n"; done; for n in "-pi" "pi-" "a b" "a.b" ""; do ! valid_hostname "$n"; done; ! valid_hostname "$(printf %064d 0)"')
  self.assertEqual(p.returncode,0,p.stderr)
 def test_hostname_literal_and_cancel(self):
  p,f=self.run_shell('whiptail() { echo avb-coco2 >&2; }; hostname() { echo old; }; hostname_menu')
  self.assertEqual(p.returncode,0,p.stderr); self.assertEqual(f['settings'],'nonint do_hostname avb-coco2\n')
  p,f=self.run_shell('whiptail() { return 1; }; hostname_menu')
  self.assertNotIn('settings',f)
 def test_failed_command_has_readable_error(self):
  p,f=self.run_shell('bad() { echo diagnostic >&2; return 7; }; run_setting bad || true')
  self.assertIn('status 7',p.stdout); self.assertIn('diagnostic',p.stdout)
 def test_ssh_enable_verified(self):
  p,f=self.run_shell('whiptail() { echo 1 >&2; }; systemctl() { echo "$*" >> "$TESTDIR/services"; return 0; }; ssh_menu')
  self.assertEqual(p.returncode,0,p.stderr); self.assertIn('enable --now ssh.service',f['services']); self.assertIn('SSH is enabled',p.stdout)
 def test_ssh_enable_failure_not_success(self):
  p,f=self.run_shell('whiptail() { echo 1 >&2; }; systemctl() { echo unavailable >&2; return 1; }; ssh_menu')
  self.assertNotIn('SSH is enabled',p.stdout); self.assertIn('change failed',p.stdout)
 def test_ssh_cancel_no_change(self):
  p,f=self.run_shell('whiptail() { return 1; }; ssh_menu')
  self.assertEqual(p.returncode,0); self.assertNotIn('enable --now',f['services'])
 def test_ssh_disable_both_activation_paths(self):
  p,f=self.run_shell('whiptail() { case "$*" in *--menu*) echo 2 >&2;; esac; }; ssh_menu')
  self.assertIn('disable --now ssh.socket ssh.service',f['services'])
 def test_network_cancel_leaves_ethernet_alone(self):
  p,f=self.run_shell('whiptail() { return 1; }; network_menu')
  self.assertEqual(p.returncode,0); self.assertNotIn('services',f); self.assertNotIn('settings',f)
 def test_country_rejects_shell_metacharacters(self):
  p,f=self.run_shell('whiptail() { echo "CA;touch bad" >&2; }; set_country')
  self.assertIn('valid two-letter',p.stdout); self.assertNotIn('settings',f)
if __name__=='__main__': unittest.main(verbosity=2)
