#!/usr/bin/env python3
import importlib.machinery, importlib.util, json, os, tempfile, unittest
from pathlib import Path
from unittest.mock import patch
ROOT=Path(__file__).resolve().parents[2]
loader=importlib.machinery.SourceFileLoader('bootlog',str(ROOT/'deploy/image/files/avb-bootlog'))
spec=importlib.util.spec_from_loader(loader.name,loader);m=importlib.util.module_from_spec(spec);loader.exec_module(m)

def ident(n):return f'{n:08x}-1111-2222-3333-444444444444'
class Tests(unittest.TestCase):
 def setUp(self):
  self.tmp=tempfile.TemporaryDirectory();self.root=Path(self.tmp.name);self.boot=self.root/'boot';self.boot.mkdir()
 def tearDown(self):self.tmp.cleanup()
 def test_three_boots_and_size_bound(self):
  for n in range(8):
   d=m.prepare(self.boot,ident(n))
   for i in range(4):m.write_snapshot(d,i,{'text':'x'*(m.LIMIT-100)})
  dirs=list((self.boot/'AVB_BOOT_LOGS').iterdir());self.assertEqual(len(dirs),3)
  self.assertEqual((dirs[0].parent/'boot-1/boot-id').read_text(),ident(7))
  self.assertLess(sum(p.stat().st_size for d in dirs for p in d.iterdir()),512*1024)
 def test_same_boot_does_not_rotate(self):
  d=m.prepare(self.boot,ident(1));m.write_snapshot(d,0,{'a':1})
  self.assertEqual(m.prepare(self.boot,ident(1)),d);self.assertTrue((d/'snapshot-0.json').exists())
 def test_completed_capture_not_repeated(self):
  p=self.root/'proc/sys/kernel/random';p.mkdir(parents=True);(p/'boot_id').write_text(ident(1))
  d=m.prepare(self.boot,ident(1));m.write_snapshot(d,3,{'done':True})
  with patch.object(m,'collect') as collect:
   m.capture(self.boot,self.root,times=(0,));collect.assert_not_called()
 def test_oversize_and_atomic_temp(self):
  d=m.prepare(self.boot,ident(1))
  with self.assertRaises(ValueError):m.write_snapshot(d,0,{'text':'x'*m.LIMIT})
  self.assertFalse((d/'.pending').exists())
  (d/'.pending').write_text('interrupted');m.write_snapshot(d,0,{'ok':True});self.assertFalse((d/'.pending').exists())
 def test_symlink_refused(self):
  (self.boot/'AVB_BOOT_LOGS').symlink_to(self.root,target_is_directory=True)
  with self.assertRaises(OSError):m.prepare(self.boot,ident(1))
 def test_unrelated_files_preserved(self):
  d=m.prepare(self.boot,ident(1));p=d/'my-notes';p.write_text('keep')
  with self.assertRaises(OSError):m.prepare(self.boot,ident(2))
  self.assertEqual(p.read_text(),'keep')
 def test_opt_out(self):
  (self.boot/'AVB_NO_BOOT_LOGS').touch();self.assertIsNone(m.prepare(self.boot,ident(1)))
 def test_full_readonly_and_missing_id_fail_open(self):
  p=self.root/'proc/sys/kernel/random';p.mkdir(parents=True);(p/'boot_id').write_text(ident(1))
  with patch.object(m,'prepare',side_effect=OSError('read-only')):self.assertIsNone(m.capture(self.boot,self.root,times=(0,)))
  (p/'boot_id').unlink();self.assertIsNone(m.capture(self.boot,self.root,times=(0,)))
  with patch.object(m.os,'statvfs') as v:
   v.return_value.f_bavail=0;v.return_value.f_frsize=4096
   self.assertIsNone(m.prepare(self.boot,ident(1)))
 def test_no_private_raw_messages(self):
  secret='password=abc123 SSID=private-wifi ssh-rsa PRIVATE-KEY hostname=secret'
  raw=json.dumps({'MESSAGE':'PermissionError: Permission denied '+secret})
  raw+='\n'+json.dumps({'MESSAGE':'EDID checksum invalid '+secret})
  report=m.collect(self.root,lambda args:raw if args[0]=='journalctl' else 'ActiveState=failed\nResult=exit-code\nExecMainStatus=203\nEnvironment='+secret)
  text=json.dumps(report);self.assertNotIn('abc123',text);self.assertNotIn('private-wifi',text);self.assertNotIn('PRIVATE-KEY',text)
  self.assertEqual(report['kernel_error_categories']['invalid_edid'],1)
  self.assertEqual(report['service_error_categories']['permission_denied'],1)
 def test_permissions_diagnose_rc6_failure(self):
  p=self.root/'usr/local/libexec/avb-boot-banner';p.parent.mkdir(parents=True);p.write_text('test');p.chmod(0o644)
  report=m.collect(self.root,lambda args:'')
  self.assertFalse(report['programs']['/usr/local/libexec/avb-boot-banner']['executable'])
 def test_service_and_install(self):
  self.assertEqual(m.UNIT,(ROOT/'deploy/image/files/avb-bootlog.service').read_text())
  self.assertIn('Type=simple',m.UNIT);self.assertIn('DefaultDependencies=no',m.UNIT)
  self.assertNotIn('Before=multi-user',m.UNIT);self.assertIn('RuntimeMaxSec=240',m.UNIT)
  m.install(self.root);m.install(self.root)
  d=self.root/'etc/systemd/system'
  self.assertTrue((d/'sysinit.target.wants/avb-bootlog.service').is_symlink())
  self.assertEqual((d/'avb-bootlog.service').stat().st_mode&0o777,0o644)
if __name__=='__main__':unittest.main(verbosity=2)
