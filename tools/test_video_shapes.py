"""Check the indexed Phase 1 draw layer against hand-specified pixel patterns."""
import ctypes as C
from pathlib import Path
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
class Layer(C.Structure):
    _fields_ = [('width', C.c_int), ('height', C.c_int),
                ('index', C.POINTER(C.c_uint8)), ('coverage', C.POINTER(C.c_uint8)),
                ('pen', C.c_uint8), ('direct_pen', C.c_uint32),
                ('rgb', C.POINTER(C.c_uint32)), ('palette', C.POINTER(C.c_uint32)),
                ('half_x', C.c_int), ('half_y', C.c_int)]

def main():
    with tempfile.TemporaryDirectory() as td:
        lib = Path(td) / 'draw.so'
        subprocess.run(['cc', '-shared', '-fPIC', '-std=c11', '-Wall', '-Wextra', '-Werror',
                        str(ROOT/'avbvideo/vdraw.c'), str(ROOT/'src/vproto.c'), '-o', str(lib)], check=True)
        draw = C.CDLL(str(lib)).avbv_draw_command
        pixels, mask = (C.c_uint8*25)(), (C.c_uint8*25)()
        layer = Layer(5,5,pixels,mask,3)
        for sub, data, expected in [
            (0x51, struct.pack('>4h',0,0,4,4), ['#....','.#...','..#..','...#.','....#']),
            (0x52, struct.pack('>4h',1,1,3,3), ['.....','.###.','.#.#.','.###.','.....']),
            (0x53, struct.pack('>4h',-2,-1,4,3), ['##...','##...','.....','.....','.....']),
            (0x54, struct.pack('>2hB',2,2,1), ['.....','..#..','.#.#.','..#..','.....']),
            (0x55, struct.pack('>2hB',2,2,1), ['.....','..#..','.###.','..#..','.....'])]:
            draw(C.byref(layer), 0x59, b'', 0)
            draw(C.byref(layer), sub, data, len(data))
            assert ''.join('#' if v else '.' for v in mask) == ''.join(expected)
            assert all(p == 3 for p,v in zip(pixels,mask) if v)
    print('PASS clipped fill, box, line, circle and disc pixel patterns')
if __name__ == '__main__':
    main()
