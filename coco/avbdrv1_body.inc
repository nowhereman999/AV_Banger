
;==================================================================
; API (all routines preserve every register except where noted;
; enqueue routines return C=0 queued, C=1 queue full -> command dropped, AVB_DROPS++)
;  AVB_INIT                      reset queue, budget=4, AVB_DAC <- $FF20
;  AVB_SERVICE                   send up to AVB_BUDGET queued bytes (call each frame/IRQ)
;  AVB_FLUSH                     send everything queued now (blocking)
;  AVB_PENDING    -> A=bytes queued
;  AVB_RAW        A=byte         queue one raw byte
;  AVB_SETDAC     A=DAC (bits2-7) update shadow and write $FF20 with bit1=1
;  AVB_TXBUFF X=buffer B=0..255. X advances, B=0, A/CC scratch.
;  AVB_TXINLINE B=0..255. Bytes follow call. X returns just past inline data.
;  AVB_TXBYTE     A=byte         send one byte now, bypassing the queue
;  AVB_LINK_UP    (AVB_LINK576=1 or AVB_LINK115=1) negotiate 57600 or 115200 link. C=0 fast active, C=1 stayed at 38400.
;  AVB_LINK_DOWN  (AVB_LINK576=1 or AVB_LINK115=1) cleanly exit fast link back to 38400. C=0 ok/already 38400, C=1 exit ACK failed.
;  AVB_HELLO                     (AVB_WAKE=1 only) wake a 1.2 Pi into machine-code mode:
;                               ~60 ms BREAK (IRQs masked) + ~100 ms idle. Call before AVB_DETECT.
; --- sound effects (sfx 0-255 = ~/cocomixer/sfx/NNN.wav; voices 0-15, FF = auto)
;  AVB_PLAY       A=sfx          auto voice         80|s (sfx<128, 1 byte) or 01 s
;  AVB_PLAYV      A=voice B=sfx  given voice        02 v s FF 00
;  AVB_LOOP       A=sfx          auto voice, looped 02 FF s FF 01
;  AVB_SFXX       X=ptr to 4 bytes: voice sfx vol flags (b0 loop b1 protect b2 notify end)
;                                                  02 v s vol f
;  AVB_PLAYVOL    A=sfx B=vol    auto voice at vol  07 s vol
;  AVB_STOPV      A=voice        stop voice         03 v
;  AVB_STOPSFX                   stop all sfx       03 FF
;  AVB_VVOL       A=voice B=vol  voice volume       04 v vol
;  AVB_POOL       A=n            auto voices 0..n-1 05 n
;  AVB_SFXVOL     A=vol          default sfx volume 06 vol
; --- mixer
;  AVB_BUSVOL     A=bus B=vol    08 bus vol (0 master 1 stream 2 song 3 MIDI 4 chip 5 live)
;  AVB_MASTER / AVB_MVOL / AVB_SONGVOL / AVB_MIDIVOL / AVB_CHIPVOL / AVB_LIVEVOL  A=vol
;  AVB_DUCK       A=level B=time(1/10 s)            09 lvl t   (ducks stream, songs, chip music)
;  AVB_UNDUCK     A=time                            09 FF t
;  AVB_STOPALL / AVB_PAUSEALL / AVB_RESUMEALL         0A / 0B / 0C
; --- chip music (~/cocomixer/chip/NNN-name.sid|vgm|vgz|mod|xm|s3m|it|nsf|spc|gbs|ay|ym|rad|mus|orc|...)
;  AVB_CHIP       A=tune 1-255 B=flags (b0 loop)    10 n f
;  AVB_CHIPSUB    A=tune B=subtune X=flags (low)    11 n s f
;  AVB_CHIPSTOP   A=fade (1/10 s, 0 = now)          12 t
;  AVB_CHIPPAUSE / AVB_CHIPRESUME                    13 / 14
;  AVB_CHIPSW     A=tune B=fade X=flags (low)       15 n 00 f t  (fade out, then start n)
;  AVB_CHIPSEL    A=subtune (restart current tune)  16 s
;  AVB_CHIPTEMPO  A=percent 10-255 (0 = 100)        17 pct
;  AVB_CHIP16     X=tune 1-65535 B=flags            frame 27
; --- MIDI songs and the MP3/OGG stream
;  AVB_SONG A=song B=flags | AVB_SONGSTOP A=fade | AVB_SONGPAUSE | AVB_SONGRESUME   18 / 19 / 1A / 1B
;  AVB_SONGSW     A=song B=fade X=flags             1C n f t
;  AVB_SONGTEMPO  A=percent                         1D pct
;  AVB_MUSIC A=track (once) | AVB_MLOOP A=track | AVB_MSTOP | AVB_MPAUSE | AVB_MRESUME  20 / 21 / 22 / 23
; --- General MIDI (live). ch = 0-15 (9 = drums); data masked to 0-127
;  AVB_MIDI       X=ptr B=count  28 B bytes...  (1..AVB_QSIZE-3; running status/sysex allowed)
;  AVB_NOTEON     A=ch B=note X=velocity (low byte)   28 03 9c note vel
;  AVB_NOTEOFF    A=ch B=note                         28 03 8c note 40
;  AVB_PROG       A=ch B=program                      28 02 Cc prog
;  AVB_CC         A=ch B=controller X=value           28 03 Bc ctl val
;  AVB_BEND       A=ch X=0-16383 (8192 centre)        28 03 Ec lsb msb
;  AVB_MPANIC                                         29
; --- live chips (emulated on the Pi; 4 slots). Types: 1 SN76489 2 SN76494 3 Sega PSG
;     4 AY-3-8910 5 YM2149 6 SID 6581 7 SID 8580 8 OPL2 9 OPL3 10 YM2413 (OPLL)
;  AVB_LCATTACH   A=slot B=type                     30 sl ty
;  AVB_LCREGS     A=slot B=pairs X=ptr (reg,val)..  31 sl n r v r v ..  (port 0)
;  AVB_LCREGS1    A=slot B=pairs X=ptr              33 sl n ..           (OPL3 port 1)
;  AVB_LCDATA     A=slot B=count X=ptr              32 sl n d ..         (SN76489 bytes)
;  AVB_LCSEL      A=slot  (for AVB_LCW / AVB_LCD)     38 sl
;  AVB_LCW        A=reg B=val                       37 r v   (3 bytes per register)
;  AVB_LCD        A=data byte                       39 d     (SN76489, 2 bytes)
;  AVB_LCVOL      A=slot B=vol X=pan (low; 0 L 128 centre 255 R)   34 sl vol pan
;  AVB_LCRESET    A=slot                            35 sl
;  AVB_TICK       end of frame (tick mode)          36
;  AVB_TICKRATE   X=rate in 1/100 Hz (6000 = 60 Hz NTSC, 5000 PAL, 0 = off)   frame 24
; --- CoCo sound hardware presets (coco/PRESETS.md): attach the emulated chip(s) with the
;     board's clock (frame 23 LCCLOCK) and a pan (34). No new chip cores: existing types only.
;  (AVB_PRESETS=1 only)
;  AVB_LCPRESET   A=first slot 0-3 B=preset         C=1: bad preset, too few slots, queue full
;                1 AVB_P_COCOPSG    CoCo PSG (Ed Snider)  YM2149  2 MHz        1 slot
;                2 AVB_P_GAMEMASTER Game Master Cart      SN76489 4 MHz (MAME guess)   1 slot
;                3 AVB_P_SPEECHPSG  Speech/Sound Cart PSG AY-3-8910 1.789773 MHz      1 slot
;                4 AVB_P_SYMPHONY12 Symphony 12 / Philharmonic-12, 4 x AY 0.894886 MHz,
;                                  slots A..A+3 (A must be 0): L L R R   4 slots
;                5 AVB_P_XSID       CoCo X-SID            SID 8580 1 MHz (MAME guess)  1 slot
;                6 AVB_P_MEGAMINI   MEGA-mini MPI OPL3    YMF262 14.31818 MHz   1 slot
;                7 AVB_P_SUPERSPRITE SuperSprite FM+      YM2149 2 MHz + YM2413 3.579545 MHz, 2 slots
;                8 AVB_P_SIRSOUND   SirSound              SN76489 3.579545 MHz  1 slot
;  AVBPRESET slot,preset            macro: lda #slot / ldb #preset / lbsr AVB_LCPRESET
; --- queued frames (setup / sync; no reply)
;  AVB_FRAME      A=cmd B=count (0-8) X=data        7E len cmd data chk
;  AVB_CUE        A=id 0-7 X=ms (chip tune time)    frame 20 id 00 00 msH msL
;  AVB_CUEROW     A=id B=order X=row (low byte)     frame 20 id 01 order row
;  AVB_CUECLR                                       frame 21
;  AVB_MONO       A=0 stereo / 1 mono               frame 26
; --- queries: flush, send, wait for the reply with IRQs masked (main loop only).
;     C=0 ok, C=1 no/bad reply. Reply data (after 7E len cmd) at AVB_RX+3.
;  AVB_QUERY      A=cmd B=count X=data -> A=reply data length
;  AVB_DETECT     -> A=major B=minor X=capability bits (C=1: not found, ~0.5 s)
;  AVB_EVENT      -> A=type (0 = none) B=a X=b<<8|c   (one event per call)
;                   1 CHIP_END a=tune  2 CHIP_LOOP a=tune c=count  3 SONG_END a=song
;                   4 SONG_LOOP  5 STREAM_END  6 CUE a=id b=bus(4 chip,2 song)
;                   7 VOICE_END a=voice b=sfx  8 LOAD_FAIL b=number  $7F OVERFLOW
;  AVB_STATUS     -> A=chip state B=events waiting   (full reply at AVB_RX+3)
;  AVB_CHIPSTAT   -> A=state(0 stop 1 play 2 pause 3 load; b7 loop) B=tune X=order<<8|row
;  AVB_SONGSTAT   -> A=state B=song
; --- outputs (AVB_OUTS=1 only; Pi 1.3+: AVB_DETECT B >= 3). out 0 = main, 1-4 USB sockets,
;     8 = HDMI, FF = all present outputs. Speakers: 0 FL 1 FR 2 LFE (sub) 3 FC 4 RL (surround L)
;     5 RR 6 RLC (back L) 7 RRC. Angle: 00 front, 40 right, 80 back, C0 left.
;  AVB_PAN        A=voice B=pan (00 L 80 C FF R)    0D v pan
;  AVB_PLAYAT     X=ptr to 4 bytes: sfx vol pan out 0E s vol pan out
;  AVB_PLAYSPK    X=ptr to 4 bytes: sfx vol spk out 3C s vol spk out   (one speaker only)
;  AVB_PLAYROOM   X=ptr to 4 bytes: sfx vol angle out  3D s vol ang out
;  AVB_OUTVOL     X=ptr to 3 bytes: out lvol rvol   0F out l r
;  AVB_SPKVOL     X=ptr to 3 bytes: out spk vol     3E out spk vol
;  AVB_VOUT       A=voice B=out                     3A v out
;  AVB_ROUTE      A=bus B=out (bus as AVB_BUSVOL; 0 = all)  3B bus out
;  AVB_ANGLE      A=voice B=angle                   3F v angle
;  AVB_OUTQ       -> A=9, channels of outputs 0-8 at AVB_RX+3 (0 = absent)   frame 0C
;  AVB_ROUTEM     A=bus X=output mask: bit n = output n (0-8), $8000 = all wired  24 bus mH mL
;                 (1.4 multi-route: first check CAPS2 bit $0040 - AVB_QUERY A=$0D, or AVB_CAPS2
;                 with AVB_VIDEO=1; AVB_ROUTE with one output or $FF works on every 1.3+ Pi)
;  AVB_ROUTES     -> A=10, route masks (H L) of buses 1-5 at AVB_RX+3          frame 10
;  AVB_PLACE      A=bus X=mode:pos (H = 0 front, 1 room angle, 2 speaker, 3 speaker mask; L = pos)
;                 1.4 bus placement on surround outputs (CAPS2 bit $0080)         25 bus mode pos
;  AVB_PLACES     -> A=10, placement (mode pos) of buses 1-5 at AVB_RX+3        frame 11
; --- positions (AVB_SEEKS=1 only; Pi 1.4 with CAPS2 bit $0100). Bus 1 = stream music, 2 = songs.
;     A position past the end ends the track/song (or wraps, if it loops). Percent: of the length.
;  AVB_SEEK       A=bus B=ms bits 23-16 X=ms bits 15-0          26 bus 00 pH pM pL
;  AVB_SEEKPC     A=bus X=hundredths of a percent (0-10000)     26 bus 01 00 xH xL
;  AVB_PLAYPOS    X=ptr to 8 bytes: bus nH nL flags(b0 loop) mode(0 ms, 1 %) pH pM pL   27 + 8 bytes
;                 (bus 1: music track n 1-9999; bus 2: song n 1-255)
;  AVB_POS        A=bus -> A=10, reply at AVB_RX+3: bus state posB3..B0 totB3..B0     frame 12
;                 (ms, big endian; state 0 stop 1 play 2 pause 3 load; total 0 = unknown)
;==================================================================

