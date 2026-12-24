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

        .bss
        .space  2048
stack_top:
