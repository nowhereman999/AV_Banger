#!/usr/bin/env python3
# GPL-2.0-or-later. Replay the observed USB READY/BREAK ambiguity.
from test_basic import Sim, lib

for offset in (1, 29, 49, 50):
    for mark in (bytes.fromhex('ff0000'), bytes([0])):
        sim = Sim(usb='first', basic_idle=0)
        sim.run(250)
        assert sim.pulses
        t = 250 + offset
        lib.avbmode_rx(sim.m, mark, len(mark), t)
        lib.avbmode_tick(sim.m, t+26)
        assert lib.avbmode_baud(sim.m) == 600
        lib.avbmode_tick(sim.m, t+76)
        assert lib.avbmode_mode(sim.m) == 2 and lib.avbmode_baud(sim.m) == 38400
        sim = Sim(usb='first', basic_idle=0)
        sim.run(250)
        lib.avbmode_rx(sim.m, mark, len(mark), t)
        lib.avbmode_tick(sim.m, t+26)
        lib.avbmode_rx(sim.m, b'A', 1, t+45)
        lib.avbmode_tick(sim.m, t+110)
        assert lib.avbmode_mode(sim.m) == 3 and lib.avbmode_baud(sim.m) == 600
print('PASS READY-adjacent BREAK/NUL: silent HELLO returns to 38400 before first query, 600 text stays BASIC')

# Sweep the full 250 ms READY period in 1 ms steps. Use the driver's
# 60 ms BREAK and 100 ms quiet interval, with no second query or retry.
from test_basic import ML, run_actor
for model in ('first', 'exact', 'long'):
    for phase in range(250):
        sim = Sim(usb=model, basic_idle=0)
        client = ML([('hello',), ('query', 1)], start_ms=250 + phase)
        run_actor(sim, client, 1500)
        assert client.results == [True], (model, phase, client.results, sim.logs)
    print('PASS', model, '250/250 first queries')
