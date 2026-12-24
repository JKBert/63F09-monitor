; crt0.s : start of a console written in C, executed in place in a NOR chip (console.ld, linked once for each chip).  Only the
; data that change go to the internal RAM.  X = information block of the monitor, given to main.
; Then the calls of the services of the monitor, for C.
; Copyright (C) 2026 Dr. BERTRAND Joel, Claude

STACK     = $FFFCF000           ; below the 4 KiB of the monitor

        .section .start,"ax"
        .globl  _start
_start:
        ldmd    #$39            ; the mode of the console, then S, before any use of the stack
        lds     #STACK
        tfr     x,u             ; the information block
        ldx     #__data_load
        ldy     #__data_start
        ldw     #__data_length
        beq     bss0
        tfm     x+,y+
bss0:
        ldx     #__bss_start
bss:    cmpx    #__bss_end
        beq     go
        clr     ,x+
        bra     bss
go:     pshs    u
        jsr     main
halt:   bra     halt

; C : the first argument is at 4,s, an int result in X, a char result in A ; U is kept by the callee
        .globl  mon_putc
mon_putc:
        lda     7,s
        pshs    u
        jsr     $FFFF0018
        puls    u,pc
        .globl  mon_puts
mon_puts:
        ldx     4,s
        pshs    u
        jsr     $FFFF0020
        puls    u,pc
        .globl  mon_monitor
mon_monitor:                    ; the prompt of the monitor, returns after cont
        pshs    u
        jsr     $FFFF0038
        puls    u,pc
        .globl  mon_getc
mon_getc:
        pshs    u
        jsr     $FFFF0008
        puls    u,pc
