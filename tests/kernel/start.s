; start.s : entry of the test kernel booted by the SRM console.  Its own stack first, then Q (magic) and X (information) to C.
; Copyright (C) 2026 Dr. BERTRAND Joel, Claude
        .section .start,"ax"
        .globl  _start
_start:
        lds     #stack_top
        stq     entry_magic     ; before A is used
        stx     entry_info
        tfr     cc,a
        sta     entry_cc
        jsr     kmain
halt:   nop                     ; not a branch to itself : SIMH would stop before the line is empty
        bra     halt

; uint32_t call_halt(uint32_t address) : calls the halt of the console with known registers ; returns a mask of those which
; did not come back (0 : all there)
        .text
        .globl  call_halt
call_halt:
        pshs    y,u
        ldx     12,s
        stx     halt_at
        orcc    #$50
        dii
        ldy     #$11223344
        ldu     #$55667788
        ldx     #$99AABBCC
        ldq     #$A1B2C3D4
        jsr     [halt_at]
        stq     got_q
        stx     got_x
        sty     got_y
        stu     got_u
        ldx     #0
        ldq     got_q
        cmpd    #$A1B2
        bne     bad1
        cmpw    #$C3D4
        beq     ok1
bad1:   leax    1,x
ok1:    ldy     got_x
        cmpy    #$99AABBCC
        beq     ok2
        leax    2,x
ok2:    ldy     got_y
        cmpy    #$11223344
        beq     ok3
        leax    4,x
ok3:    ldy     got_u
        cmpy    #$55667788
        beq     ok4
        leax    8,x
ok4:    puls    y,u
        rts

; where the second core goes : it says that it runs, then waits to be stopped
        .globl  secondary
secondary:
        stx     >second_x
        lda     #$5A
        sta     >second_ran
sec1:   inc     >second_count+3 ; it runs : the low byte of the counter moves
        bra     sec1

        .bss
        .globl  second_x
        .globl  second_ran
        .globl  second_count
second_x:   .space  4
second_ran: .space  1
second_count: .space 4
halt_at:    .space  4
got_q:      .space  4
got_x:      .space  4
got_y:      .space  4
got_u:      .space  4
        .space  2048
stack_top:
