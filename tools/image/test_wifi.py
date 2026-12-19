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
 def test_fresh_image_disables_wifi_power_save(self):
  conf=ROOT/'deploy/image/files/avb-wifi-powersave.conf'
  self.assertTrue(conf.is_file())
  settings=[l.strip() for l in conf.read_text().splitlines() if l.strip() and not l.lstrip().startswith('#')]
  self.assertEqual(settings,['[connection]','wifi.powersave = 2'])
  recipe=(ROOT/'deploy/image/install-firstboot.sh').read_text()
  lines=[l for l in recipe.splitlines() if 'NetworkManager/conf.d' in l]
  self.assertEqual(lines,['install -d /etc/NetworkManager/conf.d',
   'install -m644 "$runtime/avb-wifi-powersave.conf" /etc/NetworkManager/conf.d/99-avb-wifi-powersave-off.conf'])
  # Replay just those recipe lines against a disposable root.
  with tempfile.TemporaryDirectory() as d:
   script=chr(10).join(lines).replace('/etc/NetworkManager',d+'/etc/NetworkManager')
   subprocess.run(['bash','-c','set -euo pipefail'+chr(10)+'runtime="$1"'+chr(10)+script,'sh',str(ROOT/'deploy/image/files')],check=True)
   installed=pathlib.Path(d)/'etc/NetworkManager/conf.d/99-avb-wifi-powersave-off.conf'
   self.assertEqual(installed.read_bytes(),conf.read_bytes())
   self.assertEqual(installed.stat().st_mode&0o777,0o644)
if __name__=='__main__':unittest.main()
