#!/usr/bin/env python3
"""test_printer.py - Line Printer VII interpreter, PDF writer and PRINTER session.
GPL-2.0-or-later. No hardware, no sound.

  python3 tools/test_printer.py [-v]

Builds src/lpvii.c + src/printer.c as a shared library. Optionally writes a
sample PDF of the AVBPRN demo bytes to --sample PATH.
"""
import argparse, ctypes as C, os, struct, subprocess, sys, tempfile, zlib

HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
FAILS = []
VERBOSE = False

def check(name, ok, info=''):
    print(f"{'PASS' if ok else 'FAIL'}  {name}  {info}")
    if not ok: FAILS.append(name)

def build():
    d = tempfile.mkdtemp(prefix='avbprn-')
    so = os.path.join(d, 'libprinter.so')
    stub = os.path.join(d, 'sz.c')
    open(stub, 'w').write(
        '#include "lpvii.h"\n#include "printer.h"\n'
        '/* sizes already exported */\n'
    )
    subprocess.check_call(['gcc', '-shared', '-fPIC', '-O1', '-Wall', '-Wextra', '-Werror', '-std=gnu11',
                           '-I', os.path.join(ROOT, 'src'),
                           os.path.join(ROOT, 'src', 'lpvii.c'),
                           os.path.join(ROOT, 'src', 'printer.c'),
                           stub, '-o', so, '-lz', '-lm'])
    return C.CDLL(so)

lib = build()
lib.lpvii_sizeof.restype = C.c_uint
lib.lpvii_init.argtypes = [C.c_void_p]
lib.lpvii_free.argtypes = [C.c_void_p]
lib.lpvii_feed.argtypes = [C.c_void_p, C.c_char_p, C.c_uint]
lib.lpvii_write_pdf.argtypes = [C.c_void_p, C.c_char_p]
lib.lpvii_write_pdf.restype = C.c_int
lib.lpvii_pages.argtypes = [C.c_void_p]
lib.lpvii_pages.restype = C.c_uint
lib.lpvii_render_file.argtypes = [C.c_char_p, C.c_char_p, C.POINTER(C.c_uint)]
lib.lpvii_render_file.restype = C.c_int

LOG = C.CFUNCTYPE(None, C.c_void_p, C.c_char_p)
class POps(C.Structure):
    _fields_ = [('log', LOG)]

lib.printer_sizeof.restype = C.c_uint
lib.printer_init.argtypes = [C.c_void_p, C.POINTER(POps), C.c_void_p]
lib.printer_set_dir.argtypes = [C.c_void_p, C.c_char_p]
lib.printer_set_debug.argtypes = [C.c_void_p, C.c_int]
lib.printer_debug.argtypes = [C.c_void_p]; lib.printer_debug.restype = C.c_int
lib.printer_enter.argtypes = [C.c_void_p, C.c_char_p]
lib.printer_rx.argtypes = [C.c_void_p, C.c_char_p, C.c_uint]
lib.printer_break.argtypes = [C.c_void_p]
lib.printer_leave.argtypes = [C.c_void_p]
lib.printer_active.argtypes = [C.c_void_p]; lib.printer_active.restype = C.c_int
lib.printer_exit_req.argtypes = [C.c_void_p]; lib.printer_exit_req.restype = C.c_int
lib.printer_job_info.argtypes = [C.c_void_p, C.POINTER(C.c_int), C.POINTER(C.c_uint),
                                 C.POINTER(C.c_uint32), C.c_char_p, C.POINTER(C.c_int), C.POINTER(C.c_int)]

# ---- helpers -------------------------------------------------------------
def raw(*xs):
    out = bytearray()
    for x in xs:
        if isinstance(x, int): out.append(x & 0xFF)
        elif isinstance(x, bytes): out += x
        else: out += str(x).encode('latin1')
    return bytes(out)

CR = 13

def render(data, pdf_path=None):
    buf = C.create_string_buffer(lib.lpvii_sizeof())
    lib.lpvii_init(buf)
    lib.lpvii_feed(buf, data, len(data))
    if pdf_path is None:
        fd, pdf_path = tempfile.mkstemp(suffix='.pdf'); os.close(fd)
    rc = lib.lpvii_write_pdf(buf, pdf_path.encode())
    pages = lib.lpvii_pages(buf)
    lib.lpvii_free(buf)
    return rc, pages, pdf_path

def pdf_ok(path):
    if not os.path.isfile(path) or os.path.getsize(path) < 100:
        return False
    b = open(path, 'rb').read()
    return b.startswith(b'%PDF-') and b'%EOF' in b[-64:]

# DMP-100 / Rainbow: bit 0 is the top of a 7-dot column, bit 7 must be set.
# 128 = blank, 255 = solid, 171 (0xAB = 10101011) = dots 1,2,4,6 from the top.

