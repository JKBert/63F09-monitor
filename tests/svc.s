; svc.s : a program in RAM that uses the services of the monitor the way the console will.
; Copyright (C) 2026 Dr. BERTRAND Joel, Claude
VERSION = $FFFF0000
GETC    = $FFFF0008
PUTC    = $FFFF0018
PUTS    = $FFFF0020
SETHOOK = $FFFF0028
MARK    = $FFFC1800
        .text
        .globl  _start
_start:
        clr     MARK
        jsr     VERSION
        adda    #'0'
        jsr     PUTC
        ldx     #msg
        jsr     PUTS
        ldb     #25             ; SWI3
        ldx     #handler
        jsr     SETHOOK
        stx     old
        swi3
        lda     MARK
        jsr     PUTC
        ldb     #25
        ldx     old
        jsr     SETHOOK
        jsr     GETC            ; received by the interrupt of the monitor
        jsr     PUTC
        rts
handler:
        pshs    a
        lda     #'H'
        sta     MARK
        puls    a
        rti
msg:    .asciz  " services "
; $FFFC1200 : what the console does.  SWI3, then LDMD while S is not loaded, its own stack, and the services of the monitor
        .org    0x200
        ldb     #25
        ldx     #entry
        jsr     SETHOOK
        swi3
entry:  ldmd    #$31            ; 32 bits, FPU, IS = 0
        lds     #$FFFC4000
        ldx     #msg2
        jsr     PUTS
        jsr     GETC            ; by the reception interrupt of the monitor, in the new mode
        jsr     PUTC
        jsr     GETC
        jsr     PUTC
done:   nop
        bra     done
msg2:   .asciz  " mode31 "
old:    .long   0
