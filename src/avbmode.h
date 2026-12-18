/* avbmode.h - AV_Banger 1.2 serial link modes (GPL-2.0-or-later).
 *
 * One serial port, two "languages":
 *   FAST  machine code: protocol 1.x bytes at 38400 (7E frames, short commands), two-way.
 *   BASIC CoCo BASIC:   PRINT #-2,"SONG 98" text lines ending in CR at 600 or 9600 baud.
 *
 *   AUTO   (power-on) UART at 38400, Pi TX at mark (idle). ML bytes are executed as in 1.1;
 *          the first executed command or valid 7E frame locks FAST. Every pulse_ms the Pi
 *          gives a short BREAK pulse on its TX ("printer READY") so a BASIC program that
 *          waits for READY can send its first character.
 *   DETECT slow-baud garbage seen at 38400 (framing errors / breaks): the Pi keeps TX at
 *          mark (BASIC stalls after one character), watches the burst, then picks
 *          600 or 9600, reprograms the UART and holds BREAK -> BASIC.
 *          One lone BREAK and nothing else is the ML hello (CoCo holds TX low ~60 ms).
 *   BASIC  UART at 600/9600, TX held in BREAK (= READY for PRINT #-2). Text lines -> commands.
 *          REV-16: the first good line (or BAUD n) makes the speed sticky: no idle drop
 *          (basic_idle_ms = 0, the default; -I SEC brings the old idle back).
 *          Escapes: RESET line, ML hello (one lone BREAK), garbage at another speed
 *          (sticky: 3+ bad bytes in a burst, or 2 bad bursts within 10 s), basic_idle_ms -> AUTO.
 *   FAST   UART at 38400, TX at mark, no pulses, bytes go straight to protocol 1.x.
 *          Escapes: slow-baud garbage -> DETECT, stop-all (0A) -> AUTO,
 *          fast_idle_ms of silence -> AUTO.
 *   DY     1.3 CoCoMp3 (DY-SV5W MP3 module) emulation, only if avbmode_dy() enabled it:
 *          UART at 9600, binary AA CMD LEN DATA SM frames (and optional DFPlayer 7E FF 06 .. EF
 *          frames) go to the platform; no READY pulses. TX held in BREAK when hold_break is set
 *          (the test CoCoMp3 library reads an idle mark line as a stream of zero bytes = "not
 *          connected", so the line must idle at space; the reply is sent inverted by the platform).
 *          Entered from DETECT (a 9600 burst longer than one BASIC character: BREAK is set at
 *          once so the library's query retries instead of reading zeros), from BASIC 9600 (a valid
 *          frame) and from BASIC 600 (a byte >= 0x80, which BASIC text never contains).
 *          Escapes: RESET or any BASIC text line -> BASIC 9600, ML hello (one lone BREAK) -> FAST,
 *          framing errors (other speed) -> AUTO, dy_idle_ms of silence -> AUTO.
 *          home (-Y on): DY replaces AUTO, so every escape to AUTO comes back to DY.
 *
 * Portable: no OS calls. The platform supplies the ops and feeds raw bytes as Linux
 * delivers them with PARMRK|INPCK (FF FF = data FF, FF 00 xx = framing error/break). */
#ifndef AVBMODE_H
#define AVBMODE_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { AVBM_AUTO, AVBM_DETECT, AVBM_FAST, AVBM_BASIC, AVBM_DY, AVBM_MODEM, AVBM_PRINTER };
#define AVBM_PROTO_SWITCH 4 /* control selected a new mode, including AUTO */
#define AVBM_PROTO_RAN     1   /* proto() return bits: a command or a valid frame executed */
#define AVBM_PROTO_STOPALL 2   /*                      stop-all (0A) executed */
#define AVBM_LINE_MAX      96
#define AVBM_OUT_MAX       256   /* bytes one BASIC line can turn into (short words make lines denser) */