;---------------- variables ----------------
        ifeq AVB_MINIMAL
AVB_Q      rmb  AVB_QSIZE
AVB_HEAD   rmb  1            ; written only by enqueue
AVB_TAIL   rmb  1            ; written only by AVB_SERVICE
AVB_BUDGET rmb  1            ; max bytes per AVB_SERVICE call (default 4)
AVB_BUSY   rmb  1
AVB_DAC    rmb  1            ; DAC shadow, bits 2-7 used
AVB_DROPS  rmb  1            ; count of dropped commands (wraps)
AVB_N      rmb  1
AVB_NH     rmb  1
AVB_T      rmb  6            ; enqueue scratch
AVB_TMO    rmb  1
AVB_TMO0   rmb  1            ; reserved for source compatibility
AVB_RXN    rmb  1            ; bytes in the last reply
AVB_FB     rmb  11           ; frame build buffer (len cmd data[8] chk)
AVB_QD     rmb  5            ; data for built-in frames
AVB_RX     rmb  AVB_RXMAX     ; last reply frame
        ifne   AVB_PRESETS
AVB_PR     rmb  6            ; AVB_LCPRESET frame data: slot type hz(4)
AVB_PRN    rmb  1            ; AVB_LCPRESET chips left
        endc
        ifne   AVB_LINK576+AVB_LINK115
AVB_LINK_ACTIVE rmb 1        ; 0 = 38400, 1 = fast link (57600 or 115200)
avb_rxcnt       rmb 1        ; max bytes for fast RX (default AVB_RXMAX)
        endc

;------------------------------------------------------------------
        else
AVB_DAC    rmb 1
        endc
AVB_INIT pshs   a
        ifeq AVB_MINIMAL
        clra
        sta    AVB_HEAD
        sta    AVB_TAIL
        sta    AVB_BUSY
        sta    AVB_DROPS
        lda    #4
        sta    AVB_BUDGET
        endc
        ifne   AVB_LINK576+AVB_LINK115
        clr    AVB_LINK_ACTIVE
        lda    #AVB_RXMAX
        sta    avb_rxcnt
        endc
        lda    >$FF20
        anda   #$FC
        sta    AVB_DAC
        puls   a,pc

AVB_SETDAC pshs a
        anda   #$FC
        sta    AVB_DAC
        ora    #2           ; keep the serial line at mark
        sta    >$FF20
        puls   a,pc

;------------------------------------------------------------------
; Send a complete write-only stream. No operation for B=0. Do not call from IRQ.
; Drain prior traffic, then exclude AVB_SERVICE between bytes without masking
; interrupts across an entire buffer. Only one producer, as for AVB_QUERY.
AVB_TXINLINE
        PULS   X
        BSR    AVB_TXBUFF
        JMP    ,X
AVB_TXBUFF
        TSTB
        BEQ    @done
        IFEQ   AVB_MINIMAL
        LDA    AVB_HEAD
        CMPA   AVB_TAIL
        BEQ    @lock
        LBSR   AVB_FLUSH
