; monitor.s : ROM monitor of the 63F09 SoC.  Step 1 : start, LEDs, console on the ACIA0, interrupts, services, memory commands.
; Step 2 (nor.s, xfer.s) : NOR and its two consoles, XMODEM, S-records, flashing.
; Specification : SPEC_MONITEUR.md.  Copyright (C) 2026 Dr. BERTRAND Joel, Claude
;
; 32-bit mode with FPU and IS ($39) : LDMD is the first instruction, and IS = 1 lets the console load its own MD on entry.
; RAM : only the last 4 KiB of the internal RAM ($FFFCF000-$FFFCFFFF).
;
; Interrupts : every ROM vector jumps through a word of RAM (HOOKS), set to a handler of the monitor before S is loaded.  The console
; uses the interrupts of the monitor and installs its own handlers with the service sv_sethook (IRQ : the companion, so the USB).
; A handler ends with RTI and saves every register it uses (with MD(FM) = 0, EIRQ and FIRQ stack PC and CC only) ; it uses no direct
; addressing (DS and DP belong to the interrupted program).

PIA0      = $FFFEF000           ; 8 LEDs (1 : lit) : bit 7 monitor, bit 6 error, bits 5-0 code
PIA0_CR   = $FFFEF001
ACIA      = $FFFEE000           ; +0 status / control, +1 data, +2 divisor high, +3 divisor low
BAC       = $FFFEA000
AMC       = $FFFE1000
NORA      = $80000000           ; console A, then console B
NORB      = $80080000
CHIP      = $00080000
CONMAX    = CHIP-64             ; longest image of a console
WDG       = $FFFE9000           ; +0..3 reload, +4 state

LED_MON   = $80
LED_ERR   = $40
P_ENTRY   = 1                   ; progress codes
P_RAM     = 2
P_ACIA    = 3
P_WAIT    = 4
P_NOR     = 5
P_CONS    = 6
P_FLASH   = 7
E_RAM     = 1                   ; error codes
E_NOR     = 2
E_HEADER  = 3
E_CRC     = 4
E_IRQ     = 5
E_FLASH   = 6

VERSION   = 3
BAUDDIV   = 12                  ; 24 MHz / (16 * 13) = 115385 bauds
RXCTRL    = $95                 ; 8N1, /16, reception interrupt
POLLCTRL  = $15
WAITLOOPS = 40000               ; iterations of the wait loop for 2 s, per MHz of the cores

STACK     = $FFFD0000
RAM4K     = $FFFCF000
NUM       = $FFFCF000           ; 8 bytes : the last number read, big-endian
ADR       = $FFFCF008           ; 4
ADR2      = $FFFCF00C           ; 4
LEN       = $FFFCF010           ; 4
CRC       = $FFFCF014           ; 4
PTR       = $FFFCF018           ; 4 : next character of the line
GOADR     = $FFFCF01C           ; 4 : default of g
WIDTH     = $FFFCF020           ; 1
NDIG      = $FFFCF021           ; 1
RXHEAD    = $FFFCF022           ; 1 : written by the handler of the ACIA0
RXTAIL    = $FFFCF023           ; 1
POLLMODE  = $FFFCF024           ; 1 : the EIRQ are masked, the ACIA0 is polled
CCMASK    = $FFFCF025           ; 1 : bits I and F kept by the monitor
CAUSE     = $FFFCF026           ; 1 : CC after the BITMD of the last TRAP
ROW       = $FFFCF030           ; 16 : the bytes of a line of d
GEN       = $FFFCF040           ; 4 : generation of the last console examined
GENA      = $FFFCF044
GENB      = $FFFCF048
NEWGEN    = $FFFCF04C
FBASE     = $FFFCF050           ; 4 : chip being flashed
FOFF      = $FFFCF054           ; 4 : next offset to write
FLEN      = $FFFCF058           ; 4 : length of the file
ERASED    = $FFFCF05C           ; 4 : erased up to this offset
SOFF      = $FFFCF060           ; 4 : nor_sector : offset, start and size of its sector
SBEG      = $FFFCF064
SSIZE     = $FFFCF068
WCOUNT    = $FFFCF06C           ; 4
NSEC      = $FFFCF070           ; 2
NREG      = $FFFCF072           ; 1
STATEA    = $FFFCF073
STATEB    = $FFFCF074
FERR      = $FFFCF075
FPTR      = $FFFCF076           ; 4
BLEN      = $FFFCF07A           ; 2
LKOLD     = $FFFCF07C           ; 1 : LINK_CTRL before link on
HOOKS     = $FFFCF080           ; 31 words of 4 bytes, by vector
LINE      = $FFFCF100           ; 128
LINEMAX   = 120
HDR       = $FFFCF180           ; 64 : header of the console being flashed
XSINK     = $FFFCF1C0           ; 4 : XMODEM
XCRC      = $FFFCF1C4           ; 4
XLEN      = $FFFCF1C8           ; 2
XBLK      = $FFFCF1CA
XNUM      = $FFFCF1CB
XNOT      = $FFFCF1CC
XERR      = $FFFCF1CD
STYPE     = $FFFCF1CE           ; S-records
SCNT      = $FFFCF1CF
SALEN     = $FFFCF1D0
SSUM      = $FFFCF1D1
XBUF      = $FFFCF400           ; 1024
INFO      = $FFFCF1E0           ; 32 : information block for the console : version, console A or B, baud divisor (2), chip,
                                ; size of the chip, entry, RAM of the monitor (4 bytes each from offset 4)
