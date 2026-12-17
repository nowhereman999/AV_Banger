# Serial port: USB serial adapters and the GPIO UART (1.4, branch `feature/usb-serial`)

AV_Banger talks to the CoCo over one serial line. From this branch on, the daemon finds that line by
itself: **plug a USB-to-RS-232 adapter into any USB port and it is used**, with no configuration. The
Pi's GPIO UART (`/dev/serial0`, through a MAX3232) stays as the fallback, so existing wiring keeps working.

For a direct connection on Pi 3 or Pi 4, we recommend the hardware-tested
**PL2303 USB-to-RS-232 adapter**. See the [tested adapter compatibility table](image/USER_SETUP.md#choose-a-usb-serial-adapter),
including the MosChip MCS7715 direct-connection limitation on Pi 4.

## Levels: the adapter must be RS-232, not TTL

The CoCo's 4-pin DIN "SERIAL I/O" (the bit-banger) is an **RS-232-level** port (bipolar: the line swings several volts either side of ground;
mark/idle = negative). Use a USB adapter with a real RS-232 output (a DB9 adapter such as the
PL2303 "USB-Serial Controller D", FTDI FT232R + driver chip, CH340/CP2102 RS-232 cables) and a DB9 to
DIN cable:

```
CoCo 4-pin DIN "SERIAL I/O"          USB-RS-232 adapter, DB9 male (DTE)
  pin 2 RS-232 IN  (CoCo RX)  <------  pin 3 TXD
  pin 4 RS-232 OUT (CoCo TX)  ------>  pin 2 RXD
  pin 3 GND                   -------  pin 5 GND
  (pin 1 CD: unused)
```

**Never connect a 3.3 V / 5 V TTL "USB-UART" board (bare FTDI/CH340/CP2102 breakout with TX/RX pins)
straight to the CoCo**: the levels and the polarity are wrong. A TTL board would need the same MAX3232
the GPIO wiring uses. GPIO users keep their MAX3232 (README "Wiring", `docs/BUILD.md` section 7);
nothing changes for them. An RS-232 adapter and the MAX3232 drive the line the same way (idle = mark,
held BREAK = space), so the CoCo's printer READY signal and BASIC mode work identically.

## How the port is picked (`-d auto`, the default)

1. The first entry of `/dev/serial/by-id/` in name order (udev's stable names, e.g.
   `usb-Prolific_Technology_Inc._USB-Serial_Controller_D-if00-port0` → `/dev/ttyUSB0`). Any USB port.
2. Any other `/dev/ttyUSB*` / `/dev/ttyACM*` (version order), e.g. when there is no by-id entry, or for
   a second identical adapter: two adapters without a USB serial number share one by-id name.
3. `/dev/serial0` (the GPIO UART) as the fallback.

The log says which port is used, and why:

```
serial: auto: 2 candidates: /dev/serial/by-id/usb-Prolific_Technology_Inc._USB-Serial_Controller_D-if00-port0, /dev/serial0
serial: using /dev/serial/by-id/usb-Prolific_..._D-if00-port0 -> /dev/ttyUSB0 (USB serial adapter, auto; first USB serial adapter)
uart: /dev/serial/by-id/usb-Prolific_..._D-if00-port0 38400 8N1 in / 8N2 out, framing errors marked
```

`journalctl -u cocomixer | grep serial:` (or `-u avbanger`) shows every choice and switch.

## Hotplug

The daemon checks once a second (a stat and an ioctl while on an adapter; a short read of
`/dev/serial/by-id` and `/dev` while on the GPIO fallback; the cost does not show in `top`) and when
the port reports a hang-up:

* **Adapter plugged in while on the GPIO UART** → switches to it within about 1-2 s
  (`serial: using … (…; adapter plugged in)`).
* **Active adapter unplugged** → `serial: lost …`, then the next adapter if one is plugged in
  (`next adapter`), else the GPIO UART (`falling back`). No crash, no service restart.
* **It comes back** → used again (`adapter plugged in`).
* A second adapter plugged in while one is working is **not** taken (the working link is never
  interrupted); it is used when the first one is unplugged.

