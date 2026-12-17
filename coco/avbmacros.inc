; GPL-2.0-or-later. Include before use. One constant byte per argument.
; Write-only messages: use AVB_QUERY for commands that return a reply.
AVB_SEND MACRO
        IFGT \#-255
        ERROR "AVB_SEND takes at most 255 bytes"
        ENDC
        IFLE \#
        ERROR "AVB_SEND needs data"
        ENDC
        LDB #\#
        LBSR AVB_TXINLINE
        FCB \*
        ENDM

; CMD followed by zero to eight data bytes. No runtime checksum work.
AVB_SEND_FRAME MACRO
        IFGT \#-9
        ERROR "AVB_SEND_FRAME takes a command and up to eight data bytes"
        ENDC
        IFLE \#
        ERROR "AVB_SEND_FRAME needs a command"
        ENDC
@sum    SET \#-1+(\1)
        IFGE \#-2
@sum    SET @sum+(\2)
        ENDC
        IFGE \#-3
@sum    SET @sum+(\3)
        ENDC
        IFGE \#-4
@sum    SET @sum+(\4)
        ENDC
        IFGE \#-5
@sum    SET @sum+(\5)
        ENDC
        IFGE \#-6
@sum    SET @sum+(\6)
        ENDC
        IFGE \#-7
@sum    SET @sum+(\7)
        ENDC
        IFGE \#-8
@sum    SET @sum+(\8)
        ENDC
        IFGE \#-9
@sum    SET @sum+(\9)
        ENDC
        LDB #(\#+3)
        LBSR AVB_TXINLINE
        FCB $7E,\#-1,\*
        FCB (-@sum)&$FF
        ENDM