ENTREE_CONSOLE = HOOKS+4*25     ; the hook of SWI3
HSAVE     = $FFFCF340           ; 124 : the hooks of a console that waits (sv_monitor)
CSP       = $FFFCF3C0           ; 4 : its stack pointer
INMON     = $FFFCF3C4           ; 1 : a console waits : cont returns to it
C1SAVE    = $FFFCF3C5           ; 1 : its bit 2 of LINK_CTRL (the ACIA1)
SMPGO     = $FFFCF3D4           ; 4 : where a core other than 0 goes (written by a system before it starts it), 0 : wait
SAVO      = $FFFCF3C8           ; 8 : its O
GSP       = $FFFCF3D0           ; 4 : the stack at the g in progress, 0 : none ; sv_monitor works below it
RXBUF     = $FFFCF200           ; 256

        .text
; ---------------------------------------------------------------- services, at $FFFF0000, 8 bytes each : the addresses are stable
        .globl  services
services:
        jmp     >sv_version     ; $FFFF0000 : A = version
        .balign 8
        jmp     >getc           ; $FFFF0008 : A = character, waits
        .balign 8
        jmp     >kbhit          ; $FFFF0010 : Z = 0 when a character is there
        .balign 8
        jmp     >putc           ; $FFFF0018 : sends A
        .balign 8
        jmp     >puts           ; $FFFF0020 : sends the string at X (X moves to its end)
        .balign 8
        jmp     >sv_sethook     ; $FFFF0028 : vector B (0-30), handler X ; X = the previous one
        .balign 8
        jmp     >sv_gethook     ; $FFFF0030 : vector B ; X = its handler
        .balign 8
        jmp     >sv_monitor     ; $FFFF0038 : the prompt of the monitor, until cont
        .balign 8

        .globl  _start
_start:
        ldmd    #$39            ; must be the first instruction
        orcc    #$50
; every core starts from the reset vector : only the core 0 runs the monitor.  The others touch nothing (no stack, no RAM of
; the monitor written) and go where the system says, X = that address, MD = $39, every interrupt masked.
        lda     BAC+1           ; the bit of this core ; 0 : a SoC with one core only
        cmpa    #$01
        bls     core0
core_wait:
        ldx     >SMPGO
        beq     core_wait
        jmp     ,x
core0:
        lda     #$01
        sta     BAC             ; the others stopped (after a reset which left them started)
        clr     WDG+4           ; after a reset by the watchdog it stays armed, with the same short time
; the LEDs before anything that can fail ; no stack, no RAM
        clr     PIA0_CR         ; the direction register
        lda     #$FF
        sta     PIA0
        lda     #$04
        sta     PIA0_CR         ; the data register
        lda     #P_ENTRY
        sta     PIA0
; test of the 4 KiB of the monitor, registers only
        lda     #P_RAM
        sta     PIA0
        ldx     #RAM4K
        clrd
rt1:    tfr     b,e
        eorr    a,e
        ste     ,x+
        addd    #1
        cmpx    #STACK
        bne     rt1
        ldx     #RAM4K
        clrd
rt2:    tfr     b,e
        eorr    a,e
        cmpe    ,x+
        lbne    ramfail
        addd    #1
        cmpx    #STACK
        bne     rt2
; the hooks, before S is loaded (no interrupt, not even NMI, before that)
        ldx     #defaults
        ldy     #HOOKS
        ldw     #31*4
        tfm     x+,y+
        clrd
        std     GOADR
        std     GOADR+2
        std     SMPGO
        std     SMPGO+2
        sta     RXHEAD
        sta     RXTAIL
        sta     POLLMODE
        sta     CCMASK
        sta     INMON
        std     INFO+4          ; no console yet
        std     INFO+6
        std     GSP
        std     GSP+2
        lds     #STACK
; the settings (MRAM), then the ACIA0, its interrupt, then every interrupt
        lbsr    set_load
        lda     #1
        sta     TXGUARD
        clr     BRK
        lbsr    acia_init
        eni
        lda     #P_ACIA
        sta     PIA0
        ldx     #msg_banner
        lbsr    puts
        lbsr    amc_init
        ldx     #NORA
        lbsr    nor_cfi
        pshs    cc
        lbsr    nor_read
        puls    cc
        bne     nonor
        lda     #P_NOR
        sta     PIA0
        bra     st_wait
nonor:  lda     #LED_MON+LED_ERR+E_NOR
        sta     PIA0
        ldx     #msg_absent
        lbsr    puts
; 2 s for a character or a BREAK
st_wait:
        lda     PIA0
        bita    #LED_ERR
        bne     st_w1
        lda     #P_WAIT
        sta     PIA0
st_w1:
        ldx     #msg_wait
        lbsr    puts
        ldb     BAC+31          ; frequency of the cores in MHz
        clra
        tfr     d,w             ; W : MHz
