
;==================================================================
; API (all routines preserve every register except where noted;
; enqueue routines return C=0 queued, C=1 queue full -> command dropped)
;  AVB_INIT                      reset queue, budget=4, AVB_DAC <- $FF20
;  AVB_DETECT     -> A=maj B=min C=0 found / C=1 no reply (blocks <=0.5 s, IRQs masked)
;  AVB_SERVICE                   send up to AVB_BUDGET queued bytes (call each frame/IRQ)
;  AVB_FLUSH                     send everything queued now (blocking)
;  AVB_PENDING    -> A=bytes queued
;  AVB_PLAY       A=sfx 0-255    auto voice         80|s (1 byte) or 40 s
;  AVB_PLAYV      A=voice B=sfx  given voice 0-15   1v s
;  AVB_PLAYVOL    A=sfx  B=vol   auto voice, volume 42 s vol
;  AVB_LOOP       A=sfx          auto voice, looped 41 s
;  AVB_STOPV      A=voice        stop voice         3v
;  AVB_VVOL       A=voice B=vol  voice volume       2v vol
;  AVB_SFXVOL     A=vol          default sfx volume 43 vol
;  AVB_STOPSFX                   stop all sfx       50
;  AVB_MUSIC      A=track        music once         58 t
;  AVB_MLOOP      A=track        music looped       59 t
;  AVB_MSTOP / AVB_MPAUSE / AVB_MRESUME               51 / 52 / 53
;  AVB_STOPALL                   sfx + music        54
;  AVB_MVOL       A=vol          music volume       5A vol
;  AVB_MASTER     A=vol          master volume      5B vol
;  AVB_MPANIC                    MIDI all sound off  5E
;  AVB_MIDIVOL    A=vol          MIDI synth volume  5F vol
; --- General MIDI (v0.3). ch = MIDI channel 0-15 (9 = GM drums); data 0-127.
;  AVB_MIDI       X=ptr B=count  queue B raw MIDI bytes as one packet 5C B bytes
;                               (B = 1..AVB_QSIZE-3; running status/sysex allowed)
;  AVB_NOTEON     A=ch B=note X=velocity (low byte)   5C 03 9c note vel
;  AVB_NOTEOFF    A=ch B=note    (release vel 64)     5C 03 8c note 40
;  AVB_PROG       A=ch B=program 0-127                5C 02 Cc prog
;  AVB_CC         A=ch B=controller X=value (low byte) 5C 03 Bc ctl val
;                (1 mod/vibrato, 7 volume, 10 pan, 11 expression, 64 sustain,
;                 91 reverb, 93 chorus, 121 reset ctrls, 123 all notes off)
;  AVB_BEND       A=ch X=bend 0-16383 (8192 = centre) 5C 03 Ec lsb msb
;  All MIDI routines preserve every register (X too) and are atomic like the rest.
;  --- Songs (v0.4): whole .mid files stored on the Pi (~/cocomixer/songs/NN-name.mid),
;  played by the Pi's synth on its own channels, mixed with the sfx and live MIDI.
;  AVB_SONG       A=song 1-255 B=flags (bit0 = loop)    60 n f
;  AVB_SONGSTOP   A=fade time in 1/10 s (0 = now)        61 t
;  AVB_SONGPAUSE / AVB_SONGRESUME                          62 / 63
;  AVB_SONGVOL    A=vol 0-255 (power-on 255)             64 vol
;  AVB_SONGTEMPO  A=tempo percent 10-255 (0 = 100)       65 pct
;  AVB_SONGSTAT   -> A=state (0 stop,1 play,2 pause,3 loading; bit7 = looping)
;                   B=song, C=0 ok / C=1 no reply. Blocking like AVB_DETECT (flushes
;                   the queue, IRQs masked <=0.5 s): main loop only, not every frame.
;  AVB_RAW        A=byte         queue one raw byte (C as above)
;  AVB_SETDAC     A=DAC (bits2-7) update shadow and write $FF20 with bit1=1
;  AVB_TXBYTE     A=byte         send one byte now, bypassing the queue
;==================================================================

