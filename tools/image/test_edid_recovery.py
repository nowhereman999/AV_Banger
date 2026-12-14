#!/usr/bin/env python3
"""No hardware: exact quirk matching, ownership, retry and monitor-change cleanup."""
import runpy,tempfile,unittest
from pathlib import Path
root=Path(__file__).resolve().parents[2]
m=runpy.run_path(str(root/'deploy/image/files/avb-edid-recovery'))
raw=bytes.fromhex((root/'tools/tests/insignia-bad-edid.hex').read_text())
# The second Pi 4 capture differs only at offset 32. Its complete hash
# is independently pinned by the helper.
second=raw[:32]+bytes([0x10])+raw[33:]
class Tests(unittest.TestCase):
 def setUp(self):
  self.tmp=tempfile.TemporaryDirectory();self.addCleanup(self.tmp.cleanup)
  self.root=Path(self.tmp.name);self.p=self.root/'card7-HDMI-A-1';self.p.mkdir()
  (self.p/'status').write_text('connected\n');(self.p/'edid').write_bytes(b'')
  self.f=self.root/'debug/7/HDMI-A-1/edid_override';self.f.parent.mkdir(parents=True);self.f.write_bytes(b'')
  self.reads=0;self.value=raw;self.now=0
  def read(p):self.reads+=1;return self.value
  self.r=m['Recovery'](read,self.root/'debug',lambda:self.now)
 def test_exact_match_only(self):
  for sample,expected in [(raw,0x80),(second,0x70)]:
   fixed=m['corrected'](sample)
   self.assertEqual(fixed,sample[:127]+bytes([expected])+sample[128:])
   self.assertEqual(sum(fixed[:128])%256,0)
   self.assertEqual(sum(fixed[128:])%256,0)
   for i in range(256):
    for bit in range(8):
     x=bytearray(sample);x[i]^=1<<bit
     if x not in (raw,second):self.assertIsNone(m['corrected'](x))
   for x in [b'',sample[:128],sample+b'\0',fixed]:self.assertIsNone(m['corrected'](x))
 def test_mixed_variants_rejected(self):
  values=iter([raw,second]);self.r.read=lambda _:next(values)
  self.r.step(self.p);self.assertEqual(self.f.read_bytes(),b'')
 def test_variant_switch_requires_fresh_pair(self):
  self.r.step(self.p);self.value=second
  (self.p/'status').write_text('connected\n');self.r.step(self.p)
  self.assertEqual(self.f.read_bytes(),b'reset')
  self.f.write_bytes(b'');(self.p/'status').write_text('connected\n')
  self.r.step(self.p);self.assertEqual(self.reads,5)
  self.assertEqual(self.f.read_bytes(),m['corrected'](second))
 def test_valid_edid_untouched(self):
  (self.p/'edid').write_bytes(m['corrected'](raw));self.r.step(self.p)
  self.assertEqual(self.reads,0);self.assertEqual(self.f.read_bytes(),b'')
 def test_other_override_untouched(self):
  self.f.write_bytes(b'admin');self.r.step(self.p);self.assertEqual(self.f.read_bytes(),b'admin');self.assertEqual(self.reads,0)
 def test_stable_apply_and_disconnect_cleanup(self):
  self.r.step(self.p);self.assertEqual(self.reads,2);self.assertEqual(self.f.read_bytes(),m['corrected'](raw))
  (self.p/'status').write_text('connected\n');self.r.step(self.p);self.assertEqual(self.reads,3)
  (self.p/'status').write_text('disconnected\n');self.r.step(self.p);self.assertEqual(self.f.read_bytes(),b'reset');self.assertFalse(self.r.owned)
 def test_monitor_swap_without_seen_disconnect(self):
  self.r.step(self.p);(self.p/'status').write_text('connected\n');self.value=b'different display';self.r.step(self.p)
  self.assertEqual(self.f.read_bytes(),b'reset');self.assertFalse(self.r.owned)
 def test_admin_replace_not_removed(self):
  self.r.step(self.p);self.f.write_bytes(b'new admin override');self.r.close();self.assertEqual(self.f.read_bytes(),b'new admin override')
 def test_unstable_read_rejected(self):
  values=iter([raw,b'changed']);self.r.read=lambda _:next(values);self.r.step(self.p);self.assertEqual(self.f.read_bytes(),b'')
 def test_unknown_edid_backoff(self):
  self.value=b'unknown';self.r.step(self.p);self.r.step(self.p);self.assertEqual(self.reads,1)
  self.now=31;self.r.step(self.p);self.assertEqual(self.reads,2)
 def test_io_failure_no_override(self):
  def fail(_):raise OSError('disconnected')
  self.r.read=fail;self.r.step(self.p);self.assertEqual(self.f.read_bytes(),b'')
if __name__=='__main__':unittest.main()