wt0:    ldx     #WAITLOOPS
wt1:    lbsr    kbhit
        bne     stay
        leax    -1,x
        bne     wt1
        decw
        bne     wt0
; nothing : the SRM console boots
        lbsr    con_choose
        tsta
        beq     nocons
        lbra    handover

nocons: lda     PIA0
        bita    #LED_ERR
        bne     nc_msg
        lda     #LED_MON+LED_ERR+E_HEADER
        ldb     STATEA
        orb     STATEB
        bitb    #$02
        beq     nc_led
        lda     #LED_MON+LED_ERR+E_CRC
nc_led: sta     PIA0
nc_msg: ldx     #msg_nocons
        lbsr    puts
        lbra    prompt
stay:   lbsr    getc            ; the character only meant "stay"
        clr     TXGUARD
        lda     BRK             ; a BREAK : the way out of wrong settings
        beq     st_nobrk
        lbsr    set_defaults
        clr     FLOW
        ldd     BAUD
        std     ACIA+2
        lbsr    acia_noflow
        ldx     #msg_break
        lbsr    puts
st_nobrk:
        lda     PIA0
        bita    #LED_ERR
        bne     st_msg
        lda     #LED_MON
        sta     PIA0
st_msg: ldx     #msg_stay
        lbsr    puts
        lbra    prompt

ramfail:
        lda     #LED_ERR+E_RAM
        sta     PIA0
rf1:    bra     rf1

; ---------------------------------------------------------------- hand-over to a console (SPEC_MONITEUR.md, 9)
; X : its chip.  The console starts in the mode of the monitor, through SWI3 : it does LDMD, then LDS, before any use of the
; stack.  X = the information block.
handover:
        clr     TXGUARD
        clr     INMON
        clrd
        std     GSP
        std     GSP+2
        lda     #LED_MON+P_CONS
        sta     PIA0
        lda     #VERSION
        sta     INFO
        lda     #'A'
        cmpx    #NORA
        beq     ho1
        lda     #'B'
ho1:    sta     INFO+1
        ldd     BAUD
        std     INFO+2
        lda     FLOW
        sta     INFO+20                 ; flags
        lda     #1
        sta     INFO+21                 ; select line of the MRAM
        ldd     #ZONEA                  ; the zone of this console in the MRAM, and its size
        cmpx    #NORA
        beq     ho_z
        ldd     #ZONEB
ho_z:   std     INFO+22
        ldd     #ZONESZ
        std     INFO+24
        stx     INFO+4                  ; the chip
        ldd     #CHIP/65536
        std     INFO+8                  ; its size
        clrd
        std     INFO+10
        leax    64,x
        stx     INFO+12                 ; the entry
        stx     ENTREE_CONSOLE          ; the hook of SWI3
        ldx     #RAM4K
        stx     INFO+16                 ; the RAM of the monitor, to leave alone
        lbsr    vid_load                ; the screen asked for by set video, 0 : auto
        ldd     VIDW
        std     INFO+26
        ldd     VIDH
        std     INFO+28
        lbsr    font_load               ; set font, 0 : auto
        lda     FONTV
        sta     INFO+30
        ldx     #msg_booting
        lbsr    puts
        lda     INFO+1
        lbsr    putc
        lbsr    crlf
        lbsr    tx_drain                ; the console may set the ACIA0 again
        lda     AMC+$21                 ; the ACIA1 to its outside port (the cp commands left it idle)
        ora     #$04
        sta     AMC+$21
        ldx     #INFO
        swi3

c_boot: tst     INMON           ; a fresh start of a console needs a reset : its hooks and interrupts would stay
        beq     bt_ok
        ldx     #msg_waits
        lbra    puts
bt_ok:  ldx     PTR
        lbsr    skip
        lda     ,x
        beq     bt_auto
        anda    #$DF
        ldx     #NORA
        cmpa    #'A'
        beq     bt_one
        ldx     #NORB
        cmpa    #'B'
        beq     bt_one
        ldx     #msg_bootarg
        lbra    puts
bt_one: lbsr    con_state
        cmpa    #3
        beq     handover
        bra     bt_none
bt_auto:
        lbsr    con_choose
        tsta
        bne     handover
bt_none:
        ldx     #msg_nocons
        lbra    puts

; ---------------------------------------------------------------- a console calls the monitor, cont goes back to it
; The console calls this service (JSR $FFFF0038), in its 32-bit mode, on a stack of its own, with the reception of the ACIA0
; open as at the hand-over and its own interrupt sources stopped.  IRQ and FIRQ are masked until cont.  The monitor never
; changes the masks of the EIRQ, which cannot be read back (except after an error : ENI, as at the hand-over).  Every register
; and vector is restored.  The operator may use the ACIA1, the SPI, the TWI, the link and the AMC windows.
; Carry set on return : refused (the monitor is already there, or the caller is on the stack of the monitor).
sv_monitor:
        pshs    cc,a,b,e,f,dp,x,y,u
        orcc    #$50
        tst     INMON
        bne     mo_no
        cmps    #RAM4K
        bhs     mo_no
        sto     SAVO
        sts     CSP
        lds     #STACK
        ldx     GSP             ; a program of g on the stack of the monitor : stay below what it will return to
        beq     mo_st
        tfr     x,s