@lock   INC    AVB_BUSY
        ENDC
        IFNE   AVB_LINK576+AVB_LINK115
        TST    AVB_LINK_ACTIVE
        BNE    @loopf
        ENDC
@loop   LDA    ,X+
        BSR    AVB_TXBYTE
        DECB
        BNE    @loop
        IFNE   AVB_LINK576+AVB_LINK115
        BRA    @unlock
@loopf  LDA    ,X+
        LBSR   avb_txfast
        DECB
        BNE    @loopf
@unlock
        ENDC
        IFEQ   AVB_MINIMAL
        CLR    AVB_BUSY
        ENDC
@done   RTS

; AVB_TXBYTE: A out at 38400 8N1. IRQ+FIRQ masked only for the byte:
;   0.89 MHz: 210 cyc start..stop edge, ~236 cyc masked, 267 cyc (271 RMW) incl. lbsr/rts
;   1.79 MHz: 419 cyc start..stop edge, ~445 cyc masked, 476 cyc (480 RMW) incl. lbsr/rts
;   (6809 / 6309-emulation cycles, summed from lwasm 4.24 cycle tables)
;   Preserves all registers. Caller-dependent stop gap; shortest AVB_QUERY gap is 63 cycles (67 RMW).
;------------------------------------------------------------------
AVB_TXBYTE pshs cc,a,b       ; 8
        ifne   AVB_LINK576+AVB_LINK115
        tst    AVB_LINK_ACTIVE
        lbne   avb_txfast_in
        endc
        ifne   AVB_RMW
        ldb    >$FF20       ; 5
        else
        ldb    AVB_DAC       ; 5
        endc
        andb   #$FC         ; 2
        lsrb                ; 2  DAC>>1, bit0 = 0
        pshs   b            ; 6
        orcc   #$50         ; 3  mask IRQ and FIRQ
        ifne AVB_RMW
        ldb    ,s           ; retain qualified RMW stop spacing for helpers
        endc
        lslb                ; 2  B = DAC, bit1 = 0
        stb    >$FF20       ; 5  start bit = edge 0
        AVBTXBITS
        ifne AVB_STOP2
; Start of mark was the last AVBTXBITS write. Hold >=2 bit times even
; before returning; do not depend on the caller for stop-field duration.
        ifne FAST
        @PAD94
        else
        @PAD47
        endc
        endc
        leas   1,s          ; 5
        puls   cc,a,b,pc    ; 10

        ifeq AVB_MINIMAL
;------------------------------------------------------------------
; Enqueue. avb_enq: B = count (1..6) of bytes in AVB_T. Commit is atomic.
; avb_enqv: AVB_NH header bytes from AVB_T, then AVB_N bytes from X (0..255).
; Entry stubs all do pshs a,b and finish through avb_go / avb_gov.
; Cost ~140 cyc for a 1-byte command, +25 cyc per extra byte. No IRQ masking.
;------------------------------------------------------------------
avb_enq  stb    AVB_NH
        clr    AVB_N
avb_enqv pshs   x,u
        lda    AVB_TAIL
        suba   AVB_HEAD
        deca
        anda   #AVB_QM       ; A = free bytes
        suba   AVB_NH
        blo    @full
        cmpa   AVB_N
        blo    @full
        ldu    #AVB_Q
        lda    AVB_HEAD
        pshs   x
        ldx    #AVB_T
@h      ldb    ,x+
        stb    a,u
        inca
        anda   #AVB_QM
        dec    AVB_NH
        bne    @h
        puls   x
        tst    AVB_N
        beq    @c
@d      ldb    ,x+
        stb    a,u
        inca
        anda   #AVB_QM
        dec    AVB_N
        bne    @d
@c      sta    AVB_HEAD      ; commit
        andcc  #$FE
        puls   x,u,pc
@full   inc    AVB_DROPS
        orcc   #1
        puls   x,u,pc

;---------------- sound effects ----------------
AVB_PLAY pshs   a,b
        tsta
        bmi    @two         ; sfx 128-255: 01 s
        ora    #$80
avb_one  sta    AVB_T
        ldb    #1
avb_go   bsr    avb_enq
        puls   a,b,pc       ; (puls leaves C alone)
@two    sta    AVB_T+1
        lda    #$01
avb_two  sta    AVB_T
        ldb    #2
        bra    avb_go
; opcode in A, 1 arg = caller's A
avb_op1  ldb    ,s
        stb    AVB_T+1
        bra    avb_two
; opcode in A, 2 args = caller's A, B
avb_op2  sta    AVB_T
        ldd    ,s
        std    AVB_T+1
        ldb    #3
        bra    avb_go

AVB_RAW  pshs   a,b
        bra    avb_one
AVB_PLAYV pshs  a,b
        std    AVB_T+1       ; v s
        ldd    #$FF00       ; full volume, no flags
avb_sfx_tail std    AVB_T+3
        lda    #$02
        sta    AVB_T
        ldb    #5
        bra    avb_go
AVB_LOOP pshs   a,b
        sta    AVB_T+2
        lda    #$FF
        sta    AVB_T+1
        ldd    #$FF01
        bra    avb_sfx_tail
AVB_SFXX pshs   a,b
        ldd    ,x
        std    AVB_T+1
        ldd    2,x
        bra    avb_sfx_tail
AVB_PLAYVOL pshs a,b
        lda    #$07
        bra    avb_op2
AVB_STOPV pshs  a,b
        lda    #$03
        bra    avb_op1
AVB_STOPSFX pshs a,b
        lda    #$FF
        sta    AVB_T+1
        lda    #$03
        bra    avb_two
AVB_VVOL pshs   a,b
        lda    #$04
        bra    avb_op2
AVB_POOL pshs   a,b
        lda    #$05
        bra    avb_op1
AVB_SFXVOL pshs a,b
        lda    #$06
        bra    avb_op1

;---------------- mixer ----------------
AVB_BUSVOL pshs a,b
        lda    #$08
        bra    avb_op2
AVB_MASTER pshs a,b
        clrb
avb_bus  stb    AVB_T+1
        sta    AVB_T+2
        lda    #$08
        sta    AVB_T
        ldb    #3
        lbra   avb_go
AVB_MVOL pshs   a,b
        ldb    #1
        bra    avb_bus
AVB_SONGVOL pshs a,b
        ldb    #2
        bra    avb_bus
AVB_MIDIVOL pshs a,b
        ldb    #3
        bra    avb_bus
AVB_CHIPVOL pshs a,b
        ldb    #4
        bra    avb_bus
AVB_LIVEVOL pshs a,b
        ldb    #5
        bra    avb_bus
AVB_DUCK pshs   a,b
        lda    #$09
        lbra   avb_op2
AVB_UNDUCK pshs a,b
        sta    AVB_T+2
        ldd    #$09FF
        std    AVB_T
        ldb    #3
        lbra   avb_go
AVB_STOPALL pshs a,b
        lda    #$0A
        lbra   avb_one
AVB_PAUSEALL pshs a,b
        lda    #$0B
        lbra   avb_one
AVB_RESUMEALL pshs a,b
        lda    #$0C
        lbra   avb_one

;---------------- chip music ----------------
AVB_CHIP pshs   a,b
        lda    #$10
        lbra   avb_op2
AVB_CHIPSUB pshs a,b
        std    AVB_T+1       ; n s
        tfr    x,d
        stb    AVB_T+3       ; flags
        lda    #$11
        sta    AVB_T
        ldb    #4
        lbra   avb_go
AVB_CHIPSTOP pshs a,b
        lda    #$12
        lbra   avb_op1
AVB_CHIPPAUSE pshs a,b
        lda    #$13
        lbra   avb_one
AVB_CHIPRESUME pshs a,b
        lda    #$14
        lbra   avb_one
AVB_CHIPSW pshs a,b
        sta    AVB_T+1       ; n
        stb    AVB_T+4       ; fade
        clr    AVB_T+2       ; default subtune
        tfr    x,d
        stb    AVB_T+3       ; flags
        lda    #$15
        sta    AVB_T
        ldb    #5
        lbra   avb_go
AVB_CHIPSEL pshs a,b
        lda    #$16
        lbra   avb_op1
