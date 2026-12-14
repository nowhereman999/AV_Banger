"""Linux: exercise the production parser through a silent private daemon socket."""
import os
import tempfile
import time
from test_v1 import Daemon, ROOT, frame

for mode in ('off', f'/avbvtest-{os.getpid()}'):
    with tempfile.TemporaryDirectory() as base:
        d = Daemon(os.path.join(ROOT, 'avbangerd'), base, extra=('-v', mode))
        try:
            assert d.ask(1)[:2] == bytes((1, 4))
            c2 = d.ask(13)   # 0040 multi-route + 0080 bus placement + 0100 positions + 0200 SPRASK + 0400 path/fx + 0800 sound + 1000 save + 4000 scale/rotate, always; 2000 SAY if a speech program is found
            assert len(c2) == 2 and c2[0] & 0x1F == 0x1F and c2[0] & 0x40 and c2[0] & 0x80 and c2[1] == 0xC0 | int(mode != "off"), c2.hex()
            assert len(d.ask(14)) == 14 and d.ask(15, 255) == bytes(7)
            none = bytes((0x80, 0, 0, 0, 0, 0, 0, 0))
            assert d.ask(0x13, 0, 0) == none and d.ask(0x13, 1, 0, 1) == none   # SPRASK without a renderer: -32768
            assert d.ask(0x13, 3, 0, 0x01, 0x2C) == none and d.ask(0x13, 9, 0) == none
            assert d.ask(0x13, 0) is None and d.ask(0x13, 0, 0, 0, 0, 0) is None    # wrong length: no answer
            payload = bytes(range(255))
            d.send((b'\x41\xff' + payload)*400 + frame(0xc0,0x56,*range(11)))
            assert d.ask(11, 9, 255) == bytes((9,255))
            info = d.ask(14)
            assert bool(int.from_bytes(info[9:11], 'big')) == (mode != 'off')
            d.send(b'\x40\x56\x01')
            time.sleep(0.25)
            assert d.ask(11, 13) == bytes((13,))
        finally:
            d.stop()
print('PASS SPRASK without a renderer, mixed data, partial timeout, video off and saturated video on')