typedef struct {
    void (*set_baud)(void *ctx, int baud);    /* reprogram the UART, drop pending input */
    void (*set_break)(void *ctx, int on);     /* hold the Pi TX in BREAK (CoCo sees READY) */
    void (*pulse)(void *ctx);                 /* brief READY pulse (platform may skip it) */
    int  (*proto)(void *ctx, const uint8_t *b, unsigned n); /* protocol 1.x bytes -> AVBM_PROTO_* */
    void (*proto_reset)(void *ctx);           /* drop any half-received protocol command */
    void (*log)(void *ctx, const char *msg);
    /* REV-17: Hayes modem. ev is AVBM_MEV_*; added at the end so older test Ops stay valid if they
     * are rebuilt (test_basic.py / test_cocomp3.py list this field). */
    void (*modem)(void *ctx, int ev, const uint8_t *d, unsigned n);
    /* CAPS3 0080: Line Printer VII capture. ev is AVBM_MEV_*; added at the end. */
    void (*printer)(void *ctx, int ev, const uint8_t *d, unsigned n);
} avbmode_ops_t;

/* 1.3 CoCoMp3 (registered separately, so a platform without it keeps the 1.2 behaviour) */
typedef struct {
    void (*frame)(void *ctx, const uint8_t *f, unsigned n);     /* valid DY frame AA CMD LEN DATA SM */
    void (*dfplayer)(void *ctx, const uint8_t *f, unsigned n);  /* valid DFPlayer frame 7E FF 06 .. EF */
    void (*mode)(void *ctx, int on);                            /* DY mode entered (1) / left (0) */
} avbmode_dy_ops_t;
#define AVBM_DY_FRAME_MAX 260
#define AVBM_MEV_ENTER 1
#define AVBM_MEV_RX    2
#define AVBM_MEV_TICK  3
#define AVBM_MEV_BREAK 4
#define AVBM_MEV_LEAVE 5

