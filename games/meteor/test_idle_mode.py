import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'tools'))
from test_basic import Sim,lib,frame
hello=frame(0x1f,bytes([0]));s=Sim();lib.avbmode_rx(s.m,hello,len(hello),0);lib.avbmode_tick(s.m,20);assert s.mode()=='FAST'
lib.avbmode_tick(s.m,6000);assert s.mode()=='AUTO';print('Reproduced: six seconds without title traffic leaves FAST')
s=Sim();lib.avbmode_rx(s.m,hello,len(hello),0);lib.avbmode_tick(s.m,20)
for ms in range(1000,121000,1000):
 lib.avbmode_rx(s.m,hello,len(hello),ms);lib.avbmode_tick(s.m,ms+999);assert s.mode()=='FAST',ms
print('PASS: once-per-second CLOCK traffic keeps production mode machine FAST for two minutes')
