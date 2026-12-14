"""Verify the video wire lengths against the protocol tables, including maximum uploads."""
import ctypes
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def main():
    with tempfile.TemporaryDirectory() as directory:
        lib = Path(directory) / 'vproto.so'
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-shared',
                        '-fPIC', str(ROOT / 'src/vproto.c'), '-o', str(lib)], check=True)
        proto = ctypes.CDLL(str(lib))
        text = (ROOT / 'docs/VIDEO_PLAN.md').read_text()
        spec = text.partition('### 6.1 Screen')[2].partition('### 6.10')[0]
        lengths = dict((int(op, 16), int(size)) for op, size in re.findall(
            r'^\| `([0-9A-F]{2})` \| [^|]+ \| [^|]*?\[(\d+)\] \|', spec, re.M))
        assert len(lengths) > 70
        for sub in range(256):
            assert proto.vproto_body(0x40, sub) == lengths.get(sub, 0), hex(sub)
            assert proto.vproto_body(0x41, sub) == sub
        for i, size in enumerate([1,1,3,2,2,0,4,3,2,3,2,2,0,0,0,0]):
            assert proto.vproto_header(0x40+i) == size
    print('PASS video header lengths, fixed subcommands, reserved values and 0–255 byte bodies')


if __name__ == '__main__':
    main()