mo_st:
        ldx     #HOOKS          ; its hooks : kept, then the monitor takes the ACIA0 and the exceptions (vectors 23 to 30)
        ldy     #HSAVE
        ldw     #31*4
        tfm     x+,y+
        ldx     #defaults+4*23
        ldy     #HOOKS+4*23
        ldw     #8*4
        tfm     x+,y+
        lda     AMC+$21
        anda    #$04
        sta     C1SAVE
        lda     #1
        sta     INMON
        lbsr    acia_rxon
        ldx     #msg_called
        lbsr    puts
        lda     #'A'
        ldx     INFO+4
        cmpx    #NORB
        bne     mo_a
        lda     #'B'
mo_a:   lbsr    putc
        ldx     #msg_cont
        lbsr    puts
        lbra    prompt
mo_no:  puls    cc,a,b,e,f,dp,x,y,u
        orcc    #$01
        rts

c_cont: tst     INMON
        bne     co_go
        ldx     #msg_nowait
        lbra    puts
co_go:  orcc    #$50
        clr     INMON
        lbsr    tx_drain
        ldx     #HSAVE
        ldy     #HOOKS
        ldw     #31*4
        tfm     x+,y+
        lda     AMC+$21
        anda    #$FB
        ora     C1SAVE
        sta     AMC+$21
        lbsr    acia_rxon
        ldo     SAVO
        lds     CSP
        puls    cc,a,b,e,f,dp,x,y,u
        andcc   #$FE
        rts

; the reception of the ACIA0 by its interrupt, unless it is polled
acia_rxon:
        lda     POLLMODE
        bne     ax9
        lda     #RXCTRL
        sta     ACIA
ax9:    rts

; Z set : X is the chip of the console that waits
waiting:
        tst     INMON
        beq     wg_no
        cmpx    INFO+4
        rts
wg_no:  andcc   #$FB
        rts

; ---------------------------------------------------------------- command loop
restart:                        ; after an error : the stack is loaded again
        lds     #STACK
        lda     POLLMODE
        bne     rs1
        eni
rs1:    lda     CCMASK
        ora     INMON
        beq     prompt
        orcc    #$50            ; an IRQ or FIRQ without handler stays masked
prompt:
        ldx     #msg_prompt
        lbsr    puts
        lbsr    getline
        ldx     #LINE
        lbsr    skip
        lda     ,x
        beq     prompt
        ldy     #commands
cmd1:   ldu     ,y              ; the name
        beq     unknown
        pshs    x
cmd2:   lda     ,u+
        beq     cmd3
        cmpa    ,x+
        beq     cmd2
        bra     cmd4
cmd3:   lda     ,x              ; the word must end here
        beq     cmd5
        cmpa    #' '
        beq     cmd5
cmd4:   puls    x
        leay    9,y
        bra     cmd1
cmd5:   leas    4,s
        stx     PTR
        lda     8,y             ; the argument of the command (the width)
        sta     WIDTH
        jsr     [4,y]
        bra     prompt
unknown:
        pshs    x
        ldx     #msg_unknown
        lbsr    puts
        puls    x
        lbsr    puts
        lbsr    crlf
        bra     prompt
syntax:
        ldx     #msg_syntax
        lbsr    puts
        bra     restart

; ---------------------------------------------------------------- serial line
sv_version:
        lda     #VERSION
        rts

putc:   pshs    a
        lda     TXGUARD
        bne     pc3
pc1:    lda     ACIA
        bita    #$02
        beq     pc1
        bra     pc2
; at the start : CTS may never come (nothing on the line), after a while the flow control is dropped
pc3:    pshs    x
        ldx     #$00040000
pc4:    lda     ACIA
        bita    #$02
        bne     pc5
        leax    -1,x
        bne     pc4
        lbsr    acia_noflow
        clr     TXGUARD
        puls    x
        bra     pc1
pc5:    puls    x
pc2:    puls    a
        sta     ACIA+1
        rts

puts:   pshs    a
ps1:    lda     ,x+
        beq     ps2
        bsr     putc
        bra     ps1
ps2:    puls    a
        rts

crlf:   pshs    a
        lda     #13
        bsr     putc
        lda     #10
        bsr     putc
        puls    a
        rts

kbhit:  pshs    a
        lda     POLLMODE
        bne     kb1
        lda     RXHEAD
        cmpa    RXTAIL          ; Z = 0 : something in the buffer
        puls    a
        rts
kb1:    lda     ACIA
        anda    #$01            ; Z = 0 : RDRF
        puls    a
        rts

getc:   bsr     kbhit
        beq     getc
        lda     POLLMODE
        beq     gc1
        lda     ACIA+1
        rts
gc1:    pshs    b,x
        ldx     #RXBUF
        ldb     RXTAIL
        abx
        lda     ,x
        inc     RXTAIL
        ldb     AFEON           ; there is room again : the interrupt that a full buffer had cut
        beq     gc2
        ldb     #RXCTRL
        stb     ACIA
gc2:    puls    b,x
        rts

; Z set when the next character received is Ctrl-C, which is then taken
ctrlc:  lbsr    kbhit
        beq     cc8
        pshs    a,b,x
        lda     POLLMODE
        beq     cc1
        lda     ACIA+1          ; polled : the character cannot be looked at without being taken
        bra     cc2
