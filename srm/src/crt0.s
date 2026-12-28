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
; EIRQ masked.  The console stops the other cores, prompts ; continue starts them again and returns with every register as it was.
; EIRQ stay masked.
        .globl  halt_entry
halt_entry:
        pshs    cc,a,b,e,f,dp,x,y,u
        orcc    #$50
        dii
        lda     $FFFEA000       ; register 0 of the BAC : the cores which run
        ldb     $FFFEA001       ; the bit of this core, the only one written : the others stop, before anything of the console is
        stb     $FFFEA000       ; used (a write which names no core is refused)
        sta     >halt_cores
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
        lda     >halt_cores     ; the other cores go on where they were
        sta     $FFFEA000
        puls    cc,a,b,e,f,dp,x,y,u
        rts

        .section .bss
halt_s: .space  4
halt_o: .space  8
halt_cores:
        .space  1
        .text

; The reboot asked by a system (boot.h) : same conditions as halt, it does not come back
        .globl  reboot_entry
reboot_entry:
        orcc    #$50
        dii
        ldb     $FFFEA001
        stb     $FFFEA000       ; the other cores stop
        lds     #STACK
        clra
        tfr     a,dp
        jsr     rebooted_console
rb:     bra     rb

; void enter_kernel(uint32_t entry, const void *information, uint32_t magic) : every interrupt masked, X = information,
; Q = magic, and the kernel.  It does not come back.
        .globl  enter_kernel
enter_kernel:
        orcc    #$50
        dii
        ldx     8,s
        ldq     12,s
        jmp     [4,s]
