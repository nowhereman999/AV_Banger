# GPL-2.0-or-later. Child of test_early_reply13.py.
from pathlib import Path
import os,sys,json
r=Path(__file__).resolve().parents[1];w=Path(os.environ['CASE_DIR'])
sys.path.insert(0,str(r/'tools'))
os.environ.update(AVBFP_TEST_WORK=str(w),AVBFP_ROM_DIR=os.environ['TEST_ROM_DIR'],AVBFP_XROAR=os.environ['TEST_XROAR'])
from fastprint3.xroar_harness import run
from test_fastprint3 import build_lib,feed,frame
lib=build_lib(w/'backend');lib.test_init();calls=[]
def mirror(p):
 calls.append(p);return bytes([0])
def peer(p):return feed(lib,frame(0x33,p))[3:-1]
extra=[(n,'BIN',2,0,(w/(n+'.BIN')).read_bytes()) for n in ['AVBMCORE','AVBMST']]
boot=['LOADM"AVBFPST"','EXEC &HFA12','LOADM"AVBMCORE"','EXEC &HFA15','EXEC &HFA0C','LOADM"AVBMST"','EXEC &HFC00']
ram=int(os.environ['TEST_RAM'])
d,e=run('early', ['PRINT "EARLY REPLY CHECK"','PRINT #-2,"CLOCK"','EXEC &HFC06'],ram=ram,boot_commands=boot,extra_files=extra,peer=peer,mirror_peer=mirror,emu_timeout=90)
assert d is not None
m=len(d)-1
sym={l.split()[0]:int(l.split()[-1][1:],16) for l in (w/'AVBMCORE.sym').read_text().splitlines() if ' EQU $' in l}
print('status',d[0x7fc09&m], 'active',d[0x7fc0a&m], 'calls',len(calls),flush=True)
assert d[0x7fc09&m]==0 and d[0x7fc0a&m]==1
assert len(calls)>2
print('PASS',flush=True)
