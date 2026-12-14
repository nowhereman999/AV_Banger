"""Exercise the first fast PRINT after idle with no host keepalive."""
from test_basic import Sim, lib, frame

line = b'MODE 3:CLS 0:FONT 1:RGB 13,6,47:FILL 0,0,640,10:RGB 19,7,50'
assert len(line) + 6 == 65

def receive(sim, packet, at):
    wire = packet.replace(b'\xff', b'\xff\xff')
    lib.avbmode_rx(sim.m, wire, len(wire), at)
    lib.avbmode_tick(sim.m, at + 6)

def idle():
    sim = Sim(usb='first', basic_idle=0, fast_idle=5000)
    receive(sim, frame(0x34, b'\0'), 100)
    assert sim.mode() == 'FAST'
    lib.avbmode_tick(sim.m, 60100)
    assert sim.mode() == 'AUTO'
    sim.proto.cmds.clear()
    return sim

for text in (line[:-1], line, line + b' ', line.ljust(96), b'~'*96):
    body = b'\x01\x37' + text
    packet = frame(0x33, body)
    for split in range(1, len(packet)+1):
        sim = idle()
        receive(sim, packet[:split], 61000)
        if split < len(packet):
            assert not sim.proto.cmds and sim.mode() == 'AUTO'
            receive(sim, packet[split:], 61025)
        assert sim.mode() == 'FAST' and sim.proto.cmds == [('frame', 0x33, body)], split

sim = idle()
receive(sim, packet[:-1], 61000)
lib.avbmode_tick(sim.m, 61201)
receive(sim, packet[:-1] + bytes([packet[-1]^1]), 61500)
assert not sim.proto.cmds and sim.mode() == 'AUTO'
receive(sim, packet, 62000)
assert sim.proto.cmds == [('frame', 0x33, body)]
print('PASS idle, PRISM line 600, every split, max PRINT, expired partial and bad checksum')
