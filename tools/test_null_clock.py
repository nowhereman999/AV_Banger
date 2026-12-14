#!/usr/bin/env python3
"""No-jack production null clock stays at audio rate; no physical output used."""
import os,subprocess,tempfile,time
from pathlib import Path
root=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as d:
 p=Path(d);env=dict(os.environ);env.pop('COCOMIXER_TEST_PACE',None)
 env['COCOMIXER_TEST_CAPTURE']=str(p/'mix.raw')
 with (p/'log').open('w') as log:
  proc=subprocess.Popen([str(root/'avbangerd'),'-n','-s',str(p/'sock'),'-D','null','-U','off','-H','off','-M','off','-B',d,'-v','off'],env=env,stdout=log,stderr=log)
  try:
   for _ in range(100):
    if (p/'mix.raw').exists():break
    time.sleep(.05)
   assert proc.poll() is None,(p/'log').read_text()
   before=(p/'mix.raw').stat().st_size;start=time.monotonic();time.sleep(1.5)
   frames=((p/'mix.raw').stat().st_size-before)/4;elapsed=time.monotonic()-start
   assert 42000<frames/elapsed<46000,(frames,elapsed)
   print('PASS production null output paced at %.0f frames/s without test pacing flag'%(frames/elapsed))
  finally:
   proc.terminate();proc.wait(timeout=10)