typedef struct {
    /* configuration (set after avbmode_init, before use) */
    int fast_baud;              /* 38400 */
    unsigned pulse_ms;          /* AUTO READY pulse period (250); 0 = no pulses */
    unsigned fast_idle_ms;      /* FAST -> AUTO after this much silence (5000); 0 = never */
    unsigned basic_idle_ms;     /* BASIC -> AUTO after this much silence; 0 = never (REV-16 default: the speed is sticky) */
    /* state */
    int mode, origin, baud, brk;
    uint8_t pm;                 /* PARMRK decoder state */
    uint8_t pm_d;
    /* AUTO may receive a whole protocol frame before it can select FAST.
     * DETECT inherits the buffered bytes if a framing error follows. */
    uint8_t hold[255 + 4]; unsigned nhold; uint32_t hold_t, hold_last;
    uint32_t det_t0, det_last; unsigned det_err, det_nz, det_clean;
    uint8_t det_buf[255 + 4]; unsigned det_nbuf;
    char line[AVBM_LINE_MAX + 1]; unsigned nline; int line_bad, line_first, first_runs, first_baud;
    unsigned power_hint, power_samples, power_loss;        /* bounded prefix loss during initial READY detection only */
    uint32_t now, last_rx, last_pulse, mode_t;
    uint32_t n_lines, n_cmds, n_detect, n_hello, n_escape;
    avbmode_ops_t ops; void *ctx;
    void (*ev_fn)(void *ctx, int ev); void *ev_ctx;     /* avbmode_event_hook */
    /* 1.3 CoCoMp3 */
    avbmode_dy_ops_t dy_ops; int dy_on, dy_home, dy_hold, dy_dfp; unsigned dy_idle_ms;
    int det_dy;                         /* DETECT: this burst is a 9600 binary stream (BREAK already set) */
    uint8_t fr[AVBM_DY_FRAME_MAX]; unsigned nfr; uint32_t fr_t;
    uint32_t dy_t, n_dy, n_dy_frames, n_dfp_frames, n_dy_bad;
    /* 1.4 lossy-break ports (USB serial adapters, see avbmode_weak) */
    int weak;                           /* breaks/framing errors may be lost, late or unflagged */
    int det_sync;                       /* DETECT: its first event came right after a READY pulse */
    int det_sync_ms;                    /* ... this many ms after it (-1 = no pulse before) */
    int tentative;                      /* 1 waits for next byte, 2 received traffic, 0 settled */
    uint32_t n_sync_basic;
    uint32_t ready_t; int ready_ok;     /* time of the last real READY pulse in this AUTO spell */
    int listen_baud;                    /* after a BASIC session: listen at its speed around each READY pulse */
    int listening; uint32_t listen_until, n_listen;
    /* REV-11: the listening window does not trust the old speed: a character there is only a probe */
    uint8_t lbuf[4]; unsigned lprobe;   /* clean text characters seen in the window so far (BASIC not confirmed yet) */
    uint32_t lamb_t;
    uint32_t pulse_at; int pulse_soon;   /* REV-11: one READY pulse earlier than the 250 ms rhythm (after a failed listen) */
    int lamb;                           /* a lone BREAK while listening at 9600+: hello or another speed? (probe pulse sent) */
    int lwin, win_baud, lalt, lalt_w;                 /* REV-12b: counts READY pulses; the speed of the current listening window (alternates old/other) */
    int sw_bad;                         /* REV-12: BASIC 600 -> 9600 inside a session: the line the switch began in is dropped (to its CR / 30 ms quiet) */
    int lis_try;                        /* BASIC entered from the window: no complete good line yet */
    unsigned lost_pre; uint32_t lost_t; /* letters of the current line spent on a failed probe */
    uint32_t n_listen_off;
    int first_max;                      /* USB first line: at most this many leading letters lost (detect timing) */
    /* REV-16 sticky BASIC speed: set by a good line (BASIC MODE or any command) or BAUD n; kept through any
     * silence; lost only on clear evidence of another speed (R1: 3+ bad bytes in one burst, R2: 2 bad bursts
     * within 10 s with no good line between), a hello, RESET, stop-all or a forced mode */
    int sticky_baud;                    /* 0 = not confirmed */
    unsigned det_gb;                    /* clean but non-text bytes in the current BASIC burst (sticky only) */
    unsigned bad_bursts; uint32_t bad_t;/* R2: small bad bursts since the last good line, time of the last */
    uint32_t redetect_until;            /* after R1/R2: the alternating windows run until this time, then plain detection */
    uint32_t n_sticky_lost;
    int modem_from, modem_baud;         /* REV-17b: mode and baud at entry; AT+EXIT restores these */
    uint32_t modem_ferr_t;              /* REV-17c: last "wrong speed?" framing log (rate-limited) */
    uint32_t modem_rx_t;                /* REV-17e: last "modem: rx at N" log (rate-limited) */
    uint32_t auto_short_t;              /* last "AUTO ignored protocol 1.x short" log (rate-limited, 2 s) */
    /* REV-17d: a BREAK in modem is watched, not left on immediately. A genuine long ML hello
     * (lone BREAK, held or quiet for MODEM_HELLO_BREAK_MS, no following bytes) leaves to FAST.
     * A short break, framing, or garbage at another speed stays in modem at the same baud. */
    uint32_t modem_brk_t, modem_brk_last;
    unsigned modem_brk_err, modem_brk_nz, modem_brk_clean;
    int printer_from, printer_baud;     /* mode and baud at PRINTER entry; AT+EXIT restores BASIC */
    /* REV-20: slower READY pulses when nothing has been received for a while (less USB control traffic) */
    unsigned pulse_idle_ms;             /* AUTO pulse period after pulse_idle_after_ms without RX; 0 = never slow down */
    unsigned pulse_idle_after_ms;       /* 30000 */
} avbmode_t;

void     avbmode_init(avbmode_t *m, const avbmode_ops_t *ops, void *ctx, uint32_t now_ms);
void     avbmode_rx(avbmode_t *m, const uint8_t *raw, unsigned n, uint32_t now_ms);
unsigned avbmode_tick(avbmode_t *m, uint32_t now_ms);   /* returns ms until it wants the next tick */
void     avbmode_force(avbmode_t *m, int mode, int baud); /* e.g. back to AUTO from a control socket */
void avbmode_reconnect(avbmode_t *m, uint32_t now); /* quiet first READY interval after high-speed exit */
const char *avbmode_name(int mode);
/* enable CoCoMp3: home = DY instead of AUTO (-Y on); idle_ms 0 = never; hold_break = idle the TX at
 * space (inverted replies); dfplayer = also accept DFPlayer frames at 9600 */