After every switch the link starts fresh, as at boot: 38400 baud, AUTO mode (BASIC text detection
on, `-A on`), 115200 not active but negotiable again (`AVB_LINK115200=1`), CoCoMp3 settings unchanged
(`-Y on` goes straight back to CoCoMp3 9600). Commands in flight on the old port are dropped. A port
that fails to open (e.g. udev has not set its group yet) is retried after 3 s, then every 30 s.

## Choosing a port yourself

| Way | Effect |
|---|---|
| `-d auto` (default) | as above |
| `-d /dev/serial0` | exactly the 1.3 behaviour: that port only, never switched |
| `-d /dev/serial/by-id/NAME`, `-d /dev/serial/by-path/NAME`, `-d /dev/ttyUSB1` | that device only; if it is unplugged the daemon waits and reopens it when it returns (no fallback) |
| `-d NAME` | a bare name is looked up in `/dev/serial/by-id/`, then `/dev/serial/by-path/`, then `/dev/` |
| `Environment=AVB_SERIAL=…` (with `-d auto`) | same as `-d …`, without editing ExecStart. An explicit `-d PATH` wins over `AVB_SERIAL` |

**Two identical adapters** (same chip and no USB serial number, e.g. two PL2303s) get the same by-id
name, so pick one by the USB socket it is plugged into with its by-path name:

```
ls -l /dev/serial/by-path/          # e.g. platform-3f980000.usb-usb-0:1.2:1.0-port0 -> ../../ttyUSB0
sudo systemctl edit cocomixer       # (avbanger on a migrated Pi) and add:
[Service]
Environment=AVB_SERIAL=platform-3f980000.usb-usb-0:1.2:1.0-port0
```

On a read-only (overlayroot) Pi, make the drop-in in the lower layer (`/media/root-ro/etc/systemd/
system/cocomixer.service.d/`) and reboot, as for every persistent change.

## Drivers and permissions

The Raspberry Pi OS kernel ships the drivers as modules that load by themselves when an adapter is
plugged in: `pl2303`, `ftdi_sio`, `ch341` (CH340/CH341), `cp210x` (CP2102/CP2104), `cdc_acm`
(ttyACM, e.g. some CH9102 and microcontroller adapters), all over `usbserial`. Nothing to install.
udev gives `/dev/ttyUSB*` / `ttyACM*` the group `dialout`; the service runs as `avb` with
`SupplementaryGroups=dialout`, so the daemon can open them. FTDI adapters are switched to
low-latency mode (1 ms instead of 16 ms) when opened.

## What works differently on a USB adapter

* **READY pulses**: the 100 µs BREAK pulse every 250 ms in AUTO becomes about 1-2 ms on USB
  (each BREAK on/off is a USB request). BASIC still sees a short READY. The RX-pin guard
  (`-g`, `/dev/gpiomem`) only exists on the GPIO UART; on USB the pulse is skipped only while bytes
  are already queued.
* **CoCoMp3 replies** (`-y inv`, default) are bit-banged inverted on GPIO14, i.e. only on the GPIO
  UART. On a USB adapter they go out with normal RS-232 polarity, which the CoCoMp3 library does not
  read (as with `-y uart`). CoCoMp3 commands without a reply (play, stop, volume) still work; for
  status queries use the GPIO wiring.
* **BASIC 600/9600 detection** relies on the adapter reporting framing errors and BREAKs in-band
  (PARMRK). USB drivers do this less exactly than the GPIO UART; see "Break reports on USB" below.
* **115200**: same request/confirm as on the GPIO UART (COCOWAR waits ~73 ms before its confirm, far
  more than the USB delay).

## Break reports on USB (lossy-break rules)

**What the PL2303 does.** The GPIO UART (PL011) reports every low stretch on the line exactly: one BREAK
per stretch, so one 600-baud character seen at 38400 is always two or more events, and a lone BREAK can
only be an ML program's wake-up hello. The PL2303 (Linux `pl2303.c`) is different: the BREAK and
framing-error flags come on a separate USB interrupt endpoint, the driver sticks them on *all* bytes of
the *next* bulk data packet and then clears them, and a flag that arrives with no data packet is
simply dropped. So a 600-baud character at 38400 can show up as **one** BREAK, as nothing at all, or
with its flag late on the next byte; and the ML hello can even appear as a plain `00` byte.