;---------------- variables ----------------
AVB_Q      rmb  AVB_QSIZE
AVB_HEAD   rmb  1            ; written only by enqueue
AVB_TAIL   rmb  1            ; written only by AVB_SERVICE
AVB_BUDGET rmb  1            ; max bytes per AVB_SERVICE call (default 4)
AVB_BUSY   rmb  1
AVB_DAC    rmb  1            ; DAC shadow, bits 2-7 used
AVB_DROPS  rmb  1            ; count of dropped commands (wraps)
AVB_N      rmb  1
AVB_T      rmb  5            ; enqueue scratch
AVB_TMO    rmb  1
AVB_RX     rmb  8            ; AVB_DETECT / AVB_SONGSTAT reply

;------------------------------------------------------------------
AVB_INIT pshs   a
        clra
        sta    AVB_HEAD
        sta    AVB_TAIL
        sta    AVB_BUSY
        sta    AVB_DROPS
        lda    #4
        sta    AVB_BUDGET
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
; AVB_TXBYTE: A out at 38400 8N1. IRQ+FIRQ masked only for the byte:
;   0.89 MHz: 210 cycles start..stop edge, 271 cycles including LBSR and return
;   1.79 MHz: 419 cycles start..stop edge, 480 cycles including LBSR and return
;   Preserves all registers. Line idles >=87 cyc between back-to-back bytes.
;------------------------------------------------------------------
AVB_TXBYTE pshs cc,a,b       ; 8
        ifne   AVB_RMW
        ldb    >$FF20       ; 5
        else
        ldb    AVB_DAC       ; 5
        endc
        andb   #$FC         ; 2
        lsrb                ; 2  DAC>>1, bit0 = 0
        pshs   b            ; 6
        orcc   #$50         ; 3  mask IRQ and FIRQ
        ldb    ,s           ; 4
        lslb                ; 2  B = DAC, bit1 = 0
        stb    >$FF20       ; 5  start bit = edge 0
        AVBTXBITS
        leas   1,s          ; 5
        puls   cc,a,b,pc    ; 10 (restores I/F; stop bit is >=1 bit long before any next start)

;------------------------------------------------------------------
; Enqueue. avb_enq: B = count (1..5) of bytes in AVB_T. Commit is atomic.
; Entry stubs all do pshs a,b and finish through avb_go.
; Cost incl. the lbsr: ~140 cyc for a 1-byte command, ~165 (2 bytes), ~190 (3)
; (same in both speed builds; 0.16 ms at 0.89 MHz). Uses no IRQ masking.
;------------------------------------------------------------------
avb_enq  pshs   x,u
        stb    AVB_N
        lda    AVB_TAIL
        suba   AVB_HEAD
        deca
        anda   #AVB_QM       ; A = free bytes
        cmpa   AVB_N
        blo    @full
        ldu    #AVB_T
        ldx    #AVB_Q
        lda    AVB_HEAD
@lp     ldb    ,u+
        stb    a,x
        inca
        anda   #AVB_QM
        dec    AVB_N
        bne    @lp
        sta    AVB_HEAD      ; commit
        andcc  #$FE
        puls   x,u,pc
@full   inc    AVB_DROPS
        orcc   #1
        puls   x,u,pc

AVB_PLAY pshs   a,b
        cmpa   #$2A         ; $80|$2A = $AA would be a frame sync
        beq    @esc
        cmpa   #$80
        bhs    @esc
        ora    #$80
avb_one  sta    AVB_T
        ldb    #1
avb_go   lbsr   avb_enq
        puls   a,b,pc       ; (puls leaves C alone)
@esc    sta    AVB_T+1
        lda    #$40
avb_two  sta    AVB_T
        ldb    #2
        bra    avb_go