void     avbmode_dy(avbmode_t *m, const avbmode_dy_ops_t *ops, int home, unsigned idle_ms, int hold_break, int dfplayer);
/* frame checks (also used by tests): DY frame = AA CMD LEN DATA SM with SM = sum & FF;
 * strict = only the DY-SV5W command set with its lengths (for detection) */
int      avbdy_frame_ok(const uint8_t *f, unsigned n, int strict);
int      avbdfp_frame_ok(const uint8_t *f, unsigned n);   /* 10 bytes 7E FF 06 cmd fb hh ll csh csl EF, or 8 without checksum */
void     avbmode_config(avbmode_t *m, unsigned pulse_ms, unsigned fast_idle_ms, unsigned basic_idle_ms);
/* REV-20: AUTO READY pulses every idle_ms (instead of pulse_ms) once nothing has been received for after_ms.
 * Any received byte or mode change goes back to pulse_ms at once. idle_ms 0 (the avbmode_init default) = off. */
void     avbmode_pulse_idle(avbmode_t *m, unsigned idle_ms, unsigned after_ms);
unsigned avbmode_pulse_period(const avbmode_t *m);   /* the AUTO pulse period in force now (ms) */
void     avbmode_touch(avbmode_t *m, uint32_t now);   /* 1.4: count idle from now (after a WAIT SFX hold, when the CoCo was held BUSY) */
/* 1.4: the port reports breaks / framing errors unreliably (USB serial adapters such as the PL2303:
 * the status flag travels separately from the data and gets lost, attached to the wrong byte, or a
 * slow BASIC character shows up as a single BREAK or a plain zero byte). With weak on:
 *   - a lone BREAK (or zero bytes) within AVBM_SYNC_MS of a READY pulse is a BASIC character (BASIC
 *     only sends right after READY; the machine-code hello is not tied to the pulses);
 *   - a lone BREAK elsewhere is the ML hello only after AVBM_HELLO_Q_MS of quiet;
 *   - a tentative 600 selection with no follow-up byte in 50 ms returns to FAST;
 *   - BASIC entered from one lone event that then sees garbage before any good line goes to FAST
 *     (it was an ML program's hello after all);
 *   - the first line may be restored with several lost letters (unique keyword prefix);
 *   - after a BASIC session times out (BASIC idle), AUTO switches the port to that session's speed
 *     for AVBM_LISTEN_MS around each READY pulse: BASIC only sends right after READY, so the next
 *     line arrives whole, no letter spent on detection. A BREAK there is the ML hello (FAST); any
 *     other byte is 38400 traffic and ends the listening. RESET, FAST and a port switch end it too.
 *   - REV-11: the next BASIC line may come at the OTHER speed (a 9600 program after a 600 session,
 *     e.g. AVBHIT after ROUTE 0,8). So the window only probes: BASIC is entered after three clean
 *     text characters (or two and a CR) in a row, each released with an extra READY pulse, and the
 *     old speed is dropped (normal 38400 detection, no more listening) at the first thing that is not
 *     clean text, a pause, or a BREAK that is followed by more events after a probe pulse when listening
 *     at 9600 (a 600 character read at 9600 looks like a BREAK; with nothing more it is the ML hello). Garbage or a pause before the first complete line after entering also drops it. The
 *     letters spent on a failed probe count as lost letters of the first line (restore as usual).
 * Off (the default, GPIO UART): exactly the 1.2/1.3 behaviour. */