cc1:    ldx     #RXBUF
        ldb     RXTAIL
        abx
        lda     ,x
        cmpa    #3
        bne     cc3
        inc     RXTAIL
cc2:    cmpa    #3
cc3:    puls    a,b,x
        rts
cc8:    andcc   #$FB
        rts

; reads LINE, with echo and erasing
getline:
        ldx     #LINE
        clrb
gl1:    bsr     getc
        cmpa    #13
        beq     gl9
        cmpa    #10
        beq     gl1
        cmpa    #8
        beq     gl2
        cmpa    #127
        beq     gl2
        cmpa    #' '
        blo     gl1
        cmpb    #LINEMAX
        bhs     gl1
        sta     ,x+
        incb
        lbsr    putc
        bra     gl1
gl2:    tstb
        beq     gl1
        decb
        leax    -1,x
        lda     #8
        lbsr    putc
        lda     #' '
        lbsr    putc
        lda     #8
        lbsr    putc
        bra     gl1
gl9:    clr     ,x
        lbra    crlf

; ---------------------------------------------------------------- interrupts
sv_sethook:                     ; A and B are changed ; the store of the 4 bytes is one instruction
        pshs    y,u
        lda     #4
        mul                     ; D = 4 * B
        ldy     #HOOKS
        leay    d,y
        ldu     ,y
        stx     ,y
        tfr     u,x
        puls    y,u
        rts

sv_gethook:
        pshs    a,b,y
        lda     #4
        mul
        ldy     #HOOKS
        leay    d,y
        ldx     ,y
        puls    a,b,y
        rts

; the reception of the ACIA0 (EIRQ23), into RXBUF ; a character that finds it full is lost
h_acia0:
        pshs    d,x
        lda     ACIA
        bita    #$01
        beq     ha9
        ldb     RXHEAD          ; buffer full with RTS/CTS : the character stays in the FIFO, RTS_n rises
        incb
        cmpb    RXTAIL
        bne     ha1
        ldb     AFEON
        beq     ha1
        ldb     #POLLCTRL
        stb     ACIA
        bra     ha9
ha1:    ldx     #RXBUF
        ldb     RXHEAD
        abx
        tfr     a,b             ; the status
        lda     ACIA+1
        sta     ,x
        bne     ha2
        bitb    #$10            ; a framing error on a null character : BREAK
        beq     ha2
        ldb     #1
        stb     BRK
ha2:    ldb     RXHEAD
        incb
        cmpb    RXTAIL
        beq     ha9
        stb     RXHEAD
ha9:    puls    d,x
        rti

; A vector stub does not touch the stack : with IS = 1 the handler runs with "S not loaded", so it may execute LDMD before it loads S
; (entry of the console by SWI3).  No interrupt is taken before the first use of S.
.macro  vstub n
v\n:    jmp     [HOOKS+4*\n]
u\n:    pshs    d,x
        ldb     #\n
        lbra    unexpected
.endm
        .irp    n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,25,26,27,28,29,30
        vstub   \n
        .endr
v24:    jmp     [HOOKS+4*24]
u24:    bitmd   #$C0            ; N Z : the cause, MD(7:6) (un_trap)
        pshs    d,x             ; (no flag changed)
        tfr     cc,a
        sta     CAUSE
        ldb     #24
        lbra    unexpected

; B : the vector ; D and X of the interrupted program are on the stack
unexpected:
        lda     #LED_MON+LED_ERR+E_IRQ
        sta     PIA0
        ldx     #msg_irq
        lbsr    puts
        pshs    b
        tfr     b,a
        lbsr    phex2
        puls    b
        ldx     #msg_irqn
        lbsr    puts
        cmpb    #24
        blo     un_eirq
        cmpb    #24
        beq     un_trap
        cmpb    #27             ; FIRQ, IRQ : masked in the program that goes on
        beq     un_cc
        cmpb    #28
        beq     un_cc
        lbra    restart         ; SWI, SWI2, SWI3, NMI
un_cc:  lbsr    crlf
        lda     #1
        sta     CCMASK
        puls    d,x
        pshs    a
        lda     1,s             ; the stacked CC
        ora     #$50
        sta     1,s
        puls    a
        rti
un_trap:                        ; N Z of the BITMD : 00 illegal instruction, 01 privilege,
        lda     CAUSE           ; 10 division by zero, 11 page fault
        anda    #$0C
        ldx     #msg_illegal
        tsta                    ; (LDX has changed Z)
        beq     un_t1
        ldx     #msg_priv
        cmpa    #$04
        beq     un_t1
        ldx     #msg_divzero
        cmpa    #$08
        beq     un_t1
        ldx     #msg_pagefault
un_t1:  lbsr    puts
        lbra    restart
un_eirq:                        ; a level that cannot be masked alone : every EIRQ masked, the ACIA0 polled
        dii
        lda     #1
        sta     POLLMODE
        lda     #POLLCTRL
        sta     ACIA
        ldx     #msg_masked
        lbsr    puts
        lbra    restart

; ---------------------------------------------------------------- numbers
skip:   lda     ,x
        cmpa    #' '
        bne     sk1
        leax    1,x
        bra     skip
sk1:    rts

