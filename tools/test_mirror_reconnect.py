#!/usr/bin/env python3
"""Silent regressions for CoCo2/MosChip reinstall capture, 11 December 2026."""
import ctypes as C
from test_basic import Sim, lib, frame
lib.avbmode_reconnect.argtypes = [C.c_void_p, C.c_uint32]
lib.avbmode_force.argtypes = [C.c_void_p,C.c_int,C.c_int]
def tick(s,t):
    s.now=t*1000
    lib.avbmode_tick(s.m,t)
def rx(s,b,t):
    s.now=t*1000
    lib.avbmode_rx(s.m,b,len(b),t)
for offset in (0,1,17,19,30,49,60,100,160):
    s=Sim(usb='first',basic_idle=0)
    lib.avbmode_reconnect(s.m,1000)
    for t in range(1000,1000+offset):tick(s,t)
    assert not s.pulses
    rx(s,b'\xff\x00\x00',1000+offset)
    tick(s,1100+offset)
    assert lib.avbmode_mode(s.m)==2 and lib.avbmode_baud(s.m)==38400,(offset,s.logs)
    rx(s,frame(0x33,b'\0'),1101+offset)
    assert s.proto.cmds==[('frame',0x33,b'\0')],s.proto.cmds
print('PASS nine immediate reconnect phases stay FAST38400 and accept probe')
s=Sim(usb='first',basic_idle=0)
lib.avbmode_reconnect(s.m,1000)
for t in range(1000,1251):tick(s,t)
assert s.pulses and s.pulses[0]==1250000,s.pulses
rx(s,b'\xff\x00\x00',1269);tick(s,1300)
assert lib.avbmode_mode(s.m)==3 and lib.avbmode_baud(s.m)==600,s.logs
print('PASS BASIC still receives READY and detects600 after reconnect window')
# Captured bad batch, represented with Linux PARMRK's doubled FF bytes.
stale=bytes.fromhex('ffff ffff 013307c545607260117e02340000caffff013307c545607260117e02340000ca')
rx(s,stale,1400)
assert lib.avbmode_mode(s.m)==2 and lib.avbmode_baud(s.m)==38400
assert not s.proto.cmds,s.proto.cmds
rx(s,frame(0x33,b'\0'),1500)
assert s.proto.cmds==[('frame',0x33,b'\0')],s.proto.cmds
print('PASS captured stale batch discarded across baud recovery; fresh probe accepted, no SFX')
# Interrupted PARMRK and protocol packets cannot leak into next connection.
s=Sim(usb='first');lib.avbmode_force(s.m,2,0)
rx(s,b'\x7e\x01\x33\xff',10)
lib.avbmode_reconnect(s.m,20)
rx(s,frame(0x33,b'\0'),30);tick(s,60)
assert s.proto.cmds==[('frame',0x33,b'\0')],s.proto.cmds
print('PASS reconnect clears partial PARMRK and protocol frame')
