; ret.s : a program in RAM which calls the monitor (sv_monitor) with known registers and vectors, and checks them after cont.
; Copyright (C) 2026 Dr. BERTRAND Joel, Claude
PUTS    = $FFFF0020
SETHOOK = $FFFF0028
GETHOOK = $FFFF0030
MONITOR = $FFFF0038
SAVE    = $FFFC1800
        .text
        .globl  _start
_start:                                 ; $FFFC1000 : on the stack of the monitor, the call is refused
        jsr     MONITOR
        bcs     r1
        ldx     #msg_bad
        jmp     PUTS
r1:     ldx     #msg_ref
        jmp     PUTS
        .org    0x100                   ; $FFFC1100 : on its own stack
        sts     SAVE
        lds     #$FFFC4000
        ldb     #25
        ldx     #h25
        jsr     SETHOOK
        ldb     #29
        ldx     #h29
        jsr     SETHOOK
        ldb     #23                     ; the reception of the ACIA0 of the monitor
        jsr     GETHOOK
        stx     SAVE+4
        ldw     #$5A6B
        ldy     #$11223344
        ldu     #$55667788
        ldx     #$99AABBCC
        lda     #$C3
        tfr     a,dp
        ldd     #$1234
        andcc   #$AF                    ; I and F open
        orcc    #$09                    ; N and C
        jsr     MONITOR
        bcs     bad                     ; carry clear after cont
        cmpd    #$1234
        bne     bad
        cmpw    #$5A6B
        bne     bad
        cmpx    #$99AABBCC
        bne     bad
        cmpy    #$11223344
        bne     bad
        cmpu    #$55667788
        bne     bad
        cmps    #$FFFC4000
        bne     bad
        tfr     dp,a
        cmpa    #$C3
        bne     bad
        tfr     cc,a
        bita    #$50
        bne     bad
        ldb     #25
        jsr     GETHOOK
        cmpx    #h25
        bne     bad
        ldb     #29
        jsr     GETHOOK
        cmpx    #h29
        bne     bad
        ldb     #23
        jsr     GETHOOK
        cmpx    SAVE+4
        bne     bad
        ldx     #msg_ok
        bra     end
bad:    ldx     #msg_bad
end:    jsr     PUTS
        lds     SAVE
        rts
h25:    rti
h29:    rti
msg_ref: .asciz " refused "
msg_ok:  .asciz " restored "
msg_bad: .asciz " WRONG "
