#!/usr/bin/env python3
# GPL-2.0-or-later. See docs/EARLY_REPLY13.md for the test-only XRoar fixture.
from pathlib import Path
import argparse, json, os, shutil, subprocess, sys
p = argparse.ArgumentParser()
p.add_argument('--out', type=Path, required=True)
p.add_argument('--rom-dir', type=Path, required=True)
p.add_argument('--xroar', type=Path, required=True)
p.add_argument('--delays', default='baseline,0,16,32,64,90,128,256,512')
a = p.parse_args()
r = Path(__file__).resolve().parents[1]
a.out = a.out.resolve(); a.out.mkdir(parents=True, exist_ok=True)
for script, dest in [('build_mirror12.py','disks12'),('build_mirror3.py','disks3')]:
 subprocess.run([sys.executable,str(r/'tools'/script),'--out',str(a.out/dest)],check=True)
rows=[]
for delay in a.delays.split(','):
 env=dict(os.environ,TEST_ROM_DIR=str(a.rom_dir.resolve()),TEST_XROAR=str(a.xroar.resolve()))
 env.pop('AVB_TEST_REPLY_CYCLES',None)
 if delay!='baseline': env['AVB_TEST_REPLY_CYCLES']=str(int(delay))
 for model, rams in [(1,[16,32,64]),(3,[128,512])]:
  out=a.out/f'c{model}-{delay}'
  shutil.copytree(a.out/('disks12' if model==1 else 'disks3'),out,dirs_exist_ok=True)
  cases=[None] if model==1 else rams
  for ram in cases:
   if model==1:
    args=[str(r/'tools/test_mirror12_rom.py'),'--out',str(out),'--rom-dir',env['TEST_ROM_DIR'],'--xroar',env['TEST_XROAR']]
    env.update(M12_MODEL='1',M12_CASE='cursor')
   else:
    args=[str(r/'tools/test_early_reply3_case.py')]
    env.update(CASE_DIR=str(out),TEST_RAM=str(ram))
   proc=subprocess.run([sys.executable]+args,env=env,capture_output=True,timeout=240)
   (out/f'result-{ram}.log').write_bytes(proc.stdout+proc.stderr)
   for size in rams if ram is None else [ram]:
    log=(out/f'M1R{size}/emulator.log' if model==1 else out/'early/log.txt').read_text()
    injected=delay=='baseline' or 'FAST_ACK_DELAY='+delay+'\n' in log
    row=dict(model=model,ram=size,delay=delay,passed=proc.returncode==0 and injected)
    rows.append(row); print(row,flush=True)
   (a.out/'results.json').write_text(json.dumps(rows,indent=2)+'\n')
   if proc.returncode or not injected:
    print((proc.stdout+proc.stderr).decode(errors='replace'));raise SystemExit(1)
print('PASS',len(rows),'cases')