; A = opcode, ,s = A arg (caller's A), used by 1-arg forms
avb_op1  ldb    ,s           ; caller's A -> arg
        stb    AVB_T+1
        bra    avb_two
; opcode in A, arg = caller's B
avb_opB  ldb    1,s
        stb    AVB_T+1
        bra    avb_two

AVB_RAW  pshs   a,b
        bra    avb_one
AVB_LOOP pshs   a,b
        lda    #$41
        bra    avb_op1
AVB_SFXVOL pshs a,b
        lda    #$43
        bra    avb_op1
AVB_MUSIC pshs  a,b
        lda    #$58
        bra    avb_op1
AVB_MLOOP pshs  a,b
        lda    #$59
        bra    avb_op1
AVB_MVOL pshs   a,b
        lda    #$5A
        bra    avb_op1
AVB_MASTER pshs a,b
        lda    #$5B
        bra    avb_op1
AVB_PLAYV pshs  a,b
        anda   #$0F
        ora    #$10
        bra    avb_opB
AVB_VVOL pshs   a,b
        anda   #$0F
        ora    #$20
        bra    avb_opB
AVB_STOPV pshs  a,b
        anda   #$0F
        ora    #$30
        bra    avb_one
AVB_STOPSFX pshs a,b
        lda    #$50
        bra    avb_one
AVB_MSTOP pshs  a,b
        lda    #$51
        bra    avb_one
AVB_MPAUSE pshs a,b
        lda    #$52
        bra    avb_one
AVB_MRESUME pshs a,b
        lda    #$53
        bra    avb_one
AVB_STOPALL pshs a,b
        lda    #$54
        lbra   avb_one
AVB_PLAYVOL pshs a,b
        sta    AVB_T+1
        stb    AVB_T+2
        lda    #$42
        sta    AVB_T
        ldb    #3
        lbra   avb_go

AVB_MPANIC pshs a,b
        lda    #$5E
        lbra   avb_one
AVB_MIDIVOL pshs a,b
        lda    #$5F
        lbra   avb_op1

;---------------- Songs (v0.4) ----------------
AVB_SONG pshs   a,b
        sta    AVB_T+1
        stb    AVB_T+2
        lda    #$60
        sta    AVB_T
        ldb    #3
        lbra   avb_go
AVB_SONGSTOP pshs a,b
        lda    #$61
        lbra   avb_op1
AVB_SONGPAUSE pshs a,b
        lda    #$62
        lbra   avb_one
AVB_SONGRESUME pshs a,b
        lda    #$63
        lbra   avb_one
AVB_SONGVOL pshs a,b
        lda    #$64
        lbra   avb_op1
AVB_SONGTEMPO pshs a,b
        lda    #$65
        lbra   avb_op1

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
avb_m3   ldd    #$5C03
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
        ldd    #$5C02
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

; AVB_MIDI: X = bytes, B = count. Commits 5C B data.. with one store of AVB_HEAD.
; Cost ~95 cyc + 33 cyc/byte. C=1 (nothing queued, AVB_DROPS++) if it does not fit.
AVB_MIDI pshs   a,b,x,u
        tstb
        beq    @ok
        stb    AVB_N
        lda    AVB_TAIL
        suba   AVB_HEAD
        deca
        anda   #AVB_QM       ; A = free bytes
        suba   #2           ; room for 5C n
        blo    @full
        cmpa   AVB_N
        blo    @full
        ldu    #AVB_Q
        lda    AVB_HEAD
        ldb    #$5C
        stb    a,u
        inca
        anda   #AVB_QM
        ldb    AVB_N
        stb    a,u
        inca
        anda   #AVB_QM
@lp     ldb    ,x+
        stb    a,u
        inca
        anda   #AVB_QM
        dec    AVB_N
        bne    @lp
        sta    AVB_HEAD      ; commit
@ok     andcc  #$FE
        puls   a,b,x,u,pc
@full   inc    AVB_DROPS
        orcc   #1
        puls   a,b,x,u,pc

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
;   Throughput 4*60 = 240 bytes/s. IRQs are masked only inside each AVB_TXBYTE.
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
@w      lda    AVB_BUDGET
        pshs   a
        lda    #255
        sta    AVB_BUDGET
        lbsr   AVB_SERVICE
        puls   a
        sta    AVB_BUDGET
        lbsr   AVB_PENDING
        tsta
        beq    @x
        bra    @w
@x      puls   a,pc

;------------------------------------------------------------------
; AVB_DETECT: flush, send version query (AA 2B 00 D5), expect AA 2B 02 maj min sum.
;   Returns C=0, A=maj, B=min if found; C=1 (A,B=0) on timeout/bad reply.
;   IRQs masked during the receive (<=~0.5 s at 0.89 MHz, ~0.25 s FAST). Startup only.
;------------------------------------------------------------------
AVB_DETECT pshs x,y
        lbsr   AVB_FLUSH
        ldx    #avb_qver
        ldb    #4
@tx     lda    ,x+
        lbsr   AVB_TXBYTE
        decb
        bne    @tx
        ldx    #AVB_RX
        ldy    #6
        lbsr   avb_rxn
        bcs    @no
        ldx    #AVB_RX
        ldd    ,x
        cmpd   #$AA2B
        bne    @no
        lda    2,x
        cmpa   #2
        bne    @no
        lda    ,x
        adda   1,x
        adda   2,x
        adda   3,x
        adda   4,x
        cmpa   5,x
        bne    @no
        ldd    3,x
        andcc  #$FE
        puls   x,y,pc
@no     clra
        clrb
        orcc   #1
        puls   x,y,pc
avb_qver fcb    $AA,$2B,$00,$D5

;------------------------------------------------------------------
; AVB_SONGSTAT: flush, send AA 36 00 E0, expect AA 36 04 state song vol tempo sum.
;   Returns C=0, A=state (bit7 = looping), B=song; C=1 (A,B=0) on timeout/bad reply.
;   Blocking with IRQs masked like AVB_DETECT: use from the main loop, occasionally.
;------------------------------------------------------------------
AVB_SONGSTAT pshs x,y
        lbsr   AVB_FLUSH
        ldx    #avb_qsong
        ldb    #4
@tx     lda    ,x+
        lbsr   AVB_TXBYTE
        decb
        bne    @tx
        ldx    #AVB_RX
        ldy    #8
        lbsr   avb_rxn
        bcs    @no
        ldx    #AVB_RX
        ldd    ,x
        cmpd   #$AA36
        bne    @no
        lda    2,x
        cmpa   #4
        bne    @no
        lda    ,x
        adda   1,x
        adda   2,x
        adda   3,x
        adda   4,x
        adda   5,x
        adda   6,x
        cmpa   7,x
        bne    @no
        ldd    3,x
        andcc  #$FE
        puls   x,y,pc
@no     clra
        clrb
        orcc   #1
        puls   x,y,pc
avb_qsong fcb   $AA,$36,$00,$E0

; receive Y bytes into X; C=1 timeout. (same timing as mixbb.asm RXN)
avb_rxn  pshs   cc,a,b,x,y
        orcc   #$50
@byte   lda    #40
        sta    AVB_TMO
        lda    #1
        clrb
@w      bita   >$FF22       ; 5  poll gap 8 cyc ...
        beq    @got         ; 3
        bita   >$FF22
        beq    @got
        bita   >$FF22
        beq    @got
        bita   >$FF22
        beq    @got
        decb                ; ... and 13 cyc here
        bne    @w
        dec    AVB_TMO
        bne    @w
        puls   cc,a,b,x,y
        orcc   #1
        rts
@got
        AVBRXBITS
        stb    ,x+
        leay   -1,y
        lbne   @byte
        puls   cc,a,b,x,y
        andcc  #$FE
        rts