AVB_CHIPTEMPO pshs a,b
        lda    #$17
        lbra   avb_op1

;---------------- songs and stream ----------------
AVB_SONG pshs   a,b
        lda    #$18
        lbra   avb_op2
AVB_SONGSTOP pshs a,b
        lda    #$19
        lbra   avb_op1
AVB_SONGPAUSE pshs a,b
        lda    #$1A
        lbra   avb_one
AVB_SONGRESUME pshs a,b
        lda    #$1B
        lbra   avb_one
AVB_SONGSW pshs a,b
        sta    AVB_T+1       ; n
        stb    AVB_T+3       ; fade
        tfr    x,d
        stb    AVB_T+2       ; flags
        lda    #$1C
        sta    AVB_T
        ldb    #4
        lbra   avb_go
AVB_SONGTEMPO pshs a,b
        lda    #$1D
        lbra   avb_op1
AVB_MUSIC pshs  a,b
        clrb
avb_mus  sta    AVB_T+1
        stb    AVB_T+2
        lda    #$20
        sta    AVB_T
        ldb    #3
        lbra   avb_go
AVB_MLOOP pshs  a,b
        ldb    #1
        bra    avb_mus
AVB_MSTOP pshs  a,b
        lda    #$21
        lbra   avb_one
AVB_MPAUSE pshs a,b
        lda    #$22
        lbra   avb_one
AVB_MRESUME pshs a,b
        lda    #$23
        lbra   avb_one

;---------------- General MIDI ----------------
AVB_NOTEON pshs a,b
        anda   #$0F
        ora    #$90
avb_m3x  andb   #$7F
        sta    AVB_T+2
        stb    AVB_T+3
        tfr    x,d          ; B = low byte of X (A,B restored by avb_go)
        andb   #$7F
        stb    AVB_T+4
avb_m3   ldd    #$2803
        std    AVB_T
        ldb    #5
        lbra   avb_go
AVB_CC   pshs   a,b
        anda   #$0F
        ora    #$B0
        bra    avb_m3x
AVB_NOTEOFF pshs a,b
        anda   #$0F
        ora    #$80
        sta    AVB_T+2
        andb   #$7F
        stb    AVB_T+3
        lda    #$40
        sta    AVB_T+4
        bra    avb_m3
AVB_PROG pshs   a,b
        anda   #$0F
        ora    #$C0
        sta    AVB_T+2
        andb   #$7F
        stb    AVB_T+3
        ldd    #$2802
        std    AVB_T
        ldb    #4
        lbra   avb_go
AVB_BEND pshs   a,b
        anda   #$0F
        ora    #$E0
        sta    AVB_T+2
        tfr    x,d          ; D = 14-bit bend
        pshs   b
        andb   #$7F
        stb    AVB_T+3       ; LSB = bits 0-6
        puls   b
        lslb
        rola                ; A = D >> 7
        anda   #$7F
        sta    AVB_T+4       ; MSB = bits 7-13
        bra    avb_m3
AVB_MPANIC pshs a,b
        lda    #$29
        lbra   avb_one
; AVB_MIDI: X = bytes, B = count -> 28 B data..
AVB_MIDI pshs   a,b
        tstb
        beq    @ok
        stb    AVB_N
        stb    AVB_T+1
        lda    #$28
        sta    AVB_T
        lda    #2
        sta    AVB_NH
        lbsr   avb_enqv
        puls   a,b,pc
@ok     andcc  #$FE
        puls   a,b,pc

;---------------- live chips ----------------
AVB_LCATTACH pshs a,b
        lda    #$30
        lbra   avb_op2
AVB_LCSEL pshs  a,b
        lda    #$38
        lbra   avb_op1
AVB_LCW  pshs   a,b
        lda    #$37
        lbra   avb_op2
AVB_LCD  pshs   a,b
        lda    #$39
        lbra   avb_op1
AVB_LCRESET pshs a,b
        lda    #$35
        lbra   avb_op1
AVB_TICK pshs   a,b
        lda    #$36
        lbra   avb_one
AVB_LCVOL pshs  a,b
        std    AVB_T+1       ; slot vol
        tfr    x,d
        stb    AVB_T+3       ; pan
        lda    #$34
        sta    AVB_T
        ldb    #4
        lbra   avb_go
AVB_LCREGS1 pshs a,b
        pshs   a
        lda    #$33
        bra    avb_lcr
AVB_LCREGS pshs a,b
        pshs   a
        lda    #$31
avb_lcr  sta    AVB_T
        puls   a
        sta    AVB_T+1       ; slot
        stb    AVB_T+2       ; pairs
        lslb                ; bytes = 2 x pairs
        bcs    avb_vfull
        bra    avb_lcv
AVB_LCDATA pshs a,b
        sta    AVB_T+1
        stb    AVB_T+2
        lda    #$32
        sta    AVB_T
avb_lcv  tst    AVB_T+2
        beq    @ok
        stb    AVB_N
        lda    #3
        sta    AVB_NH
        lbsr   avb_enqv
        puls   a,b,pc
@ok     andcc  #$FE
        puls   a,b,pc
avb_vfull inc   AVB_DROPS
        orcc   #1
        puls   a,b,pc

;---------------- CoCo sound hardware presets (coco/PRESETS.md) ----------------
; Only with AVB_PRESETS=1 (default off).
        ifne   AVB_PRESETS
AVB_T_SN76489 equ 1
AVB_T_SN76494 equ 2
AVB_T_SEGAPSG equ 3
AVB_T_AY8910 equ 4
AVB_T_YM2149 equ 5
AVB_T_SID6581 equ 6
AVB_T_SID8580 equ 7
AVB_T_OPL2 equ   8
AVB_T_OPL3 equ   9
AVB_T_YM2413 equ 10
AVB_P_COCOPSG equ 1
AVB_P_GAMEMASTER equ 2
AVB_P_SPEECHPSG equ 3
AVB_P_SYMPHONY12 equ 4
AVB_P_XSID equ   5
AVB_P_MEGAMINI equ 6
AVB_P_SUPERSPRITE equ 7
AVB_P_SIRSOUND equ 8
AVB_NPRESET equ  8
AVBPRESET macro
        lda    #\1
        ldb    #\2
        lbsr   AVB_LCPRESET
        endm
; table: per preset a chip count, then per chip: type, clock in Hz (32-bit), pan
avb_prtab
        fcb    1,AVB_T_YM2149
        fqb    2000000      ; CoCo PSG: 2 MHz (1 MHz board setting: use LCCLOCK)
        fcb    128
        fcb    1,AVB_T_SN76489
        fqb    4000000      ; Game Master Cartridge: MAME's clock, not verified
        fcb    128
        fcb    1,AVB_T_AY8910
        fqb    1789773      ; Speech/Sound Cart: 2 x the cart's 0.894886 MHz (MAME)
        fcb    128
        fcb    4,AVB_T_AY8910
        fqb    894886       ; Symphony 12: four AYs on the cart E clock
        fcb    0,AVB_T_AY8910
        fqb    894886
        fcb    0,AVB_T_AY8910
        fqb    894886
        fcb    255,AVB_T_AY8910
        fqb    894886
        fcb    255
        fcb    1,AVB_T_SID8580
        fqb    1000000      ; CoCo X-SID: MAME's clock, not verified
        fcb    128
        fcb    1,AVB_T_OPL3
        fqb    14318180     ; MEGA-mini MPI OPL3
        fcb    128
        fcb    2,AVB_T_YM2149
        fqb    2000000      ; SuperSprite FM+: PSG and OPLL (default clocks)
        fcb    128,AVB_T_YM2413
        fqb    3579545
        fcb    128
        fcb    1,AVB_T_SN76489
        fqb    3579545      ; SirSound (serial SN76489 box)
        fcb    128

; AVB_LCPRESET: A = first slot, B = preset 1..AVB_NPRESET. Queues one LCCLOCK frame (9 bytes)
; and one LCVOL (4 bytes, volume 255) per chip. C=1 if the preset or slot range is bad or
; the queue filled (some chips may then be attached already).
AVB_LCPRESET pshs a,b,x,y
        tstb
        beq    avbp_bad
        cmpb   #AVB_NPRESET
        bhi    avbp_bad
        leay   avb_prtab,pcr
