#!/usr/bin/env python3
"""Hardware-default routing with real rendered samples; GPL-2.0-or-later."""
import ctypes as C
import os
from test_mixer import build, ROOT, load_sfx, sfx_data, render
m=build(os.path.join(ROOT,'src/mixer.c'),'auto')
m.mixer_init(44100);m.mixer_set_output(8,2,None)
m.mixer_set_sink(C.c_void_p(m.test_sink_ptr()));m.mixer_set_limiter(0)
stream=C.c_int.in_dll(m,'stream_on')
def energy():
    m.test_sink_clear();a=render(m,256)
    buf=((C.c_int16*(44100*8))*9).in_dll(m,'sink_buf')
    return any(a),any(buf[8][:512])
stream.value=1
assert energy()==(True,False)
m.mixer_default_output(8)
assert all(m.mixer_bus_route_mask(b)==256 for b in range(1,6))
assert energy()==(False,True)
m.mixer_route_bus(2,0);m.mixer_default_output(0);m.mixer_default_output(8)
assert m.mixer_bus_route_mask(2)==1 and m.mixer_bus_route_mask(1)==256
m.mixer_route_bus_mask(3,257);m.mixer_default_output(0)
assert m.mixer_bus_route_mask(3)==257
m.mixer_route_bus(0,0);m.mixer_default_output(8)
assert all(m.mixer_bus_route_mask(b)==1 for b in range(1,6))
assert energy()==(True,False)
stream.value=0
load_sfx(m,1,sfx_data(1,10000),10000)
v=m.mixer_play_sfx(-1,1,255,1)
assert energy()==(False,True)
m.mixer_default_output(0);assert energy()==(True,False)
m.mixer_set_voice_out(v,0);m.mixer_default_output(8)
assert energy()==(True,False)
m.mixer_stop_all();m.mixer_play_at(1,255,0,128,254)
assert energy()==(False,True)
m.mixer_stop_all();m.mixer_play_at(1,255,0,128,0)
assert energy()==(True,False)
m.mixer_init(44100);m.mixer_set_output(8,2,None);m.mixer_default_output(8)
assert all(m.mixer_bus_route_mask(b)==256 for b in range(1,6))
print('PASS: rendered automatic stream/SFX, live fallback, explicit single/multi/all/voice routes, omitted panned SFX, restart reset')