; reads a hexadecimal number at PTR ($ optional) into NUM ; carry set : none, or a wrong character
getnum: pshs    a,b,x
        ldx     PTR
        bsr     skip
        clrd
        std     NUM
        std     NUM+2
        std     NUM+4
        std     NUM+6
        clr     NDIG
        lda     ,x
        cmpa    #'$'
        bne     gn1
        leax    1,x
gn1:    lda     ,x
        beq     gn8
        cmpa    #' '
        beq     gn8
        leax    1,x
        suba    #'0'
        cmpa    #9
        bls     gn3
        adda    #'0'
        ora     #$20
        suba    #'a'
        cmpa    #5
        bhi     gn9
        adda    #10
gn3:    ldb     #4
gn4:    lsl     NUM+7
        rol     NUM+6
        rol     NUM+5
        rol     NUM+4
        rol     NUM+3
        rol     NUM+2
        rol     NUM+1
        rol     NUM
        decb
        bne     gn4
        ora     NUM+7
        sta     NUM+7
        inc     NDIG
        bra     gn1
gn8:    stx     PTR
        tst     NDIG
        beq     gn9
        puls    a,b,x
        andcc   #$FE
        rts
gn9:    puls    a,b,x
        orcc    #$01
        rts

; a number that must be there : returns it in Q (the low 32 bits)
need:   bsr     getnum
        lbcs    syntax
        ldq     NUM+4
        rts

; an optional number : Z set and nothing read at the end of the line
atend:  pshs    x
        ldx     PTR
        lbsr    skip
        stx     PTR
        tst     ,x
        puls    x
        rts

pnib:   cmpa    #10
        blo     pn1
        adda    #7
pn1:    adda    #'0'
        lbra    putc

phex2:  pshs    a
        lsra
        lsra
        lsra
        lsra
        bsr     pnib
        puls    a
        pshs    a
        anda    #$0F
        bsr     pnib
        puls    a
        rts

; B bytes at X, in hexadecimal
phexn:  lda     ,x+
        bsr     phex2
        decb
        bne     phexn
        rts

space:  pshs    a
        lda     #' '
        lbsr    putc
        puls    a
        rts

; decrements LEN ; Z set when it was 0 (nothing left)
count:  ldy     LEN
        beq     ct1
        leay    -1,y
        sty     LEN
        andcc   #$FB
ct1:    rts

; ---------------------------------------------------------------- commands
c_help: ldx     #msg_help
        lbra    puts

c_d:    bsr     need
        stq     ADR
        ldq     #256
        stq     LEN
        bsr     atend
        beq     dd1
        bsr     need
        stq     LEN
dd1:     ldy     LEN
        beq     dd9
        ldx     #ADR
        ldb     #4
        bsr     phexn
        lda     #':'
        lbsr    putc
        ldx     ADR
        ldu     #ROW
        clrb
dd2:     pshs    b               ; up to 16 bytes, each read once
        lbsr    count
        puls    b
        beq     dd3
        lda     ,x+
        sta     ,u+
        incb
        bsr     space
        lbsr    phex2
        cmpb    #16
        bne     dd2
dd3:     stx     ADR
        bsr     space
        bsr     space
        ldu     #ROW
dd4:     lda     ,u+
        cmpa    #' '
        blo     dd5
        cmpa    #126
        bls     dd6
dd5:     lda     #'.'
dd6:     lbsr    putc
        decb
        bne     dd4
        lbsr    crlf
        lbsr    ctrlc           ; Ctrl-C stops ; the other keys typed ahead are kept
        bne     dd1
dd9:     rts

c_read: lbsr    need
        tfr     q,x
        lda     WIDTH
        cmpa    #1
        bne     r2
        lda     ,x
        sta     NUM+7
        bra     r9
r2:     cmpa    #2
        bne     r4
        ldd     ,x
        std     NUM+6
        bra     r9
r4:     cmpa    #4
        bne     r8
        ldq     ,x
        stq     NUM+4
        bra     r9
r8:     ldo     ,x
        sto     NUM
r9:     ldb     WIDTH
        clra
        ldx     #NUM+8
        negd
        leax    d,x
        ldb     WIDTH
        lbsr    phexn
        lbra    crlf

c_write:
        lbsr    need
        stq     ADR
        lbsr    getnum
        lbcs    syntax
        ldx     ADR
        lda     WIDTH
        cmpa    #1
        bne     w2
        lda     NUM+7
        sta     ,x
        rts
w2:     cmpa    #2
        bne     w4
        ldd     NUM+6
        std     ,x
        rts
w4:     cmpa    #4
        bne     w8
        ldq     NUM+4
        stq     ,x
        rts
w8:     ldo     NUM
        sto     ,x
        rts

c_fill: lbsr    need
        stq     ADR
        lbsr    need
        stq     LEN
        lbsr    need
        ldx     ADR
        lda     NUM+7
f1:     lbsr    count
        beq     f9
        sta     ,x+
        bra     f1
f9:     rts

c_copy: lbsr    need
        stq     ADR
        lbsr    need
        stq     ADR2
        lbsr    need
        stq     LEN
        ldx     ADR
        ldu     ADR2