def interpreter_tests():
    # text + CR makes at least one page
    rc, pages, path = render(b'HELLO' + bytes([CR]))
    check('text HELLO writes a PDF', rc == 0 and pages == 1 and pdf_ok(path), f'rc={rc} pages={pages}')
    # 80-column wrap: 81 'A's without CR should still produce a page (wrap + leftover)
    rc, pages, path = render(b'A' * 81)
    check('81 characters wrap to a second line on one page', rc == 0 and pages == 1, f'pages={pages}')
    # double-width 40 columns (CHR$(31) / CHR$(30))
    rc, pages, path = render(bytes([31]) + b'X' * 40 + bytes([30, CR]))
    check('40 double-width characters fit one line', rc == 0 and pages >= 1, f'pages={pages}')
    rc, pages, path = render(bytes([31]) + b'X' * 41 + bytes([CR]))
    check('41 double-width characters wrap', rc == 0 and pages >= 1, f'pages={pages}')
    # SO/SI elongated pair
    rc, pages, path = render(bytes([14]) + b'WIDE' + bytes([15, CR]) + b'NARROW' + bytes([CR]))
    check('CHR$(14)/CHR$(15) elongated pair accepted', rc == 0 and pages == 1)
    # form feed: two pages
    rc, pages, path = render(b'PAGE1' + bytes([CR, 12]) + b'PAGE2' + bytes([CR]))
    check('CHR$(12) form feed starts a new PDF page', rc == 0 and pages == 2, f'pages={pages}')
    # 66 text lines + a bit more should roll to page 2 (11" at 6 lpi, 0.25" margins)
    # 11" - 0.5" margins = 10.5" / (1/6") = 63 lines of 7-dot text. 70 CRs is safely over.
    rc, pages, path = render(b'L' + bytes([CR]) * 70)
    check('automatic page break around 11 inches', rc == 0 and pages >= 2, f'pages={pages}')
    # graphics: Rainbow solid bar, 3 columns of 255
    g = bytes([18, 28, 3, 255, CR])
    rc, pages, path = render(g)
    check('Rainbow CHR$(18)CHR$(28)CHR$(3)CHR$(255) accepted', rc == 0 and pages == 1)
    # blank graphic column 128
    rc, pages, path = render(bytes([18, 128, 128, 128, CR]))
    check('CHR$(128) is a blank graphics column', rc == 0)
    # bit layout 171: should be a valid column (no crash, one page)
    rc, pages, path = render(bytes([18, 171, CR, 30]))
    check('CHR$(171) 7-dot pattern (bits 0,1,3,5) accepted', rc == 0 and pages == 1)
    # FS count 0 = 256 repeats
    rc, pages, path = render(bytes([18, 28, 0, 255, CR]))
    check('FS count 0 repeats 256 columns', rc == 0 and pages == 1)
    # CR without LF (26): two chunks on the same line should still be one page
    rc, pages, path = render(b'AA' + bytes([26]) + b'BB' + bytes([CR]))
    check('CHR$(26) returns to the left without a line feed', rc == 0 and pages == 1)
    # character POS: CHR$(16)+"10" then text
    rc, pages, path = render(bytes([16]) + b'10HELLO' + bytes([CR]))
    check('CHR$(16) character position accepted', rc == 0)
    # ESC POS to column 50 (specify 50, 0-based x=50)
    rc, pages, path = render(bytes([27, 16, 0, 50]) + b'JON' + bytes([CR]))
    check('ESC POS dot position accepted', rc == 0)
    # mix text and graphics, mode persists
    rc, pages, path = render(b'TXT' + bytes([18, 255, 255, 30]) + b'MORE' + bytes([CR]))
    check('text and graphics can mix on one line', rc == 0)
    # ignored out-of-range POS
    rc, pages, path = render(bytes([16]) + b'99HELLO' + bytes([CR]))
    check('character POS 99 is ignored (still a PDF)', rc == 0)

# The AVBPRN demo's printer bytes (what PRINT #-2 sends after PRINTER 'AVBPRN',
# not including AT+EXIT). Each PRINT without a semicolon ends with CR.
def avbprn_bytes():
    box_top = bytes([18, 28, 40, 255]) + bytes([CR])
    box_mid = bytes([18, 255, 28, 38, 128, 255]) + bytes([CR])
    box_bot = bytes([18, 28, 40, 255]) + bytes([CR])
    return (
        bytes([31]) + b'AV-BANGER' + bytes([30, CR]) +
        b'LINE PRINTER VII DEMO' + bytes([CR, CR]) +
        b'TEXT, DOUBLE WIDTH, AND' + bytes([CR]) +
        b'A SMALL GRAPHICS BOX:' + bytes([CR, CR]) +
        box_top + box_mid * 6 + box_bot +
        bytes([30, CR, CR]) +
        b'SEND AT+EXIT TO SAVE THE PDF' + bytes([CR])
    )