avbp_find decb
        beq    avbp_got
        lda    ,y           ; skip a preset: 1 + 6 x count bytes
        pshs   b
        ldb    #6
        mul
        leay   d,y
        leay   1,y
        puls   b
        bra    avbp_find
avbp_got lda    ,y+
        sta    AVB_PRN
        adda   ,s           ; count + first slot <= 4
        cmpa   #4
        bhi    avbp_bad
        lda    ,s
avbp_chip sta   AVB_PR        ; slot
        ldb    ,y+
        stb    AVB_PR+1      ; type
        ldx    ,y++
        stx    AVB_PR+2      ; clock, big endian
        ldx    ,y++
        stx    AVB_PR+4
        lda    #$23
        ldb    #6
        ldx    #AVB_PR
        lbsr   AVB_FRAME
        bcs    avbp_fail
        ldb    ,y+          ; pan
        clra
        tfr    d,x
        lda    AVB_PR
        ldb    #$FF
        lbsr   AVB_LCVOL
        bcs    avbp_fail
        lda    AVB_PR
        inca
        dec    AVB_PRN
        bne    avbp_chip
        puls   a,b,x,y
        andcc  #$FE
        rts
avbp_bad inc    AVB_DROPS
avbp_fail puls  a,b,x,y
        orcc   #1
        rts
        endc                ; AVB_PRESETS

;---------------- queued frames ----------------
; AVB_FRAME: A = cmd, B = data count 0..8, X = data. Queues 7E B A data.. chk.
AVB_FRAME pshs  a,b,x,u
        cmpb   #8
        bhi    @bad
        ldu    #AVB_FB
        stb    ,u+          ; len
        sta    ,u+          ; cmd
        stb    AVB_N
        adda   AVB_N         ; running sum = len + cmd
        tstb
        beq    @c
@d      ldb    ,x+
        stb    ,u+
        pshs   b
        adda   ,s+
        dec    AVB_N
        bne    @d
@c      nega
        sta    ,u           ; checksum: (len+cmd+data+chk) & $FF = 0
        ldb    AVB_FB
        addb   #3
        stb    AVB_N
        lda    #$7E
        sta    AVB_T
        lda    #1
        sta    AVB_NH
        ldx    #AVB_FB
        lbsr   avb_enqv
        puls   a,b,x,u,pc
@bad    inc    AVB_DROPS
        orcc   #1
        puls   a,b,x,u,pc

AVB_CUE  pshs   a,b,x
        sta    AVB_QD
        clr    AVB_QD+1      ; kind 0 = chip time
        clr    AVB_QD+2
        stx    AVB_QD+3
        ldd    #$2005
avb_qf   ldx    #AVB_QD
        lbsr   AVB_FRAME
        puls   a,b,x,pc
AVB_CUEROW pshs a,b,x
        sta    AVB_QD
        lda    #1           ; kind 1 = order/row
        std    AVB_QD+1
        tfr    x,d
        stb    AVB_QD+3
        ldd    #$2004
        bra    avb_qf
AVB_CUECLR pshs a,b,x
        ldd    #$2100
        bra    avb_qf
AVB_MONO pshs   a,b,x
        sta    AVB_QD
        ldd    #$2601
        bra    avb_qf
AVB_TICKRATE pshs a,b,x
        stx    AVB_QD
        ldd    #$2402
        bra    avb_qf
AVB_CHIP16 pshs a,b,x
        stx    AVB_QD
        clr    AVB_QD+2
        stb    AVB_QD+3
        ldd    #$2704
        bra    avb_qf

AVB_PENDING pshs b
        lda    AVB_HEAD
        suba   AVB_TAIL
        anda   #AVB_QM
        puls   b,pc

;------------------------------------------------------------------
; AVB_SERVICE: send up to AVB_BUDGET bytes. Preserves all registers.
;   Empty queue: ~75 cyc incl. lbsr. Each byte sent: +307 cyc (0.89 MHz, 0.34 ms)
;   or +519 cyc (1.79 MHz, 0.29 ms). Default budget 4: ~1300 cyc = 1.45 ms
;   (8.7% of a 60 Hz frame) at 0.89 MHz; ~2150 cyc = 1.2 ms (7.2%) FAST.
;   IRQs are masked only inside each AVB_TXBYTE.
;------------------------------------------------------------------
AVB_SERVICE pshs a,b,x
        lda    AVB_BUSY
        bne    @out
        inc    AVB_BUSY
        ldb    AVB_BUDGET
        beq    @done
        ldx    #AVB_Q
@lp     lda    AVB_TAIL
        cmpa   AVB_HEAD
        beq    @done
        lda    a,x
        lbsr   AVB_TXBYTE
        lda    AVB_TAIL
        inca
        anda   #AVB_QM
        sta    AVB_TAIL
        decb
        bne    @lp
@done   clr    AVB_BUSY
@out    puls   a,b,x,pc

AVB_FLUSH pshs  a
@w      lda    AVB_HEAD
        cmpa   AVB_TAIL
        beq    @x
        lda    AVB_BUDGET
        pshs   a
        lda    #255
        sta    AVB_BUDGET
        bsr    AVB_SERVICE
        puls   a
        sta    AVB_BUDGET
        bra    @w
@x      puls   a,pc

;------------------------------------------------------------------
; AVB_QUERY: A = cmd, B = data count, X = data. Flushes the queue, sends the frame
; directly, then receives the reply frame into AVB_RX (IRQs masked while waiting).
;   C=0: A = reply data length, data at AVB_RX+3.  C=1: no reply / bad frame (A=0).
;   Wait: reply normally starts 1-3 ms after the request; the first-byte timeout
;   uses 40 timeout units. A complete frame returns immediately. Truncation waits two units.
;------------------------------------------------------------------
AVB_QUERY pshs  b,x,y
        bsr    AVB_FLUSH
        pshs   a            ; cmd
        lda    #$7E
        lbsr   AVB_TXBYTE
        tfr    b,a
        lbsr   AVB_TXBYTE    ; len
        adda   ,s
        sta    AVB_N         ; running sum
        lda    ,s
        lbsr   AVB_TXBYTE    ; cmd
        tstb
        beq    @c
@d      lda    ,x+
        lbsr   AVB_TXBYTE
        adda   AVB_N
        sta    AVB_N
        decb
        bne    @d
@c      lda    AVB_N
        nega
        ifne   AVB_LINK576
        tst    AVB_LINK_ACTIVE
        beq    @q384
        lbsr   avb_txrx576
        bra    @qrx
@q384
        endc
        ifne   AVB_LINK115
        tst    AVB_LINK_ACTIVE
        beq    @q384
        lbsr   avb_txrx115
        bra    @qrx
@q384
        endc
        ifdef AVB_EXCHANGE_FAST
        lbsr   exchange_fast
        else
        ifdef AVB_EXCHANGE576
        lbsr   exchange576  ; prepared TX/RX handoff for legacy 57600
        else
        ifdef AVB_PREPARED384
        lbsr   avb_txrx384
        else
        lbsr   AVB_TXBYTE    ; checksum
        lbsr   avb_rxv
        endc
        endc
        endc
        ifne   AVB_LINK576+AVB_LINK115
@qrx
        endc
        puls   a            ; cmd
        ldx    #AVB_RX
        ldb    AVB_RXN
        cmpb   #4
        blo    @no
        ldb    ,x
        cmpb   #$7E
        bne    @no
        cmpa   2,x
        bne    @no
        ldb    1,x          ; len
        addb   #4
        bcs    @no
        cmpb   AVB_RXN
        bhi    @no
        decb                ; len + 3 bytes: len cmd data chk
        clra
        leax   1,x
@s      adda   ,x+
        decb
        bne    @s
        tsta
        bne    @no
        lda    AVB_RX+1
        andcc  #$FE
        puls   b,x,y,pc
@no     clra
        orcc   #1
        puls   b,x,y,pc

