# AV_Banger Wi-Fi modem (REV-17 / REV-17b / REV-17c / REV-17d / REV-17f)

A Hayes-compatible telnet modem built into the Pi, in the same style as the well-known
retro Wi-Fi modems (Zimodem, RetroWiFiModem, WiModem232, tcpser): existing CoCo terminal
programs talk to it as if a real modem were on the printer port. Written from the published
Hayes AT command set and RFC 854; no code was copied from those projects.
GPL-2.0-or-later.

## Design

The link already has AUTO, DETECT, FAST, BASIC and COCOMP3 (`src/avbmode.c`). Modem is a
mode, `AVBM_MODEM`, that sits beside them rather than replacing them.

* **Entry.** `PRINT #-2,"MODEM"` or `PRINT #-2,"MODEM n"` (after `BASIC MODE`, sent at
  the **current BASIC speed**), or a line that starts with `AT` while the link is already
  in BASIC (so a terminal that just sends `AT`/`ATDT` gets in, at the speed already in
  use). Not detected in AUTO or FAST at 38400: those bytes are protocol 1.x, and `A`
  (`0x41`) must not be stolen. After the entry line, the Pi gives one READY pulse so a
  `PRINT #-2` handshake can finish. **REV-17f:** when modem mode was entered from BASIC,
  the Pi then **holds READY again** (Pi TX in BREAK) while the modem is
  in command mode, so a later `PRINT #-2` from Disk BASIC, such as `PRINT #-2,"AT+EXIT"`, is not
  stuck. Before each modem output toward the CoCo (echo, `OK`, result codes) the Pi lifts READY,
  leaves a short mark gap, sends the bytes, waits until they are on the wire and holds READY
  again. While a call is connected (online, BBS data streaming) READY is not held: TX idles at
  mark, like a real modem. See *Getting out of modem mode* below. The previous mode and the
  baud at entry are remembered (for `AT+EXIT`).
* **`MODEM n` and what you see.** `n` is the serial speed the terminal will use. The
  command itself is sent at the current BASIC speed (officially 600 or 9600). If `n` is
  one of the accepted rates, the Pi replies **`OK` at the old speed**, then switches the
  UART to `n` and enters modem command mode. A short BASIC launcher typically will **not**
  display that `OK` (the printer port is write-only from BASIC). A terminal already open
  at the old BASIC speed would see `OK`, then must change to `n` or the next bytes will be
  garbage. The usual sequence is: send `MODEM n` from BASIC, then start the terminal at
  `n`. Plain `MODEM` (no number) keeps the current speed, as in REV-17. A non-standard
  `n` gets **`ERROR` at the old speed**, the UART does not switch, READY is held again,
  and the link stays in BASIC. BASIC will usually not show that `ERROR` either.
* **Accepted rates.** 300, 600, 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200.
  Linux termios can set every one of these (`B300`…`B115200` in `src/uart_linux.c`). The
  MCS7715 official divisor table lists 300, 600, 1200, 2400, 9600, 19.2k, 38.4k, 57.6k
  and 115.2k; 4800 is omitted from that printed table but is divisor 24 on the same clock
  (`baud = clock / (16 × divisor)`), and Linux `B4800` programs it. Published CoCo
  bit-banger terminals top out at 9600 (Twilight Term); 19200 and above are for a future
  machine-language terminal and are accepted so that program can “just work.”
  `MODEM 115200` is a UART speed switch only: it is **not** the `2C`/`2D` handshake. The
  live unit still starts at 38400; do not start the daemon with `-b 115200`. After a
  115200 Protocol-1 session, BREAK returns AUTO at 38400, then `BASIC MODE` at 9600 (or
  600) and `MODEM n` as usual.