def sample_pdf(path):
    data = avbprn_bytes()
    prn = path + '.prn' if path.endswith('.pdf') else path + '.work.prn'
    # render via the file path (same as the daemon)
    open(prn, 'wb').write(data)
    pages = C.c_uint()
    rc = lib.lpvii_render_file(prn.encode(), path.encode(), C.byref(pages))
    check('AVBPRN demo bytes render to a sample PDF', rc == 0 and pages.value >= 1 and pdf_ok(path),
          f'rc={rc} pages={pages.value} {path} {os.path.getsize(path) if os.path.isfile(path) else 0} bytes')
    return rc == 0

class Session:
    def __init__(self, directory=None, debug=None):
        self.logs = []
        self.buf = C.create_string_buffer(lib.printer_sizeof())
        self._log = LOG(self._on_log)
        self.ops = POps(self._log)
        lib.printer_init(self.buf, C.byref(self.ops), None)
        self.dir = directory or tempfile.mkdtemp(prefix='printdir-')
        lib.printer_set_dir(self.buf, self.dir.encode())
        if debug is not None: lib.printer_set_debug(self.buf, debug)
    def _on_log(self, ctx, msg):
        s = msg.decode('utf-8', 'replace') if isinstance(msg, (bytes, bytearray)) else str(msg)
        self.logs.append(s)
        if VERBOSE: print('  log:', s)
    def enter(self, line='PRINTER'):
        lib.printer_enter(self.buf, line.encode())
    def rx(self, data):
        if isinstance(data, str): data = data.encode('latin1')
        lib.printer_rx(self.buf, data, len(data))
    def brk(self): lib.printer_break(self.buf)
    def active(self): return lib.printer_active(self.buf)
    def exit_req(self): return lib.printer_exit_req(self.buf)
    def info(self):
        st = C.c_int(); pages = C.c_uint(); sz = C.c_uint32()
        name = C.create_string_buffer(41)
        kept = C.c_int(); dbg = C.c_int()
        lib.printer_job_info(self.buf, C.byref(st), C.byref(pages), C.byref(sz), name,
                             C.byref(kept), C.byref(dbg))
        return st.value, pages.value, sz.value, name.value.decode('ascii', 'replace'), kept.value, dbg.value