**What went wrong (the test first CoCo 3 test of 28e85fe, 19 Nov 2026).** After 15 s without BASIC
text the link went back to AUTO (`BASIC idle`). The next `PRINT #-2` line's first character, sent on a
READY pulse, came through the PL2303 as a single BREAK, which the GPIO rule took for the ML hello →
`FAST 38400 (ML hello)`. FAST sends no READY pulses, so the CoCo waited, and the whole line (`SONG 2`,
`VOL 15`, `STOP MUSIC`) was lost; 5 s later AUTO, and the same again.

**The lossy-break rules** (on for every port except the GPIO UART; `link: break reports lossy` in the
journal; `AVB_SERIAL_BREAKS=exact|lossy` overrides):

* A single BREAK or isolated zero within 50 ms of READY can be either the first
  BASIC character or a machine-code wake signal. The Pi tries 600 baud for
  50 ms. If no further byte arrives, it restores 38,400 before the driver's
  first query. A confirmed BASIC session keeps its selected speed.
* A lone event not lined up with a pulse waits 70 ms of quiet (not 30) before it counts as the hello.
* **BASIC answers on a USB adapter (REV-12):** an answer is `FF` + frame, sent 20 ms after the line, then BREAK (READY) goes back on.
  A USB adapter starts sending late and takes long answers (the 37-byte `HS i` reply) as two 32-byte writes, so BREAK now waits
  for the nominal wire time + 5 ms (+1.5 ms per extra 32-byte write) and for `TIOCSERGETLSR` TEMT (transmitter empty); before
  that BREAK cut off the last bytes and AVBRX returned -32768 (`NO ANSWER`). GPIO UART: unchanged. `AVB_LOG_ANSWERS=1` logs answers.
* **BASIC 600 -> 9600 inside a live session (REV-12):** a binary byte (>= 0x80) read at 600 while CoCoMp3 is enabled used to mean
  "CoCoMp3 traffic" (COCOMP3 at once). Now it switches to BASIC 9600 first (the line it began in is dropped); a real CoCoMp3 frame is
  still recognised at 9600 and enters COCOMP3 on the next valid frame.
* **Listening window speed alternates (REV-12b):** an adapter may show no event at all for a character at the other speed, so
  successive READY windows alternate between the old speed and the other common one (600 <-> 9600). A line at the other speed is read
  in the matching window (a speed change is found within ~0.5 s); garbage in the non-matching window is ignored (up to 3 windows);
  the first letter of such a line goes through the first-line restore rules.
* **Sticky speed (REV-16):** BASIC no longer idles out by default (`-I 0`). The listening windows below run only after
  the sticky speed is lost (`link: speed lost (was BASIC n: ...): looking again`: 3+ bad bytes in one burst, or 2 bad
  bursts within 10 s), for at most 15 s, then plain detection; or after an idle when `-I SEC` is set.
* **BASIC listening (REV-11 rules):** after a BASIC session idles out to AUTO, the Pi switches to the old BASIC speed for
  45 ms around each READY pulse, so the next line at the SAME speed arrives as real text (no letters lost,
  `link: BASIC 600 (BASIC text in the READY window (USB adapter))`). The window only **probes** the old speed, because the
  next line may come at the other one (AVBHIT sets 9600 after a 600 `ROUTE 0,8`; before REV-11 the Pi kept listening at 600,
  lost the 9600 text and the CoCo printed `NO ANSWER`, until `PRINT #-2,"RESET"`):
  * a clean text character in the window is held and an extra READY pulse lets the next one out; after **3** clean text
    characters (or 2 and a CR) BASIC is confirmed at the old speed and the break is held as before;
  * anything else (FF/garbage byte, framing error, a pause longer than 60 ms, 38400 traffic) → `link: BASIC listening off (...)`:
    the old speed is dropped, normal 38400 detection continues (next READY pulse ~60 ms later, then every 250 ms) and the
    letters spent count as lost letters of that first line (restored when only one keyword fits, otherwise dropped, never
    guessed). The listening starts again after the next BASIC idle, at the speed of the session then;
  * after confirming, a framing error / binary byte / no complete line within ~0.5 s drops it the same way;
  * a **BREAK** while listening at 600 is the ML hello → FAST. While listening at **9600** a BREAK may be a 600-baud
    character (that is how the other speed looks), so the Pi waits 40 ms, sends a READY pulse and waits 60 ms: more events =
    BASIC at the other speed (listening off), nothing = the hello → FAST (an ML program that sends its first query right behind
    the hello then needs one retry, as in the other first-contact cases);
  * `RESET`, FAST, a port switch or a restart also end listening.
  Tests: `tools/test_listen_speed.py` (600→9600, 9600→600, same speed again, an adapter that misreads the other speed as a
  printable letter, ML hello after either).