#define AVBM_SYNC_MS     50
#define AVBM_9600_SYNC_USB  100 /* AUTO: 80/F8-family after READY (USB). Wider than AVBM_SYNC_MS: a whole 9600 line can sit in one URB. */
#define AVBM_9600_SYNC_GPIO 10  /* ... and on the GPIO UART (was 3 ms); a 9600 line is ~12 ms if sent without a per-character READY */
#define AVBM_FIRST_MAX   8     /* USB: most leading letters a first BASIC line can lose */
#define AVBM_HELLO_Q_MS  70
#define AVBM_LISTEN_MS   45
#define AVBM_PROBE_MS    60    /* REV-11: wait this long for the next probe character after its READY pulse */
#define AVBM_LAMB_MS     40    /* REV-11: a lone BREAK at 9600: the possible 600-baud character lasts 16.7 ms; the probe pulse goes out after more than 2 character times, so that its answer is a separate burst */
#define MODEM_HELLO_BREAK_MS 40 /* REV-17d: in modem mode, a lone BREAK must be this long (or followed by this much quiet) before it is the ML hello. Longer than a 600-baud character (~16.7 ms) or a brief terminal/speed-mismatch glitch; a CoCoWar hello holds TX low ~60 ms. */
#define AVBM_PULSE_SOON_MS 60  /* REV-11: READY pulse this long after the old speed was dropped (a character in flight is over) */
#define AVBM_PROBE_N     3     /* REV-11: clean text characters that confirm the old speed */
void     avbmode_weak(avbmode_t *m, int on);
/* Link events the platform turns into screen state (the daemon sends the renderer commands; NULL = off):
 *   AVBM_EV_RESET    a BASIC line `RESET` (the program is done): back to the default screen, as VRESET (RESET itself only
 *                    leaves BASIC mode, so a FADE OUT, TINT, sprites or palette would stay for the next program);
 *   AVBM_EV_SESSION  a new BASIC session was detected (AUTO/FAST/CoCoMp3 -> BASIC, or a stale 600 session now at 9600):
 *                    clear FADE and TINT only. Needed as well: a program that was stopped with BREAK never sent RESET,
 *                    and a RESET line can itself be lost while the speed is being found. */
enum { AVBM_EV_RESET = 1, AVBM_EV_SESSION = 2, AVBM_EV_POWEROFF = 3, AVBM_EV_REBOOT = 4 };
void     avbmode_event_hook(avbmode_t *m, void (*fn)(void *ctx, int ev), void *ctx);
/* for tests and logs */
int avbmode_control(avbmode_t *m, const uint8_t *data, unsigned len,
                    const uint8_t *tail, unsigned count);
unsigned avbmode_sizeof(void);
int      avbmode_mode(const avbmode_t *m);
int      avbmode_baud(const avbmode_t *m);
int      avbmode_break(const avbmode_t *m);
int      avbmode_sticky(const avbmode_t *m);   /* REV-16: the sticky BASIC speed, 0 = none */
void     avbmode_modem_ended(avbmode_t *m, int to_auto);  /* REV-17b: AT+EXIT (0 -> previous BASIC) or RESET (1 -> AUTO) */
int      avbmode_modem_basic_ready(const avbmode_t *m);   /* REV-17f: 1 = in modem mode entered from BASIC: keep READY (BREAK) on the Pi TX */
void     avbmode_printer_ended(avbmode_t *m);             /* AT+EXIT / BREAK / cap: back to BASIC at the same speed */

/* BASIC text -> protocol 1.x bytes. Returns the number of commands; *flags gets
 * AVBT_HELLO / AVBT_RESET / AVBT_BAD (something on the line was not understood). */
#define AVBT_HELLO 1
#define AVBT_RESET 2
#define AVBT_BAD   4
#define AVBT_B600  8           /* REV-16: BAUD 600 / BAUD 9600 on the line (switch after it) */
#define AVBT_B9600 16
#define AVBT_MODEM 32          /* REV-17/17b: MODEM / MODEM n word or an AT line */
#define AVBT_PRINTER     64    /* PRINTER / LP ['NAME']: enter capture */
#define AVBT_PRN_DBG_ON  128   /* PRINTER DEBUG ON */
#define AVBT_PRN_DBG_OFF 256   /* PRINTER DEBUG OFF */
#define AVBT_POWEROFF    512   /* POWEROFF NOW: safe Pi shutdown (when enabled) */
#define AVBT_REBOOT      1024  /* REBOOT NOW: safe Pi reboot (when enabled) */
int      avbtext_parse(const char *line, uint8_t *out, unsigned outmax, unsigned *nout, unsigned *flags);
/* number of separate low (space) runs a CoCo sends for character c: start bit + 8N1 */
int      avbtext_low_runs(uint8_t c);

#ifdef __cplusplus
}
#endif
#endif