cp1:    lbsr    count
        beq     cp9
        lda     ,x+
        sta     ,u+
        bra     cp1
cp9:    rts

c_cmp:  lbsr    need
        stq     ADR
        lbsr    need
        stq     ADR2
        lbsr    need
        stq     LEN
        clr     NDIG            ; differences shown
cm1:    lbsr    count
        beq     cm9
        ldx     ADR
        ldu     ADR2
        lda     ,x+
        ldb     ,u+
        stx     ADR
        stu     ADR2
        cmpr    b,a
        beq     cm1
        pshs    a,b
        leax    -1,x
        leau    -1,u
        stx     NUM
        stu     NUM+4
        ldx     #NUM
        ldb     #4
        lbsr    phexn
        lbsr    space
        lda     ,s
        lbsr    phex2
        lbsr    space
        ldx     #NUM+4
        ldb     #4
        lbsr    phexn
        lbsr    space
        lda     1,s
        lbsr    phex2
        lbsr    crlf
        leas    2,s
        inc     NDIG
        lda     NDIG
        cmpa    #8
        bne     cm1
cm9:    ldx     #msg_same
        tst     NDIG
        lbeq    puts
        rts

c_crc:  lbsr    need
        stq     ADR
        lbsr    need
        stq     LEN
        lbsr    crc_init
        ldx     ADR
        ldy     LEN
        lbsr    crc_add
        lbsr    crc_end
        ldx     #CRC
        ldb     #4
        lbsr    phexn
        lbra    crlf

; the next word of the line is the string at U : Z set, and the line goes on after it
word:   pshs    a,x
        ldx     PTR
        lbsr    skip
wd1:    lda     ,u+
        beq     wd2
        cmpa    ,x+
        beq     wd1
        bra     wd9
wd2:    lda     ,x
        beq     wd3
        cmpa    #' '
        bne     wd9
wd3:    stx     PTR
        orcc    #$04
        puls    a,x
        rts
wd9:    andcc   #$FB
        puls    a,x
        rts

c_bac:  ldx     #msg_bac
        lbsr    puts
        lda     BAC
        lbsr    phex2
        lbsr    space
        lda     BAC+1
        lbsr    phex2
        lbsr    space
        lda     BAC+29
        lbsr    phex2
        lbsr    space
        lda     BAC+30
        lbsr    phex2
        lbsr    space
        lda     BAC+31
        lbsr    phex2
        lbsr    crlf
        ; the same in words : "2 x 63F09 at 100 MHz, dedicated FPU".  The information register (base + 29 : number of
        ; CPUs, bit 3 = shared FPU) does not exist in a SoC of one CPU, where it reads 0 ; every core has an FPU.
        ldb     BAC+29
        lsrb
        lsrb
        lsrb
        lsrb
        bne     cb1
        ldb     #1
cb1:    tfr     b,a
        lbsr    pdec
        ldx     #msg_cpus
        lbsr    puts
        lda     BAC+31
        lbsr    pdec
        ldx     #msg_mhz
        lbsr    puts
        ldx     #msg_fpud
        lda     BAC+29
        anda    #$08
        beq     cb2
        ldx     #msg_fpus
cb2:    lbsr    puts
        lbra    crlf

; A in decimal (0 to 199)
pdec:   pshs    a,b
        tfr     a,b
        cmpb    #100
        blo     pd1
        lda     #'1
        lbsr    putc
        subb    #100
        lda     #'0-1
pd0:    inca
        subb    #10
        bcc     pd0
        lbsr    putc
        bra     pd3
pd1:    lda     #'0-1
pd2:    inca
        subb    #10
        bcc     pd2
        cmpa    #'0
        beq     pd3
        lbsr    putc
pd3:    addb    #10+'0
        tfr     b,a
        lbsr    putc
        puls    a,b,pc

c_go:   lbsr    atend
        beq     go1
        lbsr    need
        stq     GOADR
go1:    ldx     GOADR
        lbeq    syntax
        ldy     GSP
        pshs    y
        sts     GSP
        jsr     ,x              ; a program that returns comes back to the prompt
        puls    y
        sty     GSP
        rts

c_reset:
        ldq     #$00000100
        stq     WDG
        lda     #$01
        sta     WDG+4
rs9:    lda     WDG+4           ; not a branch to itself, which stops the simulator
        bra     rs9

; ---------------------------------------------------------------- tables and messages
defaults:
        .long   u0,u1,u2,u3,u4,u5,u6,u7,u8,u9,u10,u11,u12,u13,u14,u15,u16,u17,u18,u19,u20,u21,u22,h_acia0
        .long   u24,u25,u26,u27,u28,u29,u30

.macro  command name, routine, width
        .long   \name
        .long   \routine
        .byte   \width
