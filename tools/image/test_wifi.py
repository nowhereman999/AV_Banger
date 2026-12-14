#!/usr/bin/env python3
"""Exercise hardware/kernel selection and module option ordering without root."""
import pathlib, subprocess, tempfile, unittest
ROOT=pathlib.Path(__file__).resolve().parents[2]
class WifiTests(unittest.TestCase):
 def run_loader(self,model,kernel,args=()):
  with tempfile.TemporaryDirectory() as d:
   d=pathlib.Path(d);(d/'model').write_bytes(model.encode()+b'\0')
   source=(ROOT/'deploy/image/files/avb-load-wifi').read_text().replace('/proc/device-tree/model',str(d/'model')).replace('$(uname -r)',kernel).replace('/sbin/modprobe',str(d/'modprobe'))
   (d/'loader').write_text(source)
   (d/'modprobe').write_text('#!/bin/sh\nprintf "%s\\n" "$@"\n');(d/'modprobe').chmod(0o755)
   return subprocess.check_output(['sh',str(d/'loader'),*args],text=True).splitlines()
 def test_pi3_current_kernel_override_last(self):
  self.assertEqual(self.run_loader('Raspberry Pi 3 Model B Rev 1.2','6.18.65+rpt-rpi-v8',['feature_disable=0x282000']),['--ignore-install','brcmfmac','feature_disable=0x282000','feature_disable=0x2282000'])
 def test_other_models_unchanged(self):
  for m in ['Raspberry Pi 3 Model B Plus Rev 1.3','Raspberry Pi 4 Model B Rev 1.5','Raspberry Pi 5 Model B Rev 1.0','']:
   with self.subTest(model=m): self.assertEqual(self.run_loader(m,'6.18.65'),['--ignore-install','brcmfmac'])
 def test_other_kernels_unchanged(self):
  for k in ['6.12.1','6.19.1','7.0.0']:
   with self.subTest(kernel=k):self.assertEqual(self.run_loader('Raspberry Pi 3 Model B Rev 1.2',k),['--ignore-install','brcmfmac'])
if __name__=='__main__':unittest.main()
