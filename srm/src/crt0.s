; crt0.s : start of the SRM console, written in C and executed in place in a NOR chip (console.ld, linked once for each chip), and
; the services of the monitor for C.  X = information block of the monitor, given to main.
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
bss0:   ldx     #__bss_start
bss:    cmpx    #__bss_end
        beq     go
        clr     ,x+
        bra     bss
go:     pshs    u
        jsr     main
halt:   bra     halt

; C : the first argument is at 4,s, an int result in X, a char result in A ; U is kept by the callee
        .text
        .globl  mon_putc
mon_putc:
        lda     7,s
        pshs    u
        jsr     $FFFF0018
        puls    u,pc
        .globl  mon_getc
mon_getc:
        pshs    u
        jsr     $FFFF0008
        puls    u,pc
        .globl  mon_kbhit
mon_kbhit:                      ; int : 1 when a character is there
        pshs    u
        ldx     #0
        jsr     $FFFF0010
        beq     kb9
        ldx     #1
kb9:    puls    u,pc
        .globl  mon_monitor
mon_monitor:                    ; the prompt of the monitor, returns after cont
        pshs    u
        jsr     $FFFF0038
        puls    u,pc

; The halt of a system booted by the console (boot.h) : JSR to here, on a stack of the system, MMU off, 32-bit mode, IRQ, FIRQ and
; EIRQ masked, the other cores stopped.  The console prompts ; continue returns with every register as it was.  EIRQ stay masked.
        .globl  halt_entry
halt_entry:
        pshs    cc,a,b,e,f,dp,x,y,u
        orcc    #$50
        dii
        tfr     v,x
        pshs    x
        sto     >halt_o
        sts     >halt_s
        lds     #STACK
        clra
        tfr     a,dp
        jsr     halted_console
        lds     >halt_s
        ldo     >halt_o
        puls    x
        tfr     x,v
        puls    cc,a,b,e,f,dp,x,y,u
        rts

        .section .bss
halt_s: .space  4
halt_o: .space  8
        .text

; void enter_kernel(uint32_t entry, const void *information, uint32_t magic) : every interrupt masked, X = information,
; Q = magic, and the kernel.  It does not come back.
        .globl  enter_kernel
enter_kernel:
        orcc    #$50
        dii
        ldx     8,s
        ldq     12,s
        jmp     [4,s]
