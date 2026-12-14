#!/usr/bin/env python3
# GPL-2.0-or-later. Replay the observed USB READY/BREAK ambiguity.
from test_basic import Sim, lib

sim = Sim(usb='first', basic_idle=0)
sim.run(250)
assert sim.pulses, 'READY pulse required'
# Hardware log: one BREAK 49ms after READY, classified as tentative BASIC600.
lib.avbmode_rx(sim.m, b'\xff\x00\x00', 3, 299)
lib.avbmode_tick(sim.m, 330)
assert lib.avbmode_mode(sim.m) == 3
assert lib.avbmode_baud(sim.m) == 600
# The retry sends another HELLO. Its solitary BREAK escapes tentative BASIC.
lib.avbmode_rx(sim.m, b'\xff\x00\x00', 3, 1000)
lib.avbmode_tick(sim.m, 1100)
assert lib.avbmode_mode(sim.m) == 2
assert lib.avbmode_baud(sim.m) == 38400
print('PASS observed READY+49ms BREAK -> BASIC600 -> second HELLO -> FAST38400')