AVB_DETECT pshs x
        lda    #$01         ; VERSION
        clrb
        lbsr   AVB_QUERY
        bcs    @no
        cmpa   #4
        bne    @no
        ldx    AVB_RX+5      ; caps
        stx    ,s
        ldd    AVB_RX+3      ; major minor
        andcc  #$FE
        puls   x,pc
@no     clra
        clrb
        orcc   #1
        puls   x,pc

AVB_EVENT pshs  x
        lda    #1
        sta    AVB_QD        ; max 1 event
        ldx    #AVB_QD
        lda    #$04
        ldb    #1
        lbsr   AVB_QUERY
        bcs    @no
        tst    AVB_RX+3
        beq    @none
        ldx    AVB_RX+6      ; b c
        stx    ,s
        ldd    AVB_RX+4      ; type a
        andcc  #$FE
        puls   x,pc
@none   clra
        clrb
        puls   x,pc         ; C=0 from AVB_QUERY
@no     clra
        clrb
        orcc   #1
        puls   x,pc

AVB_STATUS lda  #$02
        clrb
        lbsr   AVB_QUERY
        bcs    avb_q0
        lda    AVB_RX+3+4    ; chip state
        ldb    AVB_RX+3+6    ; events waiting
        andcc  #$FE
        rts
avb_q0   clra
        clrb
        orcc   #1
        rts

AVB_CHIPSTAT pshs x
        lda    #$03
        clrb
        lbsr   AVB_QUERY
        bcs    @no
        ldx    AVB_RX+3+9    ; order row
        stx    ,s
        lda    AVB_RX+3      ; state
        ldb    AVB_RX+3+2    ; tune (low)
        andcc  #$FE
        puls   x,pc
@no     clra
        clrb
        orcc   #1
        puls   x,pc

AVB_SONGSTAT lda #$05
        clrb
        lbsr   AVB_QUERY
        bcs    avb_q0
        ldd    AVB_RX+3      ; state song
        andcc  #$FE
        rts

;------------------------------------------------------------------
; AVB_HELLO (AVB_WAKE=1 only): the AV_Banger 1.2 machine-code hello. Holds the TX line in
; BREAK (space) for ~60 ms with IRQ+FIRQ masked, then leaves it idle for ~100 ms while the Pi
; switches to 38400 machine-code mode - from AUTO, from BASIC text mode (600/9600, where a
; BASIC program left it) or from FAST. Times are for the build's clock (FAST=0 at 0.89 MHz,
; FAST=1 at 1.79 MHz); a FAST=0 build at double speed gives 30 + 50 ms, still enough.
; 1.0/1.1 Pis see one harmless NOP. Main loop only (like AVB_DETECT). Preserves all registers.
;------------------------------------------------------------------
        endc
        ifne   AVB_WAKE
AVB_HELLO pshs  cc,a,x
        ifeq AVB_MINIMAL
        lbsr   AVB_FLUSH
        endc
        orcc   #$50
        ifne   AVB_RMW
        lda    >$FF20
        else
        lda    AVB_DAC
        endc
        anda   #$FC         ; bit1 = 0: space (BREAK); DAC bits unchanged
        sta    >$FF20
        ldx    #6712*(FAST+1) ; 8 cycles a pass: ~60 ms
@lo     leax   -1,x
        bne    @lo
        ora    #2           ; mark (idle)
        sta    >$FF20
        puls   cc           ; IRQs back as they were
        ldx    #11186*(FAST+1) ; ~100 ms for the Pi to switch
@hi     leax   -1,x
        bne    @hi
        puls   a,x,pc
        endc

;------------------------------------------------------------------
; AVB_OUTS=1 only: AV_Banger 1.3 outputs, pan, speakers, routing (docs/OUTPUTS.md).
; A 1.0-1.2 Pi does not know these bytes: check AVB_DETECT B >= 3 first.
;------------------------------------------------------------------
        ifeq AVB_MINIMAL
        ifne   AVB_OUTS
AVB_PAN  pshs   a,b
        lda    #$0D
        lbra   avb_op2
AVB_VOUT pshs   a,b
        lda    #$3A
        lbra   avb_op2
AVB_ROUTE pshs  a,b
        lda    #$3B
        lbra   avb_op2
AVB_ANGLE pshs  a,b
        lda    #$3F
        lbra   avb_op2
AVB_PLAYAT pshs a,b
        lda    #$0E
avb_x4   sta    AVB_T
        ldd    ,x
        std    AVB_T+1
        ldd    2,x
        std    AVB_T+3
        ldb    #5
        lbra   avb_go
AVB_PLAYSPK pshs a,b
        lda    #$3C
        bra    avb_x4
AVB_PLAYROOM pshs a,b
        lda    #$3D
        bra    avb_x4
AVB_OUTVOL pshs a,b
        lda    #$0F
avb_x3   sta    AVB_T
        ldd    ,x
        std    AVB_T+1
        lda    2,x
        sta    AVB_T+3
        ldb    #4
        lbra   avb_go
AVB_SPKVOL pshs a,b
        lda    #$3E
        bra    avb_x3
AVB_OUTQ pshs   b
        lda    #$0C
avb_oq0  clrb
        lbsr   AVB_QUERY
        puls   b,pc
AVB_ROUTES pshs b
        lda    #$10
        bra    avb_oq0
AVB_PLACES pshs b
        lda    #$11
        bra    avb_oq0
AVB_ROUTEM pshs a,b
        ldb    #$24
avb_rm0  sta    AVB_T+1
        stx    AVB_T+2
        stb    AVB_T
        ldb    #4
        lbra   avb_go
AVB_PLACE pshs a,b
        ldb    #$25
        bra    avb_rm0
        endc

;------------------------------------------------------------------
; AVB_SEEKS=1 only: AV_Banger 1.4 positions (docs/PROTOCOL_V1.md shorts 26, 27, frame 12).
; Check CAPS2 bit $0100 first (AVB_QUERY A=$0D): an older Pi does not know these bytes.
;------------------------------------------------------------------
        ifne   AVB_SEEKS
AVB_SEEK pshs   a,b
        clr    AVB_T+2       ; mode 0 = ms
avb_sk0  sta    AVB_T+1
        stb    AVB_T+3
        stx    AVB_T+4
        lda    #$26
        sta    AVB_T
        ldb    #6
        lbra   avb_go
AVB_SEEKPC pshs a,b
        ldb    #1
        stb    AVB_T+2       ; mode 1 = 1/100 %
        clrb
        bra    avb_sk0
AVB_PLAYPOS pshs a,b
        lda    #$27
        sta    AVB_T
        lda    #1
        sta    AVB_NH
        lda    #8
        sta    AVB_N
        lbsr   avb_enqv      ; 27 + the caller's 8 bytes
        puls   a,b,pc
AVB_POS  pshs   b,x
        sta    AVB_QD
        ldx    #AVB_QD
        lda    #$12
        ldb    #1
        lbsr   AVB_QUERY
        puls   b,x,pc
        endc

        ifne AVB_VIDEO
; Generic packet: X points at subcommand + arguments; B is their byte count.
AVB_VCMD pshs a,b
        lda #$40
        sta AVB_T
        lda #1
        bra avb_video_data
AVB_VDATA pshs a,b
        lda #$41
        sta AVB_T
        stb AVB_T+1
        lda #2
avb_video_data tstb
        beq avb_video_bad
        sta AVB_NH
        stb AVB_N
        lbsr avb_enqv
        puls a,b,pc
avb_video_bad orcc #1
        puls a,b,pc
AVB_VTEXT pshs a,b
        std AVB_T+3
        ldd #$4100
        sta AVB_T
        lda #$81
        sta AVB_T+2
        pshs x
@len    tst ,x+
        beq @ready
        incb
        cmpb #253
        blo @len
        puls x
        bra avb_video_bad
@ready  puls x
        stb AVB_N
        addb #3
        stb AVB_T+1
        lda #5
        sta AVB_NH
        lbsr avb_enqv
        puls a,b,pc
AVB_VNUM pshs a,b
        sta AVB_T+1
        stx AVB_T+2
        lda #$47
        sta AVB_T
        ldb #4
        lbra avb_go
