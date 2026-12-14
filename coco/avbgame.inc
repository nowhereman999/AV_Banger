; avbgame.inc - AV_Banger game layer for avbdrv.asm (needs avbangerd protocol 0.5)
;   include avbdrv.asm
;   include avbgame.inc
; Fire-and-forget: every routine only queues bytes (AVB_SERVICE sends them from the
; IRQ) and never waits for the Pi. All preserve every register (CC except C), X too.
; C=0 queued, C=1 queue full -> command dropped (AVB_DROPS+1). Main-loop context only,
; like the rest of avbdrv. See GAMEDRV.md for bytes and cycles.
;
;  AVB_GAMEINIT                 AVB_INIT + AVB_DETECT. C=0: protocol >= 0.5, A=maj B=min.
;                              C=1: A=B=0 no reply, else A.B = too-old version (the
;                              new opcodes would be misparsed by it). Blocks <=0.5 s.
;  AVB_SFX     A=sfx            one-shot on an auto voice          80|s or 40 s
;  AVB_SFXV    A=voice B=sfx X=vol   given voice 0-15 (A>=16: auto) 44 v s vol 00
;  AVB_SFXP    A=voice B=sfx X=vol   same, protected (never stolen) 44 v s vol 02
;  AVB_LOOPON  A=voice B=sfx X=vol   loop, protected                44 v s vol 03
;  AVB_LOOPSTOP A=voice         stop that voice                    3v
;  AVB_RESERVE A=n              auto voices use 0..n-1 only (0 = all 16)  45 n
;  AVB_BGM     A=song B=fade    switch music: old song fades over B/10 s while the
;                              new one loads, then song A loops    66 n 01 t
;  AVB_BGMONCE A=song B=fade    same, plays once                    66 n 00 t
;  AVB_BGMSTOP A=fade           fade out / stop music               61 t
;  AVB_DUCK    A=level B=time   music+songs+MIDI to A/255 over B/10 s (sfx untouched)
;                              (A=$FF is unduck)                   67 lvl t
;  AVB_UNDUCK  A=time           back to full over A/10 s            67 FF t
;  AVB_PAUSEALL / AVB_RESUMEALL  song + music stream                 62 52 / 63 53
;  AVB_ALLSTOP                  sfx, music, song stop; unduck now   54 67 FF 00
AVB_SFX      equ  AVB_PLAY
AVB_LOOPSTOP equ  AVB_STOPV
AVB_BGMSTOP  equ  AVB_SONGSTOP

AVB_GAMEINIT lbsr AVB_INIT
        lbsr   AVB_DETECT
        bcs    @x           ; no reply: A=B=0, C=1
        tsta
        bne    @ok          ; major >= 1
        cmpb   #5
        bhs    @ok
        orcc   #1           ; 0.0-0.4: too old
@x      rts
@ok     andcc  #$FE
        rts

AVB_SFXV pshs   a,b
        lda    #0
        bra    avb_44
AVB_SFXP pshs   a,b
        lda    #2
        bra    avb_44
AVB_LOOPON pshs a,b
        lda    #3
avb_44   sta    AVB_T+4       ; flags
        stb    AVB_T+2       ; sfx
        tfr    x,d          ; B = volume (A,B restored by avb_go)
        stb    AVB_T+3
        lda    ,s           ; caller's A = voice
        cmpa   #16
        blo    @v
        lda    #$FF         ; auto
@v      sta    AVB_T+1
        lda    #$44
        sta    AVB_T
        ldb    #5
        lbra   avb_go

AVB_RESERVE pshs a,b
        lda    #$45
        lbra   avb_op1

AVB_BGM  pshs   a,b
        lda    #1
        bra    avb_66
AVB_BGMONCE pshs a,b
        clra
avb_66   sta    AVB_T+2       ; flags
        ldd    ,s           ; A = song, B = fade
        sta    AVB_T+1
        stb    AVB_T+3
        lda    #$66
        sta    AVB_T
        ldb    #4
        lbra   avb_go

AVB_DUCK pshs   a,b
        sta    AVB_T+1
        stb    AVB_T+2
        bra    avb_67
AVB_UNDUCK pshs a,b
        sta    AVB_T+2
        lda    #$FF
        sta    AVB_T+1
avb_67   lda    #$67
        sta    AVB_T
        ldb    #3
        lbra   avb_go

AVB_ALLSTOP pshs a,b
        ldd    #$5467
        std    AVB_T
        ldd    #$FF00
        std    AVB_T+2
        ldb    #4
        lbra   avb_go
AVB_PAUSEALL pshs a,b
        ldd    #$6252
        bra    avb_pr
AVB_RESUMEALL pshs a,b
        ldd    #$6353
avb_pr   std    AVB_T
        ldb    #2
        lbra   avb_go