* A first line with lost letters is restored only when exactly one keyword fits (`BASIC first line
  "VOL 15" restored`); otherwise it is dropped, never guessed (e.g. `L 9` could be `VOL 9` or `LOOP 9`
  when two letters could be gone). A reading must rebuild one whole keyword: the start of a keyword put
  back so the line then goes on with the rest of it. Video words count too (`ODE 2:CLS 8` → `MODE 2:…`),
  and a whole word glued in front (`STOP` + `MODE 2`) is not a reading. The number of letters put back
  is limited by the detect timing: one 600-baud character lasts 16.7 ms, so a 13 ms burst of breaks
  means one lost letter (`1 + (ms + 6) × baud / 10000`, at most 8; one more per late break flag).
* A lone clean `00` with nothing else is treated as a BREAK (the hello with its flag lost); in DETECT
  the 9600 short-burst rule after FAST is off, and noise is never replayed as commands.

**Caveats on USB.** An ML program *without* the hello started right after a BASIC session may need one
retry of its first query (end the BASIC part with `PRINT #-2,"RESET"` to avoid this). With no RX
guard and a ~1.5 ms pulse, a query that ends just as a READY pulse goes out can be hit (~1 in 40
start phases from AUTO; the program's retry covers it). At 9600 the first session's first line can
lose up to two letters (dropped unless only one keyword fits).

## Automatic USB receive recovery on appliance images after RC6-r3

On the Pi, check `systemctl status avb-usb-watch` and
`journalctl -b -u avb-usb-watch -u cocomixer`. The daemon's message
"kernel bulk-in stall recovery off" describes the kernel modules only.
The separate watcher uses the stock Linux usbmon module. No custom
drivers, firmware changes, serial probes, periodic CoCo replies or new
CoCo code are required. Silence is normal and never triggers a reset.

The watcher follows the open tty of the cocomixer.service main executable
on a cgroup v2 appliance. It inspects USB completion metadata in memory,
never logging payloads. It handles bulk IN error -32 (EPIPE) only on the
active MosChip 9710:7715 or Prolific 067b:2303 serial endpoint. It skips
the REV-20 patched drivers. The MosChip's parallel endpoint, normal
unplugs and failed writes do not qualify. The Pi 4 Rev 1.1 still needs
a hub for the tested MosChip to enumerate.

For a matching event, the root helper checks the adapter again, claims
only its USB interface, clears the receive halt and asks Linux to bind
the driver again. This briefly interrupts the adapter, including any
parallel function sharing that interface. AV_Banger reopens the tty in
AUTO at 38400. Allow several seconds. A changed tty number is normal.
The watcher allows five attempts per rolling minute, at least two seconds
apart. Check for rate limiting, dropped monitor events or an unconfirmed
reopen in the journal. An unreported freeze cannot be detected this way.

Recovery restores the port, not the previous negotiated speed, buffered
commands or application state. Restart MIRROR or relaunch the CoCo
program if needed. Avoid a fixed tty override when swapping adapters.
The previous REV-20 notes below describe a different kernel implementation.

## USB receive stalls (REV-20): dwc2, stall-recovery modules, slower idle READY

**What happened (1-2 Dec 2026).** After about 17 h of uptime the PL2303's bulk-in endpoint completed one read with
`-EPIPE` (`pl2303 ttyUSB0: usb_serial_generic_read_bulk_callback - urb stopped: -32`). The stock usb-serial generic
read path does not resubmit after that and nothing clears the halt, so the Pi stopped *receiving* from the CoCo
while it still sent READY pulses and answers: BASIC lines and ML commands were simply not seen until the port was
reopened. The Pi 3's USB host driver `dwc_otg` (with its FIQ only simulated on the 64-bit kernel) produced the
stall. The fix has three parts, all staged in `deploy/usbfix` and installed together with one reboot
(`docs/USBFIX_RUNBOOK.md`):

* **dwc2 host driver** (`config.txt`, `[pi3]` `dtoverlay=dwc2,dr_mode=host`): the upstream driver instead of
  `dwc_otg`. Wi-Fi (SDIO) and Bluetooth (UART) are not on USB; the onboard Ethernet is, and works with dwc2.
  dwc2 can cost more CPU on a Pi 3 (no FIQ path): the runbook measures CPU and the daemon's audio counters for an
  hour before and after and has rollback criteria.
* **Stall-recovery modules** (`kmod/usbserial-epipe`, GPL-2.0): patched `usbserial.ko` (generic read path, used by
  `pl2303`, `ftdi_sio`, `ch341`, `cp210x` and others), `pl2303.ko` and `mos7720.ko` in
  `/lib/modules/6.18.50+rpt-rpi-v8/updates/rev20`. On `-EPIPE` they kill the reads, clear the halt and resubmit, at
  most 5 times a minute (then the old behaviour, logged). The journal shows `bulk-in stall recovered (N in this 60 s
  window, M since open)`. `cdc_acm` (ttyACM) already did this.
* **Slower idle READY pulses** (`-W 250:1000`, default): in AUTO the READY pulse (a BREAK on/off, two USB control
  requests on an adapter) goes from every 250 ms to every 1000 ms after 30 s with nothing received, and back to
  250 ms with the first received byte. BASIC still gets READY: a `PRINT #-2` after a long pause waits at most about
  1 s for its first character (XRoar check `tools/xroar_idle_ready.py`: the CoCo's first byte follows a READY pulse
  by 4-23 ms, pulse gap 1000 ms). `-W 250` keeps 250 ms always; `-W 0` sends no pulses. The 30 s stats line has
  `ready_pulses=N`.

At port open the daemon logs `serial: USB adapter VVVV:PPPP; kernel bulk-in stall recovery on (REV-20 modules)` or
`off (stock modules: ...)`.

**MosChip warning.** A MosChip MCS7715 / MCS7720 (`9710:7715`, `9710:7720`, driver `mos7720`) adapter now logs
`serial: WARNING: MosChip MCS77xx adapter ... a PL2303 or FTDI adapter is recommended`. The stock `mos7720`
stops receiving for good after *any* bulk-in error (not only a stall), passes no BREAK/framing flags (BASIC
detection relies on the lossy `00` rule) and is a parallel-port adapter first. It still works, and the REV-20
`mos7720.ko` recovers its stalls, but use a PL2303 or FTDI RS-232 adapter where possible.

## Tested adapters

Tested on a Raspberry Pi 3 Model B (kernel `6.18.50+rpt-rpi-v8`), real CoCo 3, `-d auto`.

| Chip | USB ID | Driver | Device | BASIC 600 over USB | 115200 (COCOWAR) | Notes |
|---|---|---|---|---|---|---|
| Prolific PL2303 "USB-Serial Controller D" (bcdDevice 4.00) | 067b:2303 | pl2303 | `/dev/ttyUSB0`, by-id `usb-Prolific_Technology_Inc._USB-Serial_Controller_D-if00-port0`, by-path `platform-3f980000.usb-usb-0:1.2:1.0-port0` (follows the socket: `…0:1.4:1.0…` in another one) | **PASS** (c24719c, 19 Nov 2026: `PRINT #-2` lines after 30 s pauses, each re-detected) | pending | no USB serial number (two of them would share one by-id name: use by-path). Breaks reported lossily (see above); the lossy-break rules were made on this adapter |
| MosChip MCS7715 parallel + serial adapter | 9710:7715 | mos7720 (loads by itself; kernel says "Moschip 2 port adapter converter detected", one serial port) | `/dev/ttyUSB0`, by-id `usb-9710_7715-if00-port0`, by-path `platform-3f980000.usb-usb-0:1.2:1.0-port0` (and `…usbv2-0:1.2:1.0-port0`) | **PASS** (c24719c, 19 Nov 2026 12:45: `USB detect: 4 breaks, 0 framing errors` → BASIC 600, first line `MUSIC 5` restored, AAC played, then `SONG 2`) | pending | no USB serial number, no manufacturer/product strings. Hotplug 12:41-42: PL2303 unplugged → GPIO UART, MCS7715 plugged in → switched in ~1 s. The mos7720 driver passes received bytes without per-byte BREAK/framing flags (upstream `mos7720.c` uses a plain `tty_insert_flip_string`); the start of a 600-baud character arrives as `00` bytes, which the lossy rule "a lone clean `00` = BREAK" catches, so the same rules work with no special handling. Sending BREAK (READY pulses) works. **REV-20: not recommended** (see "USB receive stalls": the daemon warns at open) |

To record an adapter: `lsusb`, `ls -l /dev/serial/by-id/ /dev/serial/by-path/`,
`udevadm info -q property -n /dev/ttyUSB0 | grep -E 'ID_VENDOR_ID|ID_MODEL_ID|ID_USB_DRIVER|ID_SERIAL'`,
and `journalctl -u cocomixer -b | grep -E 'serial:|uart:|link:'` after a BASIC test.

## Untested adapter?

Any adapter whose driver is in the kernel - a `usb-serial` driver (ttyUSB) or `cdc_acm` (ttyACM) - is
picked up by `-d auto` with nothing to install or configure. It must be an **RS-232-level** adapter
(DB9, ±5-12 V), not a TTL / "USB-UART" board (3.3/5 V; see "Levels" above).

Risks: a counterfeit PL2303 or CH340 can be refused by its driver (`pl2303 … please contact your
supplier`, or no `/dev/ttyUSB*` at all), and some chips report BREAKs and framing errors badly or not at
all. That only affects **detecting BASIC** (600/9600 baud `PRINT #-2` text); machine-code programs at
38400 and the 115200 link (COCOWAR) do not depend on it. If BASIC detection misbehaves, try
`Environment=AVB_SERIAL_BREAKS=lossy` (or `exact`) in the drop-in (`/etc/systemd/system/cocomixer.service.d/`).

Quick check:
1. Plug the adapter into the Pi (CoCo cable on it).
2. `journalctl -u cocomixer | grep serial:` shows `serial: using /dev/serial/by-id/… -> /dev/ttyUSB0 (USB serial adapter, auto; …)`.
3. `lsusb` shows its USB ID (vendor:product).
4. From the CoCo: `PRINT #-2,"BASIC MODE"`, then a line such as `PRINT #-2,"VOL 12:MUSIC 4"`; wait
   30 s and send another line (that tests re-detection after the link went back to AUTO).
   `journalctl -u cocomixer | grep link:` shows `link: BASIC 600` both times.

To report it, give the fields of the table above: chip (from `lsusb` / `dmesg`), USB ID, driver,
device with by-id and by-path names, BASIC 600 result (with the `USB detect:` journal line), 115200 /
COCOWAR result if tried, and anything odd (serial number missing, driver messages).

USB serial drivers in the Pi's kernel (`/lib/modules/$(uname -r)/kernel/drivers/usb/serial`, 6.18.50):
aircable, ark3116, belkin_sa, ch341, cp210x, cyberjack, cypress_m8, digi_acceleport, empeg, f81232,
f81534, ftdi_sio, garmin_gps, io_edgeport, io_ti, ipaq, ipw, ir-usb, iuu_phoenix, keyspan, keyspan_pda,
kl5kusb105, kobil_sct, mct_u232, metro-usb, mos7720, mos7840, mxuport, navman, omninet, opticon, option,
oti6858, pl2303, qcaux, qcserial, quatech2, safe_serial, sierra, spcp8x5, ssu100, symbolserial,
ti_usb_3410_5052, upd78f0730, usb_debug, usb-serial-simple, usb_wwan, visor, whiteheat, wishbone-serial,
xr_serial, xsens_mt (plus `cdc_acm` for ttyACM).

## A first test from the CoCo (BASIC, 38400 link start)

BASIC prints at 600 baud by default (no POKEs); the Pi detects it on the adapter like on the GPIO UART:

```
PRINT #-2,"BASIC MODE"
PRINT #-2,"VOL 12:S 5"
PRINT #-2,"SONG 97"
PRINT #-2,"STOP"
PRINT #-2,"MUSIC 4"
```

On the Pi, `journalctl -u cocomixer -f | grep -E 'serial:|link:|music:'` should show `link: BASIC 600`
and the commands. 115200 is only used by a CoCo 3 machine-code program that asks for it (COCOWAR).
The Pi never boots at 115200 (`-b 38400`); with `AVB_LINK115200=1` (already on the live unit) the program
must first send the hello/wake so a sticky BASIC session becomes FAST at 38400, then the `2C`/`2D`
handshake, and only then set the CoCo port to 115200. See `docs/BASIC.md` ("BASIC mode together with the 115200 link").


## Tests

`tools/test_serial_hotplug.py` simulates adapters with ptys (test-only variables
`AVB_TEST_SERIAL_BYID`, `AVB_TEST_SERIAL_BYPATH`, `AVB_TEST_SERIAL_DEVDIR`, `AVB_TEST_SERIAL_FALLBACK`
point the search at a temp dir): auto order, switch on plug-in within 2 s, fall back on unplug (also
from 115200), switch back, stay on a working adapter, next adapter, ttyACM without by-id,
`AVB_SERIAL` by by-id and by-path name, explicit `-d` never switched, idle CPU. Silent (ALSA null).

Code: `src/uart_linux.c` (candidate list, name lookup, low latency), `src/main_linux.c`
(`port_use` / `port_service` / `port_tick`: open, switch with `dup2` onto the same descriptor, link reset).

### CoCo 1 machine-code timing (11 December 2026)

CoCo 1 MIRROR enables AVB_COCO1_TIMING in the maintained driver. A four-cycle
start-bit extension plus matched receive polling passed on a physical 32 KB
CoCo 1 with MosChip MCS7715 and Prolific PL2303. CoCo 2/3 timing is unchanged.
This resolves the tested CoCo 1 link failure; it does not remove the separate
MosChip kernel USB-stall caveat above. 

### CoCo 3 restart during a 115200 session

On a normal quit, drain queued commands and send `7E 01 33 04 C8` at
115200 before restoring the CPU clock. The Pi replies `7E 01 33 00 CC`
at that speed, then resumes AUTO at 38400 with READY pulses for BASIC.
If reading the reply, use a bounded wait. A client that resets immediately
can finish transmitting the frame and allow the Pi to switch before
sending any new commands. STOPALL controls audio independently.

A CoCo restarted on its own starts negotiating at 38400. On a MosChip
MCS7715 (9710:7715), a line BREAK can reach Linux as a single ordinary
zero. The next VERSION request then arrives at the wrong receive speed.
With the standard AUTO configuration and lossy BREAK handling, AV_Banger
recognizes the captured restart sequence and answers that first request
at 38400. It then allows a normal negotiation back to 115200.

This applies only to a confirmed high-speed session. A pause, STOPALL
or zero on its own leaves the speed unchanged. The detector looks for
a separate zero after at least 40 ms of quiet at a command boundary,
then a 110–230 ms gap and the exact sampled VERSION burst
`E0 FC 00 1C FC` within 10 ms, followed by 4 ms of quiet. A partial
match goes back through the regular parser. Framed payloads and raw
MIDI do not arm the detector. This cannot recover a stalled USB port
that delivers no bytes. New clients should still send the explicit
fast-link exit when quitting normally.
