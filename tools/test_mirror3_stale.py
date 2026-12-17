#!/usr/bin/env python3
"""GPL-2.0-or-later. Verify the tokenized AVBMIR3 loader in patched XRoar."""
import argparse
import os
from pathlib import Path
import re
import sys

p = argparse.ArgumentParser()
for name in ('out', 'rom-dir', 'xroar'):
    p.add_argument('--' + name, required=True, type=Path)
a = p.parse_args()
w = a.out.resolve()
os.environ.update(AVBFP_TEST_WORK=str(w), AVBFP_ROM_DIR=str(a.rom_dir.resolve()),
                  AVBFP_XROAR=str(a.xroar.resolve()))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'coco'))
from fastprint3.xroar_harness import run
from mkbasdsk import read_dsk


def symbol(file, name):
    text = (w / (file + '.sym')).read_text()
    return re.search(r'^' + name + r' EQU \$([0-9A-F]+)$', text, re.M)[1]


files = read_dsk((w / 'AVBMIR3.DSK').read_bytes())
extra = [(*n.split('.'), *files[n]) for n in ('AVBMIR3.BAS', 'AVBMCORE.BIN', 'AVBMST.BIN')]
# Seed the real hook without negotiating a session. This models a Pi that
# already returned to 38400 while BASIC still has the printer intercept.
resident = ['LOADM"AVBFPST"', 'EXEC &HFA12', 'LOADM"AVBMCORE"', 'EXEC &HFA15',
            'EXEC &H' + symbol('AVBFPST', 'install_hook')]
prompt = '0x' + symbol('AVBMST', 'prompt')
for ram in (128, 512):
    for name, boot, ack, cmd in (
        ('cold', [], True, 'RUN"AVBMIR3"'),
        ('clean-exit', resident, True, 'RUN"AVBMIR3"'),
        ('no-ack', resident, False, 'RUN"AVBMIR3"'),
        ('mirror-no-ack', resident + ['LOADM"AVBMST"'], False, 'EXEC &HFC00:RUN"AVBMIR3"'),
    ):
        data, events = run(f'loader-{name}-{ram}', [cmd], ram=ram, extra_files=extra,
                           boot_commands=boot, exit_reply=ack, trap=prompt, mirror_peer=lambda _: b'\0')
        assert data is not None
        m = len(data)-1
        assert data[0x7fa1b&m] == data[0x7fc09&m] == 0
        assert data[0x7fa1c&m] == data[0x7fc0a&m] == 1
        assert data[0x7fa1f&m] == 32
        assert sum(c == 0x2d for c, _ in events) == 1
        assert 'HDMI MIRROR ACTIVE' in (w/f'loader-{name}-{ram}/screen.txt').read_text()
        print('PASS', name, ram)
for name, line, address, value, status in (
    ('changed', 'POKE &H167,57', 0x167, 57, 230),
    ('saved', 'POKE &HFA24,57', 0xfa24, 57, 226),
    ('mapped', 'POKE &HFA1E,1', 0xfa1e, 1, 226),
    ('busy', 'POKE &HFA2E,1', 0xfa2e, 1, 231),
):
    # A changed saved hook can disable console input. Stop at the
    # recovery routine's final PULS instead of typing through that hook.
    end = 0x400 + len((w/'mirror3_recover.bin').read_bytes()) - 2
    trap = hex(end) if status == 226 else "0x7000"
    data, events = run('guard-'+name, ['LOAD"AVBMIR3"',line+':RUN'], boot_commands=resident,
                       extra_files=extra, exit_reply=False, trap=trap)
    assert data is not None
    m = len(data)-1
    assert data[(0x70000+address)&m] == value
    assert data[0x7fa1c&m] == 1 and data[0x7fa1b&m] == status
    assert not any(c == 0x2c for c, _ in events)
    print('PASS guard', name)
