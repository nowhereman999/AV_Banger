#!/usr/bin/env python3
# GPL-2.0-or-later. Requires the XRoar fast-reply test fixture patch.
from pathlib import Path
import argparse, os, shutil, subprocess
p=argparse.ArgumentParser()
p.add_argument('--out',type=Path,required=True)
p.add_argument('--rom-dir',type=Path,required=True)
p.add_argument('--xroar',type=Path,required=True)
a=p.parse_args();r=Path(__file__).resolve().parents[1]
subprocess.run(['python3',str(r/'tools/build_mirror12.py'),'--out',str(a.out/'disks')],check=True)
for delay in [0,1,2,4,8,16,32,64,80,90,100,110,120,128,256,512]:
 out=a.out/('fast-'+str(delay));shutil.copytree(a.out/'disks',out,dirs_exist_ok=True)
 env=dict(os.environ,AVB_TEST_REPLY_CYCLES=str(delay),M12_MODEL='2',M12_CASE='cursor')
 result=subprocess.run(['python3',str(r/'tools/test_mirror12_rom.py'),'--out',str(out),'--rom-dir',str(a.rom_dir),'--xroar',str(a.xroar)],env=env,capture_output=True)
 (a.out/('fast-'+str(delay)+'.log')).write_bytes(result.stdout+result.stderr)
 if result.returncode:
  print(result.stdout.decode()+result.stderr.decode());raise SystemExit(result.returncode)
 for ram in [16,32,64]:
  assert 'FAST_ACK_DELAY='+str(delay) in (out/f'M2R{ram}'/'emulator.log').read_text(), 'XRoar fast reply fixture is missing'
 print('PASS reply delay',delay,'CPU cycles, CoCo 2 at 16/32/64K',flush=True)