* **Exit (REV-17b, tightened in REV-17d).** Hang-up stays in modem command mode at the
  **same** speed, so you can redial: `ATH`, a dropped carrier (`NO CARRIER`), `ATZ`
  (reload saved settings; **does not** leave modem mode) and `AT&F` (factory; **does
  not** leave) all keep command mode. Leave modem mode with:
  * a genuine long **ML-hello BREAK** (CoCoWar: TX held low ~60 ms). In modem mode the
    link waits for a **lone** BREAK with no following bytes or framing, held or quiet
    for at least `MODEM_HELLO_BREAK_MS` (40 ms) — clearly longer than a 600-baud
    character (~16.7 ms) or a brief glitch from a terminal starting or a speed mismatch.
    That hangs up and goes to **FAST** 38400 (the hello already happened). A short
    break, a burst of breaks, or garbage at another speed (for example a terminal's
    init strings at 600 while the UART is at 9600) is **not** an exit: the Pi stays in
    modem at its speed and logs `modem: bytes at wrong speed?` once per 2 s. USB detect
    and protocol-1.x auto-detect do **not** run in modem mode.
  * a **`RESET`** line typed in command mode — hangs up and returns the link to AUTO
    38400;
  * **`AT+EXIT`** — hangs up if online, then returns to the previous BASIC at the **entry**
    baud (the speed `MODEM` / `MODEM n` was sent at, usually 600 or 9600). If entry was
    not from BASIC, this also goes to AUTO 38400.
  There is no idle timeout: a quiet terminal stays in modem mode, like sticky BASIC.
* **AT set (command mode).** `AT`, `ATDT`/`ATDP` `host[:port]` (default port 23) and the
  same with `"quotes"`, `ATDS=n` (speed-dial), `ATA`, `ATH`, `ATO`, `ATZ` (reload saved;
  stay in command mode), `AT&F` (factory; stay), `AT&W` (save to persistent storage),
  `ATE`, `ATV`, `ATQ`, `ATI`, `ATS0`/`S2`/`S7`/`S12` (read `ATSn?`, write `ATSn=v`),
  `AT&Zn=host[:port]` / `AT&V`, `AT+NET=0|1|2` (raw / telnet / auto), `AT+LISTEN=n`
  (incoming port, 0 = off), `AT+EXIT` (leave modem mode; see Exit above). A bare `RESET`
  line is also accepted in command mode. `+++` with the S12 guard time (default 1 s
  either side) returns to command mode without hanging up.
* **Result codes.** Verbose (`ATV1`, default): `OK`, `CONNECT 9600` (the current modem
  baud), `RING`, `NO CARRIER`, `ERROR`, `NO ANSWER`. Numeric (`ATV0`) uses Hayes / ITU-T
  V.250-style CONNECT numbers (REV-17b; this replaces the short REV-17 set 1/13/21/31,
  which collided with classic Hayes 1 = CONNECT 300 and 13 often = CONNECT 7200):

  | Baud   | ATV0 | Notes                          |
  |--------|------|--------------------------------|
  | 300    | 1    | classic CONNECT                |
  | 600    | 9    |                                |
  | 1200   | 5    |                                |
  | 2400   | 10   |                                |
  | 4800   | 11   |                                |
  | 9600   | 12   | 13 is unused (often CONNECT 7200) |
  | 19200  | 16   |                                |
  | 38400  | 17   |                                |
  | 57600  | 18   |                                |
  | 115200 | 19   |                                |

  Other numerics are unchanged: 0 `OK`, 2 `RING`, 3 `NO CARRIER`, 4 `ERROR`, 8 `NO ANSWER`.
  `ATQ1` stays silent.
* **Telnet.** Default `AT+NET=2` (auto): IAC on port 23, raw TCP otherwise. `AT+NET=1`
  always IAC, `AT+NET=0` always raw. Negotiation: BINARY, SGA, ECHO, NAWS 80×24, TTYPE
  `ANSI`. `IAC IAC` is a literal 255. Incoming calls use the same option as outbound.
* **Incoming.** `AT+LISTEN=n` binds that port on the Pi (`n=0` off, default off). An
  inbound TCP connection sends `RING` (every 3 s). `ATA` answers, or `ATS0` ≥ 1 auto-answers
  after that many rings. One call at a time.
* **Persistence.** `AT&W` writes `/sbdata/modem/config` (or `AVB_MODEM_DIR`), which is on
  the persistent partition, not the overlay.tmpfs. Factory values are used if the file is
  missing. Phonebook entries `AT&Z0`–`AT&Z9` are saved with it.
* **Audio / flow.** All modem work runs on the UART thread (a short-lived helper thread
  only for DNS + connect, so a slow lookup cannot block `+++` or hang-up). Sockets and
  serial writes are non-blocking; bounded 8 KB buffers apply back-pressure on TCP rather
  than blocking the mixer. No mixer lock is taken. `AT&K0` (default) is no flow control;
  `AT&K4` is software XON/XOFF.