AVB_VCOMMIT pshs a,b
        lda #$45
        lbra avb_one
AVB_CAPS2 pshs a,b
        lda #$0d
        clrb
        lbsr AVB_QUERY
        bcs @done
        cmpa #2
        bne @bad
        ldx AVB_RX+3
        andcc #$fe
@done   puls a,b,pc
@bad    orcc #1
        puls a,b,pc
AVB_VINFO pshs b
        lda #$0e
        clrb
        lbsr AVB_QUERY
        puls b,pc
        endc

        ifdef AVB_PREPARED384
; Checksum-only exchange. Set up RX before transmission, then enter polling
; directly after the stop edge. Stack layout matches avb_rxv's saved registers.
avb_txrx384 pshs cc,a,b,x,y
        orcc #$50
        ldx #AVB_RX
        ldy #AVB_RXMAX
        lda #40
        sta AVB_TMO
        lda 1,s                 ; original checksum
        ifne AVB_RMW
        ldb >$FF20
        else
        ldb AVB_DAC
        endc
        andb #$FC
        lsrb
        pshs b
        ldb ,s
        lslb
        stb >$FF20
        AVBTXBITS
        leas 1,s
        ifne (1-FAST)*AVB_COCO1_TIMING
        clra
        else
        lda #1
        clrb
        endc
        bra avb_rx_poll          ; first read 15 cycles (CoCo1 option), otherwise 17 after stop
        endc

; receive a reply into AVB_RX (up to AVB_RXMAX bytes) with IRQs masked.
; Y bounds untrusted data until LEN is known. Re-arm before the next 8N2 start.
avb_rxv  pshs   cc,a,b,x,y
        orcc   #$50
        ldx    #AVB_RX
        ldy    #AVB_RXMAX
        lda    #40
        bra    avb_rx_byte
avb_rx_next lda #2
avb_rx_byte
        sta    AVB_TMO
        ifne (1-FAST)*AVB_COCO1_TIMING
        clra                   ; eight-bit inner timeout
avb_rx_poll ldb >$FF22
        lsrb                   ; carry = serial input bit0
        bcc avb_rx_got
        ldb >$FF22
        lsrb
        bcc avb_rx_got
        ldb >$FF22
        lsrb
        bcc avb_rx_got
        ldb >$FF22
        lsrb
        bcc avb_rx_got
        deca
        bne avb_rx_poll
        ldb >$FF22              ; poll before the outer timeout decrement
        lsrb
        bcc avb_rx_got
        dec AVB_TMO
        bne avb_rx_poll
        lbra avb_rx_end
        else
        lda    #1
        clrb
avb_rx_poll      bita   >$FF22       ; 5  poll gap 8 cyc ...
        beq    avb_rx_got         ; 3
        bita   >$FF22
        beq    avb_rx_got
        bita   >$FF22
        beq    avb_rx_got
        bita   >$FF22
        beq    avb_rx_got
        decb                ; ... and 13 cyc here
        bne    avb_rx_poll
        ifeq FAST
; Memory DEC + BNE would leave an 18-cycle gap even with a poll here.
; Split the rollover into register operations. B is shifted out by RX.
        bita   >$FF22
        beq    avb_rx_got
        ldb    AVB_TMO
        bita   >$FF22
        beq    avb_rx_got
        decb
        beq    avb_rx_end
        bita   >$FF22
        beq    avb_rx_got
        stb    AVB_TMO
        bita   >$FF22
        beq    avb_rx_got
        clrb
        bra    avb_rx_poll
        else
        dec    AVB_TMO
        bne    avb_rx_poll
        lbra   avb_rx_end
        endc
        endc
avb_rx_got
        AVBRXBITS
        stb    ,x+
        cmpx   #AVB_RX+2
        bne    avb_rx_count
        cmpb   #AVB_RXMAX-4
        bhi    avb_rx_count     ; oversized: drain up to original bound, reject in QUERY
        clra
        addb   #2               ; CMD + data + checksum
        tfr    d,y
        lbra   avb_rx_next
avb_rx_count leay -1,y
        lbne   avb_rx_next
avb_rx_end    tfr    x,d
        subd   #AVB_RX
        stb    AVB_RXN
        puls   cc,a,b,x,y,pc

;------------------------------------------------------------------
; Opt-in fast serial link support:
;   AVB_LINK576=1: CoCo 2 57600 baud (0.895 MHz, $33 05/06/07)
;   AVB_LINK115=1: CoCo 3 115200 baud 8N2 (1.79 MHz, CAPS2 $0020 + $2C/$2D + $33 04)
;------------------------------------------------------------------
        ifne   AVB_LINK576+AVB_LINK115
; Fast TX byte (15.536 cycles/bit: 57600 @ 0.895 MHz or 115200 @ 1.79 MHz).
; Preserves all registers. Stop-to-start gap in AVB_TXBUFF is >4.7 bit-times (8N2 safe).
avb_txfast pshs cc,a,b       ; 8
avb_txfast_in
        ifne   AVB_RMW
        ldb    >$FF20        ; 5
        else
        ldb    AVB_DAC       ; 5
        endc
        andb   #$FC          ; 2
        lsrb                 ; 2  DAC>>1, bit0 = 0
        pshs   b             ; 6  1,s after second push
        pshs   b             ; 6  ,s = DAC>>1
        orcc   #$50          ; 3  mask IRQ and FIRQ
        lslb                 ; 2  B = DAC, bit1 = 0
        stb    >$FF20        ; 5  start bit = edge 0
        AVBTXFASTBITS
        leas   2,s           ; 5
        puls   cc,a,b,pc     ; 10
        endc

        ifne   AVB_LINK576
; Prepared checksum TX + 57600 RX handoff (verbatim uart57600.inc RX poll/sample timing).
avb_txrx576
        pshs   cc,dp,d,x,y,u
        orcc   #$50
        ldb    #$FF
        tfr    b,dp
        ldu    #AVB_RX
        clr    AVB_RXN
        ldb    avb_rxcnt
        clra
        tfr    d,y
        lda    1,s           ; restore checksum byte
        ifne   AVB_RMW
        ldb    >$FF20
        else
        ldb    AVB_DAC
        endc
        andb   #$FC
        lsrb
        pshs   b
        pshs   b
        lslb
        stb    >$FF20        ; start bit = edge 0
        AVBTXFASTBITS
        ; Stop bit just began; enter RX poll 11 cycles later (<= 12 cycles).
        lda    #1            ; 2
        ldx    #256          ; 3
        clrb                 ; 2
avb_first576
        bita   <$22          ; 4
        beq    avb_got576
        decb
        bne    avb_first576
        bita   <$22
        beq    avb_got576
        leax   -1,x
        bita   <$22
        beq    avb_got576
        cmpx   #0
        beq    avb_end576
        bita   <$22
        beq    avb_got576
        bra    avb_first576
avb_next576
        clrb
        lda    #1
avb_poll576
        bita   <$22
        beq    avb_got576
        decb
        bne    avb_poll576
        bra    avb_end576
avb_got576
        clrb
        leau   ,u++          ; 7
        lda    <$22
        lsra
        rorb
        exg    a,a           ; 8
        lda    <$22
        lsra
        rorb
        leau   ,u++          ; 7
        lda    <$22
        lsra
        rorb
        exg    a,a           ; 8
        lda    <$22
        lsra
        rorb
        leau   ,u++          ; 7
        lda    <$22
        lsra
        rorb
        exg    a,a           ; 8
        lda    <$22
        lsra
        rorb
        leau   ,u++          ; 7
        lda    <$22
        lsra
        rorb
        exg    a,a           ; 8
        lda    <$22
        lsra
        rorb
        stb    ,u+
        leay   -1,y
        beq    avb_end576
        bra    avb_next576
avb_end576
        leas   2,s
        tfr    u,d
        subd   #AVB_RX
        stb    AVB_RXN
        puls   cc,dp,d,x,y,u,pc