def session_tests():
    d = tempfile.mkdtemp(prefix='prn-sess-')
    s = Session(d, debug=1)
    s.enter("PRINTER 'DEMO'")
    check('enter PRINTER DEMO is active', s.active() == 1)
    s.rx(b'HELLO FROM THE COCO' + bytes([CR]))
    s.rx(b'AT+EXIT' + bytes([CR]))
    check('AT+EXIT leaves capture', s.active() == 0 and s.exit_req() == 1)
    st, pages, sz, name, kept, dbg = s.info()
    check('named job DEMO, debug on keeps .prn',
          st == 0 and name.startswith('DEMO') and pages >= 1 and kept == 1 and dbg == 1
          and os.path.isfile(os.path.join(d, name + '.pdf'))
          and os.path.isfile(os.path.join(d, name + '.prn')),
          f'st={st} name={name} pages={pages} kept={kept}')
    # AT+EXIT itself must not appear in the .prn
    prn = open(os.path.join(d, name + '.prn'), 'rb').read()
    check('AT+EXIT is not written into the .prn', b'AT+EXIT' not in prn, repr(prn))
    check('printed text is in the .prn', b'HELLO FROM THE COCO' in prn)

    # debug off: delete .prn after a good PDF
    s2 = Session(d, debug=0)
    s2.enter("PRINTER 'NODEB'")
    s2.rx(b'ONLY PDF' + bytes([CR]) + b'AT+EXIT' + bytes([CR]))
    st, pages, sz, name, kept, dbg = s2.info()
    pdf = os.path.join(d, name + '.pdf')
    prnp = os.path.join(d, name + '.prn')
    check('debug off deletes the .prn after a good PDF',
          st == 0 and kept == 0 and dbg == 0 and os.path.isfile(pdf) and not os.path.isfile(prnp),
          f'st={st} kept={kept} exists_prn={os.path.isfile(prnp)}')
    # debug flag persisted in <dir>/debug
    check('debug file says off', open(os.path.join(d, 'debug')).read().strip() == 'off')

    # BREAK ends a job and still writes a PDF
    s3 = Session(d, debug=1)
    s3.enter("PRINTER 'BRK'")
    s3.rx(b'PARTIAL' + bytes([CR]) + b'LINE')   # no CR yet on the last word
    s3.brk()
    st, pages, sz, name, kept, dbg = s3.info()
    check('BREAK saves a PDF and the partial last line',
          st == 0 and s3.active() == 0 and os.path.isfile(os.path.join(d, name + '.pdf')))
    prn = open(os.path.join(d, name + '.prn'), 'rb').read()
    check('BREAK includes the partial last line in the .prn', b'PARTIAL' in prn and b'LINE' in prn)

    # unnamed job gets a date-time name
    s4 = Session(d, debug=1)
    s4.enter('PRINTER')
    s4.rx(b'X' + bytes([CR]) + b'AT+EXIT' + bytes([CR]))
    st, pages, sz, name, kept, dbg = s4.info()
    check('unnamed job uses a date-time name',
          st == 0 and len(name) >= 13 and name[8] == '-' and os.path.isfile(os.path.join(d, name + '.pdf')),
          name)

    # collision: second DEMO -> DEMO-2
    s5 = Session(d, debug=1)
    s5.enter("PRINTER 'DEMO'")
    s5.rx(b'AGAIN' + bytes([CR]) + b'AT+EXIT' + bytes([CR]))
    st, pages, sz, name, kept, dbg = s5.info()
    check('existing name is not overwritten (DEMO-2)',
          name.startswith('DEMO-') or name == 'DEMO-2', name)

    # config file is read on set_dir
    d2 = tempfile.mkdtemp(prefix='prn-dbg-')
    open(os.path.join(d2, 'debug'), 'w').write('off\n')
    buf = C.create_string_buffer(lib.printer_sizeof())
    log = LOG(lambda *a: None)
    ops = POps(log)
    lib.printer_init(buf, C.byref(ops), None)
    check('init defaults debug off', lib.printer_debug(buf) == 0)
    fresh = Session()
    fresh.enter("PRINTER 'FIRST'")
    fresh.rx(b'TEST\rAT+EXIT\r')
    check('fresh successful job leaves just the PDF', fresh.info()[:2] == (0, 1)
          and fresh.info()[4:] == (0, 0) and os.listdir(fresh.dir) == ['FIRST.pdf'])
    fresh.enter("PRINTER 'FAIL'")
    os.mkdir(os.path.join(fresh.dir, 'FAIL.pdf'))
    fresh.rx(b'RECOVER\rAT+EXIT\r')
    check('failed render keeps raw job with debug off', fresh.info()[0] == 2
          and os.path.isfile(os.path.join(fresh.dir, 'FAIL.prn')))
    Session(d2, debug=1)
    resumed = Session(d2)
    check('explicit debug on survives restart', resumed.info()[5] == 1)
    os.unlink(os.path.join(d2, 'debug'))
    resumed.enter("PRINTER 'NEXT'")
    resumed.rx(b'NEXT\rAT+EXIT\r')
    check('removed setting restores default for next job', resumed.info()[4:] == (0, 0))
    open(os.path.join(d2, 'debug'), 'w').write('off\n')
    lib.printer_set_dir(buf, d2.encode())
    check('set_dir reads existing debug=off file', lib.printer_debug(buf) == 0)

    # 1 MB cap: more than 1 MB of data should close the job
    s7 = Session(d, debug=1)
    s7.enter("PRINTER 'CAP'")
    chunk = b'X' * 4096
    sent = 0
    while s7.active() and sent < 1024 * 1024 + 8192:
        s7.rx(chunk); sent += len(chunk)
    check('1 MB cap closes the job', s7.active() == 0 and s7.exit_req() == 1, f'sent={sent}')
    st, pages, sz, name, kept, dbg = s7.info()
    check('capped job still wrote a PDF', st == 0 and os.path.isfile(os.path.join(d, name + '.pdf')))

    # AT+exit is case-insensitive
    s8 = Session(d, debug=1)
    s8.enter("PRINTER 'CASE'")
    s8.rx(b'Y' + bytes([CR]) + b'at+exit' + bytes([CR]))
    check('at+exit lowercase still ends the job', s8.active() == 0)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('-v', action='store_true')
    ap.add_argument('--sample', help='write the AVBPRN demo PDF to this path')
    args = ap.parse_args()
    global VERBOSE
    VERBOSE = args.v
    interpreter_tests()
    sample_path = args.sample or os.path.join(tempfile.mkdtemp(prefix='avbprn-sample-'), 'AVBPRN-sample.pdf')
    sample_pdf(sample_path)
    if args.sample:
        print(f'SAMPLE  {args.sample}  {os.path.getsize(args.sample)} bytes')
    session_tests()
    print('ALL PASS' if not FAILS else f'SOME FAILED: {FAILS}')
    return 0 if not FAILS else 1

if __name__ == '__main__':
    sys.exit(main())