* **Files.** `src/modem.c` / `src/modem.h` / `src/modem_rates.h` (AT, telnet, sockets,
  accepted rates and CONNECT numerics); a thin hook in `src/avbmode.c` (`MODEM` / `MODEM n`,
  `AT` lines, `AVBM_MODEM`) and `src/main_linux.c` (poll the sockets with the UART). Tests:
  `tools/test_modem.py` (parser, every rate, bad `n`, redial after hang-up, `AT+EXIT` /
  `RESET` / BREAK, a local fake telnet BBS, `+++`, failed dial, IAC) and the MODEM cases in
  `tools/test_basic.py`. Docs: this file, `BASIC.md`, `PROTOCOL_V1.md`.

## Getting out of modem mode

**From Disk BASIC (REV-17f).** Set the CoCo printer speed to the speed the modem is using
(the `n` of `MODEM n`, or the BASIC speed if you used plain `MODEM`), then:

    PRINT #-2,"AT+EXIT"

Disk BASIC waits for printer READY before every character it sends with `PRINT #-2`. Before
REV-17f modem mode released READY, so this line hung the CoCo (no cursor; BREAK key to get
out). Now, when modem mode was entered from BASIC and no call is connected, the Pi keeps
READY on, so the line goes out. `AT+EXIT` must end with CR, which `PRINT #-2` adds. The Pi
leaves modem mode and returns to **BASIC at the entry baud**, with READY held as usual.
BASIC does not show the modem's `OK`.

A connected call (online, BBS data streaming) is the exception: READY is not held then, so
BASIC cannot send. Use a terminal: `+++`, then `ATH` or `AT+EXIT`.

Speed note: `AT+EXIT` is read at the **modem's current speed**. If you entered with
`MODEM n` and `n` is not the BASIC speed you sent it at, set the CoCo to `n` first
(`POKE 150` = 87 for 600, 1 for 9600, 41 for 1200, 18 for 2400). After `AT+EXIT` the Pi is
back at the **entry** baud, so set the CoCo back to that speed before the next `PRINT #-2`.
If `n` is 19200 or more there is no BASIC `POKE 150` value: leave from a terminal.

**From a terminal (Twilight Term, Ultimaterm, NetMate, ...).** Terminal programs send
without waiting for READY, so they were never stuck. In command mode type `AT+EXIT`. If a
call is connected, first go back to command mode with `+++` (a quiet second, three pluses,
another quiet second), then `AT+EXIT`. A terminal may show a BREAK indication right after a
modem reply (`OK`, echo): that is the Pi putting READY back for BASIC, not received data.

**After `AT+EXIT` the entry baud stays sticky.** The link is BASIC at the speed `MODEM` was
sent at, and stays there (sticky BASIC speed) until `BAUD`, `RESET`, an ML hello or another
speed. If the CoCo is set to a different speed, its `PRINT #-2` lines are not understood.

**Other exits.**
* A **`RESET`** line in command mode hangs up and returns the link to **AUTO 38400**. From
  BASIC it can be sent with `PRINT #-2,"RESET"` (READY is held in modem mode too).
* A genuine long **ML-hello BREAK** (TX low 40 ms or more, a CoCoWar hello is ~60 ms) hangs
  up and goes to **FAST 38400**.
* **Wrong-speed bytes are ignored**: a terminal's init strings or typed text at another speed
  do not leave modem mode; the journal logs `modem: bytes at wrong speed?` at most once per 2 s.

**Recovery if the CoCo and the Pi disagree about the speed** (the recipe that worked on
3 Dec 2026, when the Pi was left in modem mode at 9600):
1. Start the Twilight Term bit-banger disk (**`TWIBB.DSK`** on the FlashAir), set Twilight
   Term to **9600**, and type `AT+EXIT`. The Pi leaves modem mode and returns to BASIC at the
   entry baud (9600 here, which stays sticky).
2. From Disk BASIC, send a `RESET` line at that speed, then put the CoCo back to 600:

       POKE 149,0:POKE 150,1:PRINT #-2,"RESET":POKE 150,87

   The link is AUTO at 38400 again and BASIC at 600 works.