; Negotiate CoCo 2 57600 baud link ($33 05 at 38400, settle, $33 06 at 57600).
; Preserves A, B, X, Y, U, DP. Returns C=0 if 57600 active, C=1 if stayed at 38400.
AVB_LINK_UP
        pshs   a,b,x,y
        tst    AVB_LINK_ACTIVE
        bne    @ok
        leax   avb_l576_req,pcr
        lda    #$33
        ldb    #5
        lbsr   AVB_QUERY
        bcs    @fail
        cmpa   #2
        bne    @fail
        ldd    AVB_RX+3
        cmpd   #$0053
        bne    @fail
        ; Allow Pi tcdrain + 4 ms guard + USB baud switch (~10 ms @ 0.895 MHz).
        ldx    #1120
@settle leax   -1,x
        bne    @settle
        lda    #1
        sta    AVB_LINK_ACTIVE
        lda    #6
        sta    avb_rxcnt
        leax   avb_l576_cfm,pcr
        lda    #$33
        ldb    #2
        lbsr   AVB_QUERY
        ldb    #AVB_RXMAX
        stb    avb_rxcnt
        bcs    @fail
        cmpa   #2
        bne    @fail
        ldd    AVB_RX+3
        cmpd   #$0053
        bne    @fail
@ok     andcc  #$FE
        puls   a,b,x,y,pc
@fail   clr    AVB_LINK_ACTIVE
        lda    #AVB_RXMAX
        sta    avb_rxcnt
        orcc   #1
        puls   a,b,x,y,pc

; Cleanly exit CoCo 2 57600 link back to 38400 ($33 07). Safe to call if already at 38400.
; Preserves A, B, X, Y, U, DP. Returns C=0 on clean exit / already 38400, C=1 if exit ACK failed.
AVB_LINK_DOWN
        pshs   a,b,x,y
        tst    AVB_LINK_ACTIVE
        beq    @ok
        lda    #5
        sta    avb_rxcnt
        leax   avb_l576_ext,pcr
        lda    #$33
        ldb    #1
        lbsr   AVB_QUERY
        clr    AVB_LINK_ACTIVE
        ldb    #AVB_RXMAX
        stb    avb_rxcnt
        bcs    @fail
        cmpa   #1
        bne    @fail
        tst    AVB_RX+3
        bne    @fail
        ; Allow Pi tcdrain + 3.058 ms guard + baud reset (~8 ms @ 0.895 MHz).
        ldx    #900
@wait   leax   -1,x
        bne    @wait
@ok     andcc  #$FE
        puls   a,b,x,y,pc
@fail   orcc   #1
        puls   a,b,x,y,pc

avb_l576_req fcb 5,2,$E1,$00,$53
avb_l576_cfm fcb 6,$53
avb_l576_ext fcb 7
        endc

        ifne   AVB_LINK115
; Prepared checksum TX + 115200 8N2 RX handoff (verbatim fastprint3.asm RX poll/sample timing).
avb_txrx115
        pshs   cc,dp,d,x,y,u
        orcc   #$50
        ldb    #$FF
        tfr    b,dp
        ldu    #AVB_RX
        clr    AVB_RXN
        ldb    avb_rxcnt
        clra
        tfr    d,y
        lda    1,s           ; restore checksum byte
        ifne   AVB_RMW
        ldb    >$FF20
        else
        ldb    AVB_DAC
        endc
        andb   #$FC
        lsrb
        pshs   b
        pshs   b
        lslb
        stb    >$FF20        ; start bit = edge 0
        AVBTXFASTBITS
        ; Stop bit just began; enter RX poll 14 cycles later.
        lda    #1            ; 2
        ldx    #256          ; 3
        bra    avb_first115  ; 3
avb_next115
        lda    #1
avb_first115
        clrb                 ; 2
avb_poll115
        bita   <$22          ; 4
        beq    avb_got115
        decb
        bne    avb_poll115
        bita   <$22
        beq    avb_got115
        leax   -1,x
        bita   <$22          ; 12 cycles. BITA replaces LEAX's Z.
        beq    avb_got115
        cmpx   #0
        beq    avb_end115
        bita   <$22          ; 14 cycles. B is already zero after DECB.
        beq    avb_got115_r
        bra    avb_poll115
avb_got115
        clrb
avb_got115_r
        leau   ,u++          ; 7
        nop                  ; 2  (+2 before bit 0, RX10K)
        lda    <$22
        lsra
        rorb
        exg    a,a           ; 8
        lda    <$22
        lsra
        rorb
        leau   ,u++          ; 7
        lda    <$22
        lsra
        rorb
        exg    a,a           ; 8
        lda    <$22
        lsra
        rorb
        leau   ,u++          ; 7
        lda    <$22
        lsra
        rorb
        exg    a,a           ; 8
        lda    <$22
        lsra
        rorb
        leau   ,u++          ; 7
        lda    <$22
        lsra
        rorb
        exg    a,a           ; 8
        lda    <$22
        lsra
        rorb
        stb    ,u+
        leay   -1,y
        beq    avb_end115
        ldx    #2            ; ~3.15 ms inter-byte timeout @ 1.79 MHz
        bra    avb_next115
avb_end115
        leas   2,s
        tfr    u,d
        subd   #AVB_RX
        stb    AVB_RXN
        puls   cc,dp,d,x,y,u,pc

; Negotiate CoCo 3 115200 8N2 link (CAPS2 $0020 + $2C at 38400, settle, $2D at 115200).
; Preserves A, B, X, Y, U, DP. Returns C=0 if 115200 active, C=1 if stayed at 38400.
AVB_LINK_UP
        pshs   a,b,x,y
        tst    AVB_LINK_ACTIVE
        bne    @ok
        lda    #$0D          ; CAPS2
        clrb
        lbsr   AVB_QUERY
        bcs    @fail
        cmpa   #2
        bne    @fail
        lda    AVB_RX+4      ; CAPS2 low byte
        bita   #$20          ; bit $0020 = 115200 link_rate support
        beq    @fail
        leax   avb_l115_req,pcr
        lda    #$2C
        ldb    #6
        lbsr   AVB_QUERY
        bcs    @fail
        cmpa   #5
        bne    @fail
        tst    AVB_RX+3
        bne    @fail
        ; Allow Pi tcdrain + 4.579 ms guard + USB baud switch (~12 ms @ 1.79 MHz).
        ldx    #2700
@settle leax   -1,x
        bne    @settle
        lda    #1
        sta    AVB_LINK_ACTIVE
        lda    #8
        sta    avb_rxcnt
        leax   avb_l115_cfm,pcr
        lda    #$2D
        ldb    #2
        lbsr   AVB_QUERY
        ldb    #AVB_RXMAX
        stb    avb_rxcnt
        bcs    @fail
        cmpa   #4
        bne    @fail
        tst    AVB_RX+3
        bne    @fail
@ok     andcc  #$FE
        puls   a,b,x,y,pc
@fail   clr    AVB_LINK_ACTIVE
        lda    #AVB_RXMAX
        sta    avb_rxcnt
        orcc   #1
        puls   a,b,x,y,pc

; Cleanly exit CoCo 3 115200 link back to 38400 ($33 04). Safe to call if already at 38400.
; Preserves A, B, X, Y, U, DP. Returns C=0 on clean exit / already 38400, C=1 if exit ACK failed.
AVB_LINK_DOWN
        pshs   a,b,x,y
        tst    AVB_LINK_ACTIVE
        beq    @ok
        lda    #5
        sta    avb_rxcnt
        leax   avb_l115_ext,pcr
        lda    #$33
        ldb    #1
        lbsr   AVB_QUERY
        clr    AVB_LINK_ACTIVE
        ldb    #AVB_RXMAX
        stb    avb_rxcnt
        bcs    @fail
        cmpa   #1
        bne    @fail
        tst    AVB_RX+3
        bne    @fail
        ; Allow Pi tcdrain + 2.478 ms guard + baud reset (~8 ms @ 1.79 MHz).
        ldx    #1800
@wait   leax   -1,x
        bne    @wait
@ok     andcc  #$FE
        puls   a,b,x,y,pc
@fail   orcc   #1
        puls   a,b,x,y,pc

avb_l115_req fcb 1,$C2,0,2,$17,$52
avb_l115_cfm fcb $52,$AD
avb_l115_ext fcb 4
        endc
        endc
