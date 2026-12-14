# Line Printer VII (PRINT #-2,"PRINTER")

AV_Banger can pretend the bit-banger port is a Radio Shack Line Printer VII
(Tandy 26-1167, same print engine as the DMP-100 / Seikosha GP-100 family).
`PRINT #-2,"PRINTER"` starts a job. Everything you then send to `#-2` is kept
as a temporary `.prn` and, when the job ends, rendered to a **US Letter PDF**
in `/sbdata/print/`. Open that folder from the Mac as:

`smb://192.0.2.110/AVBanger/print/`

(or `smb://avbanger.local/AVBanger`, then the `print/` folder). There is no
password; connect as Guest. See `docs/SHARING.md`.

The 5x7 font is original AV_Banger code (no printer ROM). Soft, slightly
round dots; 80 columns at 10 cpi, 40 at 5 cpi (elongated); 6 lines per inch
for text, 9 for graphics. `CHR$(12)` starts a new PDF page, and a page also
breaks automatically at 11 inches. Both elongated pairs work: `CHR$(14)` /
`CHR$(15)` and `CHR$(31)` / `CHR$(30)`. There is no underline (it would
conflict with elongated type, and the LP VII is documented with width change
rather than underline).

## Starting and ending a job

From BASIC, after the usual `BASIC MODE` hello:

```
PRINT #-2,"PRINTER"
PRINT #-2,"PRINTER 'LETTER'"
PRINT #-2,"LP 'LETTER'"
```

The optional name is 1 to 8 letters or digits (`A-Z`, `0-9`; letters are
taken as capitals). The PDF is `NAME.PDF` (and, while debug is on,
`NAME.PRN`). If that name is already used, the next file is `NAME-2.PDF`,
then `NAME-3.PDF`, and so on: nothing is overwritten. With no name, the
file is dated `YYYYMMDD-HHMMSS`.

The job keeps the current BASIC baud and keeps READY/BREAK held, so ordinary
`PRINT #-2` handshaking still works. A line that is exactly `AT+EXIT`
(spaces and case ignored) ends the job and is **not** written into the page.
The CoCo BREAK key also ends the job and saves whatever has arrived so far,
including a partial last line. There is no idle timeout.

After `AT+EXIT` you are back in BASIC at the same speed. `RESET` is not
needed just to leave the printer.

## Finding the PDF, and the debug `.prn`

While a job is open the bytes are written to a temporary `.prn`. When the
job ends, that file is rendered to PDF. **Debug is on by default** in this
test phase, so both `NAME.PDF` and `NAME.PRN` stay in `/sbdata/print/`.

Once the pages look right, turn debug off so that only the PDF is left:

```
PRINT #-2,"PRINTER DEBUG OFF"
PRINT #-2,"LP DEBUG OFF"
```

That writes `/sbdata/print/debug` (`off`). You can also edit that file
yourself (`off` / `on` / `0` / `1`). The setting is kept across jobs and
across a daemon restart. Turn it back on with `PRINTER DEBUG ON` (or `LP
DEBUG ON`).

When debug is **off**, a successful PDF deletes the `.prn`. If rendering
fails, the `.prn` is kept so the job is not lost. A job is capped at 1 MB;
the PDF of what fitted is still written.

`PRINT #-2,"PRINTER JOB"` (or `LP JOB`) asks the Pi about the last job.
The 32-byte reply (frame `30`, CAPS3 bit `0080`) is 16 signed words for
`AVBRX`: status (0 = ok, 1 = no job yet, 2 = PDF failed), page count, PDF
size as two words (high, then low), then 16 bytes of name, then flags
(bit 0 = the `.prn` was kept, bit 1 = debug is on). Call `USR0(0)` first.

## Control codes (LP VII / DMP-100 family)

| Code | What it does |
|---|---|
| `CR` (`CHR$(13)`) | print the line and advance (Color BASIC's `PRINT #-2` usually sends CR only) |
| `LF` (`CHR$(10)`) | same as CR |
| `FF` (`CHR$(12)`) | start a new PDF page (a convenience; the original printer almost certainly ignored it) |
| `SO` / `US` (`CHR$(14)` / `CHR$(31)`) | elongated (double-width) text; also leaves graphics mode |
| `SI` / `RS` (`CHR$(15)` / `CHR$(30)`) | standard-width text; also leaves graphics mode |
| `SUB` (`CHR$(26)`) | return to the left margin without a line feed (overstrike / graphics) |
| `POS` (`CHR$(16)` + two ASCII digits `00`–`79`) | next character starts at column `nn+1` |
| `ESC POS` (`CHR$(27);CHR$(16);CHR$(h);CHR$(l)`) | next graphics column at `h*256+l` (0–479) |
| `DC2` (`CHR$(18)`) | graphics mode: following bytes 128–255 are 7-dot columns (bit 7 must be set; bit 0 is the top; 128 is blank, 255 is solid) |
| `FS` (`CHR$(28)` + count + pattern) | in graphics mode, repeat the pattern `count` times (`count` 0 means 256) |

A text line wraps at 80 columns (40 when elongated). Graphics wrap at 480
dot-columns. Text and graphics can share a line.

## The sample program

`AVBPRN` is the 21st program on `coco/AVBBASIC.DSK`. On the CoCo:

```
RUN"AVBPRN"
```

It pokes 9600 and sends `BASIC MODE` on the same line (and again after the
title), starts a named job `AVBPRN`, prints a double-width title, a short
line of text, a small graphics box, then `AT+EXIT`. It then sends
`PRINTER JOB` and prints the status and page count. On the Mac, open
`smb://192.0.2.110/AVBanger/print/` and look for `AVBPRN.PDF` (and
`AVBPRN.PRN` while debug is still on).

## For the curious

The interpreter and PDF writer are `src/lpvii.c` / `src/lpvii.h` (font:
`src/lpvii_font.inc`). The capture session is `src/printer.c` /
`src/printer.h`. BASIC words and the `AVBM_PRINTER` mode live in
`src/avbmode.c`. The last-job query is frame `30` in `src/proto1.c`
(CAPS3 `0080`). Tests: `tools/test_printer.py` and the parser cases in
`tools/test_basic.py`. The PDF is 1.4, one Flate DeviceGray image per page
at 252 dpi (4× the printer's 63 dpi vertical pitch), MediaBox 612×792
(US Letter). `zlib` is already linked. The print directory is
`AVB_PRINT_DIR` if set, otherwise `/sbdata/print`.