.endm
commands:
        command n_help, c_help, 0
        command n_qm, c_help, 0
        command n_d, c_d, 0
        command n_rb, c_read, 1
        command n_rw, c_read, 2
        command n_rl, c_read, 4
        command n_rq, c_read, 8
        command n_wb, c_write, 1
        command n_ww, c_write, 2
        command n_wl, c_write, 4
        command n_wq, c_write, 8
        command n_f, c_fill, 0
        command n_c, c_copy, 0
        command n_cmp, c_cmp, 0
        command n_crc, c_crc, 0
        command n_bac, c_bac, 0
        command n_g, c_go, 0
        command n_win, c_win, 0
        command n_nor, c_nor, 0
        command n_rx, c_rx, 0
        command n_link, c_link, 0
        command n_show, c_show, 0
        command n_set, c_set, 0
        command n_params, c_params, 0
        command n_boot, c_boot, 0
        command n_cont, c_cont, 0
        command n_continue, c_cont, 0
        command n_ls, c_ls, 0
        command n_cp, c_cp, 0
        command n_spd, c_spd, 0
        command n_reset, c_reset, 0
        .long   0

n_boot:  .asciz "boot"
n_cont:  .asciz "cont"
n_continue: .asciz "continue"
n_show:  .asciz "show"
n_set:   .asciz "set"
n_params: .asciz "params"
n_help:  .asciz "help"
n_qm:    .asciz "?"
n_d:     .asciz "d"
n_rb:    .asciz "rb"
n_rw:    .asciz "rw"
n_rl:    .asciz "rl"
n_rq:    .asciz "rq"
n_wb:    .asciz "wb"
n_ww:    .asciz "ww"
n_wl:    .asciz "wl"
n_wq:    .asciz "wq"
n_f:     .asciz "f"
n_c:     .asciz "c"
n_cmp:   .asciz "cmp"
n_crc:   .asciz "crc"
n_bac:   .asciz "bac"
n_g:     .asciz "g"
n_reset: .asciz "reset"
n_win:   .asciz "win"
n_nor:   .asciz "nor"
n_rx:    .asciz "rx"
n_link:  .asciz "link"
n_ls:    .asciz "ls"

.if VERSION > 9
        .error  "the banner writes one digit of VERSION"
        .endif
msg_banner:  .ascii "\r\n63F09 monitor, version "
             .byte  '0' + VERSION
             .asciz "\r\n"
msg_wait:    .asciz "Press a key to stay in the monitor (2 s)...\r\n"
msg_booting: .asciz "Booting console "
msg_bootarg: .asciz "boot [A|B]\r\n"
msg_nocons:  .asciz "No SRM console: monitor.\r\n"
msg_stay:    .asciz "Monitor.\r\n"
msg_prompt:  .asciz "63F09> "
msg_called:  .asciz "\r\nMonitor: console "
msg_cont:    .asciz " waits (cont)\r\n"
msg_nowait:  .asciz "no console waits\r\n"
msg_waits:   .asciz "a console waits: cont, or reset\r\n"
msg_unknown: .asciz "unknown command: "
msg_syntax:  .asciz "syntax error or missing argument (help)\r\n"
msg_same:    .asciz "identical\r\n"
msg_bac:     .asciz "BAC config core info N MHz: "
msg_cpus:    .asciz " x 63F09 at "
msg_mhz:     .asciz " MHz, "
msg_fpud:    .asciz "dedicated FPU"
msg_fpus:    .asciz "shared FPU"
msg_irq:     .asciz "\r\nunexpected interrupt, vector "
msg_irqn:    .asciz " (0-23 EIRQ, 24 TRAP, 25-30 SWI3 SWI2 FIRQ IRQ SWI NMI)"
msg_illegal: .asciz ": illegal instruction\r\n"
msg_divzero: .asciz ": division by zero\r\n"
msg_pagefault: .asciz ": page fault\r\n"
msg_priv:    .asciz ": privilege violation\r\n"
msg_masked:  .asciz "\r\nEIRQ masked, ACIA0 polled until reset\r\n"
msg_help:    .ascii "d adr [n]           dump (Ctrl-C stops)\r\nrb|rw|rl|rq adr     one access of 1, 2, 4 or 8 bytes\r\n"
             .ascii "wb|ww|wl|wq adr v   write\r\nf adr n byte        fill\r\nc src dst n         copy (no overlap)\r\n"
             .ascii "cmp src dst n       compare\r\ncrc adr n           CRC-32\r\nbac                 cores\r\ng [adr]             go\r\n"
             .ascii "win [n base mask attr]  AMC windows\r\nls                  load S-records\r\nrx adr              XMODEM into memory\r\n"
             .ascii "nor info|check      chips and consoles\r\nnor erase adr n     erase sectors\r\nnor prog adr src n  program from RAM\r\n"
             .asciz "nor flash           write the inactive console (XMODEM)\r\nlink [on|off]       companion link (DDR4)\r\nboot [A|B]          start a console\r\ncont                back to the console that called the monitor\r\nshow                settings\r\nset baud n          (at the next start)\r\nset flow rtscts|none\r\nset mac soc|cp addr\r\nset video WxH|auto\r\nset font 1|2|auto   size of the characters of the consoles\r\nparams erase|copy   parameters of the consoles (MRAM)\r\ncp info|link|rb..wq|d|f|crc|memtest|ls|rx|reset   the companion, through the ACIA1\r\nspd                 DDR4 modules (TWI)\r\nreset\r\n"

        .include "nor.s"
        .include "xfer.s"
        .include "settings.s"
        .include "cp.s"
        .include "spd.s"

        .section .vectors,"a"
        .irp    n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30
        .fdb    %lo16(v\n)
        .endr
        .fdb    %lo16(_start)