## How to use it from the CoCo

1. Set the CoCo printer-port speed to a **BASIC** rate the Pi already understands, so the
   `MODEM n` line itself arrives cleanly. Official BASIC speeds are 600 and 9600:

       POKE 150,87    ' 600 baud (Color BASIC default)
       POKE 150,1     ' 9600 baud (usual)

   Other published `POKE 150` values exist if you ever talk BASIC at those rates (this
   Pi's BASIC mode only auto-detects 600 and 9600, and `BAUD` only switches those two):

       POKE 150,180   ' 300
       POKE 150,41    ' 1200
       POKE 150,18    ' 2400
       POKE 150,7     ' 4800

   There is no standard `POKE 150` for 19200 and above: send `MODEM 19200` (or faster)
   at 600 or 9600, then start an ML terminal at the new speed.
2. `PRINT #-2,"BASIC MODE"` then `PRINT #-2,"MODEM n"` with `n` = the speed your
   terminal will use (or plain `MODEM` to keep the current BASIC speed). Example at
   9600 BASIC, terminal at 2400:

       POKE 149,0:POKE 150,1
       PRINT #-2,"BASIC MODE"
       PRINT #-2,"MODEM 2400"

   The Pi answers `OK` at 9600 (BASIC will not show it), then switches to 2400.
3. Set the terminal to **n** *before* you start it, then run it (Ultimaterm, Twilight
   Term, NetMate, or any BBS client that talks to a Hayes modem on the bit-banger /
   printer port) at **n**, 8N1, no parity, usually no hardware handshake. Software
   XON/XOFF if you want it: `AT&K4`. A program that sends init strings at a *saved*
   speed (Ultimaterm 4 did this at 600 in the 29 Nov 2026 test) will not knock the Pi
   out of modem mode; change the terminal to `n` and type `AT`. Ultimaterm 4.0's own
   manual says the built-in serial port (bit-banger) only goes up to **2400**; 9600 and
   above are for a Deluxe RS-232 Pak. For 9600 on the bit-banger, use **Twilight Term**
   (confirmed working at 9600 on 29 Nov 2026). A "Printer Baud Rate ... 9600" option
   in Ultimaterm is the printer, not the modem. When clean bytes arrive at the current
   modem speed the journal logs `modem: rx at N` at most once every 2 s, so you can
   confirm a terminal is reaching the Pi after you change speed (without a flood of
   per-keystroke lines). Wrong-speed garbage still logs `modem: bytes at wrong speed?`.
4. Dial as you would a Wi-Fi modem, for example:

       AT
       OK
       ATDT cocotalk.dyndns.org:65500
       CONNECT 2400

   Or `ATDT 192.0.2.10`, or `ATDT "bbs.example.com:23"`. Default port is 23.
   `ATH` hangs up (`NO CARRIER`) and **leaves you in command mode at the same speed**,
   so you can dial again. `+++` (a quiet second, three pluses, another quiet second)
   lets you type `ATH` or `ATO`. To leave the modem and go back to BASIC at the speed
   you entered from, type `AT+EXIT`. To return the link to AUTO 38400, type `RESET`.
   A CoCoWar-style hello BREAK (TX low ~60 ms) still leaves modem and gets FAST. A
   short break or wrong-speed garbage does not.

Speed-dial: `AT&Z0=cocotalk.dyndns.org:65500` then `AT&W`, later `ATDS=0`. Incoming (off
by default): `AT+LISTEN=2323` and `AT&W`; a TCP connection to the Pi on that port rings
the CoCo, `ATA` (or `ATS0=1`) answers.

The sample `AVBMODEM` on `AVBBASIC.DSK` first forces normal CPU speed and `POKE 150,1`
(on the same line as `BASIC MODE`) so the Pi locks 9600, asks for a speed, then pokes
and sends `BASIC MODE` again before `MODEM n`. `POKE 149,0` / `POKE 150,1` is the
correct Color / Extended / Disk BASIC 9600 setting; `POKE 65496,0` only returns the
CPU to 0.89 MHz and does not reset location 150. The on-screen notes already say
Ultimaterm 4's bit-banger max is 2400 and to use Twilight Term for 9600.
