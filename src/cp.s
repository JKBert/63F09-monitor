; cp.s : the companion through its debug master 63F99, on the ACIA1 (SPEC_MONITEUR.md, section 10).  It answers before the
; link and before the calibration of the DDR4.  Reference of the frames : tools/cp_proto.py of the companion.
;
;   Copyright (C) 2026 Dr. BERTRAND Joël, Claude
;
; cp info | link | rb|rw|rl|rq adr | wb|ww|wl|wq adr v | d adr [n] | f adr n pattern | crc adr n | memtest adr n | ls | rx adr | reset [mask]
; adr : 36 bits of the space of the companion (DDR4, registers).  Polled, no interrupt.  Ctrl-C ends a wait.

ACIA1     = $FFFEE004
ACIA1X    = $FFFEE010           ; the FIFO registers
CPADR     = $FFFCF300           ; 8 bytes : the address, big-endian (the frame takes the 5 low ones)
CPDAT     = $FFFCF308           ; 8 : arguments read before the frame is built
CPLEN     = $FFFCF310           ; 4 : bytes left to do
CPRN      = $FFFCF314           ; 2 : length of the data of the response
CPCMD     = $FFFCF316           ; 1
CPWAIT    = $FFFCF317           ; 1 : the first byte of the response may be long to come (FILL, CRC, MEMTEST)
LSCP      = $FFFCF318           ; 1 : the S-records go to the companion
LSPTR     = $FFFCF31A           ; 4 : where the next byte of the record goes in CPBUF
CPSRC     = $FFFCF320           ; 4 : cp rx, next byte of the XMODEM block
CPCHK     = $FFFCF324           ; 2 : cp rx, length of the current request
CPBUF     = $FFFCF800           ; 9 + 256 + 2 ; the stack is above, far enough
CPMAX     = 256                 ; MAXLEN of the 63F99

OP_INFO   = 0
OP_RD     = 1
OP_WR     = 2
OP_FILL   = 3
OP_CRC    = 4
OP_MEM    = 5
OP_RESET  = 6
OP_LINK   = 7

; ---------------------------------------------------------------- the ACIA1
; to the companion side, 1.5 Mbaud, FIFOs, RTS/CTS
cp_open:
        lda     AMC+$21
        anda    #$FB            ; LINK_CTRL bit 2 = 0
        sta     AMC+$21
        lda     #$03
        sta     ACIA1
        clrd
        std     ACIA1+2
        lda     #$15
        sta     ACIA1
        lda     #$19            ; FEN, both FIFOs emptied
        sta     ACIA1X
        lda     #$03            ; FEN, AFE
        sta     ACIA1X
        rts

; sends A ; carry set : CTS never came
cp_putc:
        pshs    x
        ldx     #$00040000
pt1:    ldb     ACIA1
        bitb    #$02
        bne     pt2
        leax    -1,x
        bne     pt1
        orcc    #$01
        puls    x
        rts
pt2:    sta     ACIA1+1
        andcc   #$FE
        puls    x
        rts

; a byte into A ; carry set : none in time (with CPWAIT, none until Ctrl-C)
cp_getc:
        pshs    b,x
        pshs    w
        ldb     BAC+31          ; MHz : about 1 s
        clra
        tfr     d,w
gc10:   ldx     #WAITLOOPS/2
gc11:   lda     ACIA1
        bita    #$01
        bne     gc13
        leax    -1,x
        bne     gc11
        lbsr    ctrlc
        beq     gc12
        tst     CPWAIT
        bne     gc10
        decw
        bne     gc10
gc12:   puls    w
        orcc    #$01
        puls    b,x
        rts
gc13:   lda     ACIA1+1
        puls    w
        andcc   #$FE
        puls    b,x
        rts

; ---------------------------------------------------------------- one request and its response
; CRC of W bytes at Y, in D
cp_crc: ldd     #$FFFF
cr1:    pshs    w
        lde     ,y+
        lbsr    crc16
        puls    w
        decw
        bne     cr1
        rts

; A : the command byte, W : length of the data, already at CPBUF+9 ; the address is CPADR.
; Out : carry clear, data at CPBUF+4, CPRN bytes.  Carry set : A = 0 nothing answers, 1-5 the status of the master,
; $FF a wrong frame.  Nothing is printed.
cp_xact:
        sta     CPCMD
        clr     CPWAIT
        anda    #$0F
        cmpa    #OP_FILL
        blo     cx0
        cmpa    #OP_MEM
        bhi     cx0
        inc     CPWAIT
cx0:    pshs    x,y,w
        lbsr    cp_open
        lda     #$A5
        sta     CPBUF
        lda     CPCMD
        sta     CPBUF+1
        stw     CPBUF+2
        ldx     #CPADR+3
        ldy     #CPBUF+4
        ldb     #5
cx1:    lda     ,x+
        sta     ,y+
        decb
        bne     cx1
        addw    #9
        ldy     #CPBUF
        pshs    w
        bsr     cp_crc
        puls    w
        std     ,y              ; Y is just after the data
        addw    #2
        ldy     #CPBUF
cx2:    lda     ,y+
        bsr     cp_putc
        bcs     cx_none
        decw
        bne     cx2
cx3:    lbsr    cp_getc         ; the response : $5A STATUS LEN data CRC
        bcs     cx_none
        cmpa    #$5A
        beq     cx4
        cmpa    #$B4            ; 63F50 : the first character after a silence may be taken one bit early ($5A read $B4,
        bne     cx3             ; 1 time in 4 at divisor 0) ; the CRC below checks the frame with the $5A that was sent
        lda     #$5A
cx4:    clr     CPWAIT
        ldy     #CPBUF
        sta     ,y+
        ldw     #3
        bsr     cp_recv
        bcs     cx_bad
        ldw     CPBUF+2
        cmpw    #CPMAX
        bhi     cx_bad
        stw     CPRN
        addw    #2
        bsr     cp_recv
        bcs     cx_bad
        ldy     #CPBUF
        ldw     CPRN
        addw    #4
        lbsr    cp_crc
        cmpd    ,y
        bne     cx_bad
        lda     CPBUF+1
        bne     cx_err
        andcc   #$FE
        puls    x,y,w
        rts
cx_none:
        clra
        bra     cx_err
cx_bad: lda     #$FF
cx_err: orcc    #$01
        puls    x,y,w
        rts

; W bytes of the response at Y
cp_recv:
        lbsr    cp_getc
        bcs     rv9
        sta     ,y+
        decw
        bne     cp_recv
        andcc   #$FE
rv9:    rts

; prints why cp_xact failed (A)
cp_why: tsta
        bne     wy1
        ldx     #msg_cpnone
        lbra    puts
wy1:    cmpa    #$FF
        bne     wy2
        ldx     #msg_cpbad
        lbra    puts
wy2:    ldx     #msg_cpst
        lbsr    puts
        lbsr    phex2
        lbra    crlf

; as cp_xact, the message and back to the prompt when it fails
cp_do:  lbsr    cp_xact
        bcc     cd9
        bsr     cp_why
        lbra    restart
cd9:    rts

; CPADR = CPADR + D
cp_next:
        addd    CPADR+6
        std     CPADR+6
        ldd     CPADR+4
        adcb    #0
        adca    #0
        std     CPADR+4
        ldd     CPADR+2
        adcb    #0
        adca    #0
        std     CPADR+2
        rts

; reads the address of the command into CPADR
cp_adr: lbsr    getnum
        lbcs    syntax
        ldo     NUM
        sto     CPADR
        rts

; 2^(bits 5-4 of the width of the command) : the command byte from the operation in A and WIDTH
cp_cmd: ldb     WIDTH
        cmpb    #2
        blo     cc19
        ora     #$10
        cmpb    #4
        blo     cc19
        eora    #$30            ; 4 : $20
        cmpb    #8
        blo     cc19
        ora     #$10            ; 8 : $30
cc19:   rts

; ---------------------------------------------------------------- the commands
c_cp:   ldy     #cp_cmds
cc20:   ldu     ,y
        lbeq    syntax
        lbsr    word
        beq     cc21
        leay    9,y
        bra     cc20
cc21:   lda     8,y
        sta     WIDTH
        jmp     [4,y]

cp_info:
        clrd
        std     CPADR+2
        std     CPADR+4
        std     CPADR+6
        ldw     #0
        lda     #OP_INFO
        lbsr    cp_xact
        bcc     in1
        bsr     cp_why
        lbra    c_link          ; the link, seen from the SoC, all the same
in1:    ldx     #msg_cpinfo     ; "63CP" version, MAXLEN, STATUS_IN
        lbsr    puts
        ldx     #CPBUF+8
        ldb     #2
        lbsr    phexn
        ldx     #msg_cpmax
        lbsr    puts
        ldx     #CPBUF+10
        ldb     #2
        lbsr    phexn
        ldx     #msg_cpstat
        lbsr    puts
        ldx     #CPBUF+12
        ldb     #4
        lbsr    phexn
        lbsr    crlf
        lbra    c_link

; cp link : the lanes of the link as the companion sees them, and as the SoC reports them to it (byte b5 of its control
; frames), then the link seen from the SoC.  Data : flags (0 frame of the SoC seen, 1 trained, 2 failed, 3 clock, 4 RST_n
; high, 5 up), lanes of D_in locked in the SoC (bits 0-3), lanes locked in the companion (0 A, 1-4 D_out), 0.
cp_lstat:
        clrd
        std     CPADR+2
        std     CPADR+4
        std     CPADR+6
        ldw     #0
        lda     #OP_LINK
        lbsr    cp_xact
        bcc     lq1
        lbsr    cp_why
        lbra    c_link
lq1:    ldx     #msg_clflags
        lbsr    puts
        lda     CPBUF+4
        lbsr    phex2
        ldx     #msg_clsoc
        lbsr    puts
        lda     CPBUF+5
        lbsr    phex2
        ldx     #msg_clown
        lbsr    puts
        lda     CPBUF+6
        lbsr    phex2
        lbsr    crlf
        lda     CPBUF+4
        bita    #$10
        bne     lq2
        ldx     #msg_clrst
        lbsr    puts
        lbra    c_link
lq2:    bita    #$08
        bne     lq3
        ldx     #msg_clnoclk
        lbsr    puts
        lbra    c_link
; SoC to companion
lq3:    ldx     #msg_clout
        lbsr    puts
        ldb     CPBUF+6
        comb
        andb    #$1F            ; the lanes that failed
        bne     lq4
        ldx     #msg_clall
        lbsr    puts
        bra     lq6
lq4:    ldx     #msg_clfail
        lbsr    puts
        bitb    #$01
        beq     lq5
        ldx     #msg_cla
        lbsr    puts
lq5:    lsrb
        ldx     #msg_cldout
        lbsr    cl_lanes
        lbsr    crlf
; companion to SoC
lq6:    ldx     #msg_clin
        lbsr    puts
        lda     CPBUF+4
        bita    #$01
        bne     lq7
        ldx     #msg_clnofr
        bra     lq9
lq7:    ldb     CPBUF+5
        andb    #$0F
        bne     lq8
        ldx     #msg_clnone
        bra     lq9
lq8:    ldx     #msg_clall
        eorb    #$0F            ; the lanes that failed
        beq     lq9
        ldx     #msg_clfail
        lbsr    puts
        ldx     #msg_cldin
        bsr     cl_lanes
        lbsr    crlf
        lbra    c_link
lq9:    lbsr    puts
        lbra    c_link

; prints X followed by n for every bit n (0-3) set in B
cl_lanes:
        lda     #'0'
cl1:    lsrb
        bcc     cl2
        pshs    x
        lbsr    puts
        lbsr    putc
        puls    x
cl2:    inca
        cmpa    #'4'
        bne     cl1
        rts

cp_read:
        bsr     cp_adr
        ldb     WIDTH
        clra
        std     CPBUF+9         ; the number of bytes
        ldw     #2
        lda     #OP_RD
        bsr     cp_cmd
        lbsr    cp_do
        ldx     #CPBUF+4
        ldb     WIDTH
        lbsr    phexn
        lbra    crlf

cp_write:
        lbsr    cp_adr
        lbsr    getnum
        lbcs    syntax
        ldb     WIDTH           ; the low bytes of NUM, in the order of the addresses (big-endian)
        clra
        tfr     d,w
        ldx     #NUM+8
        negd
        leax    d,x
        ldy     #CPBUF+9
        tfm     x+,y+
        ldb     WIDTH
        clra
        tfr     d,w
        lda     #OP_WR
        bsr     cp_cmd
        lbra    cp_do

; cp d adr [n]
cp_dump:
        lbsr    cp_adr
        ldq     #256
        stq     CPLEN
        lbsr    atend
        beq     du1
        lbsr    need
        stq     CPLEN
du1:    ldd     CPLEN
        bne     du2
        ldd     CPLEN+2
        lbeq    du9
        cmpd    #16
        bls     du3
du2:    ldd     #16
du3:    std     CPBUF+9
        ldw     #2
        lda     #OP_RD
        lbsr    cp_do
        lda     CPADR+3         ; 36 bits : 9 digits
        lbsr    pnib
        ldx     #CPADR+4
        ldb     #4
        lbsr    phexn
        lda     #':'
        lbsr    putc
        ldx     #CPBUF+4
        ldb     CPRN+1
du4:    lbsr    space
        lda     ,x+
        lbsr    phex2
        decb
        bne     du4
        lbsr    space
        lbsr    space
        ldx     #CPBUF+4
        ldb     CPRN+1
du5:    lda     ,x+
        cmpa    #' '
        blo     du6
        cmpa    #126
        bls     du7
du6:    lda     #'.'
du7:    lbsr    putc
        decb
        bne     du5
        lbsr    crlf
        ldd     CPRN
        lbsr    cp_next
        ldd     CPLEN+2
        subd    CPRN
        std     CPLEN+2
        ldd     CPLEN
        sbcb    #0
        sbca    #0
        std     CPLEN
        lbsr    ctrlc
        bne     du1
du9:    rts

; cp f adr n pattern : the number of digits of the pattern gives the width
cp_fill:
        lbsr    cp_adr
        lbsr    need
        stq     CPBUF+9
        lbsr    getnum
        lbcs    syntax
        lda     #1
        ldb     NDIG
        cmpb    #2
        bls     fi1
        lda     #2
        cmpb    #4
        bls     fi1
        lda     #4
        cmpb    #8
        bls     fi1
        lda     #8
fi1:    sta     WIDTH
        tfr     a,b
        clra
        tfr     d,w
        ldx     #NUM+8
        negd
        leax    d,x
        ldy     #CPBUF+13
        tfm     x+,y+
        ldb     WIDTH
        clra
        addd    #4
        tfr     d,w
        lda     #OP_FILL
        lbsr    cp_cmd
        lbra    cp_do

cp_crc32:
        lbsr    cp_adr
        lbsr    need
        stq     CPBUF+9
        ldw     #4
        lda     #OP_CRC
        lbsr    cp_do
        ldx     #CPBUF+4
        ldb     #4
        lbsr    phexn
        lbra    crlf

cp_memtest:
        lbsr    cp_adr
        lbsr    need
        stq     CPBUF+9
        ldw     #4
        lda     #OP_MEM
        lbsr    cp_cmd          ; by 8 bytes
        lbsr    cp_do
        ldx     #CPBUF+4
        ldb     #4
        lbsr    phexn
        ldx     #msg_cperr
        lbsr    puts
        ldd     CPBUF+4
        bne     me1
        ldd     CPBUF+6
        beq     me2
me1:    ldx     #msg_cpfirst
        lbsr    puts
        ldx     #CPBUF+8
        ldb     #5
        lbsr    phexn
me2:    lbra    crlf

cp_reset:
        lda     #$FF
        sta     CPBUF+9
        lbsr    atend
        beq     rs10
        lbsr    need
        lda     NUM+7
        sta     CPBUF+9
rs10:   ldw     #1
        lda     #OP_RESET
        lbra    cp_do

; ---------------------------------------------------------------- loads into the memory of the companion
; cp rx adr : XMODEM, block by block
cp_rx:  lbsr    cp_adr
        ldo     CPADR
        sto     CPDAT
        ldx     #msg_send
        lbsr    puts
        clr     CPRN
        ldx     #cp_sink
        lbsr    xrecv
        ldx     #msg_xfail
        lbcs    puts
        ldd     CPADR+6         ; what was written
        subd    CPDAT+6
        std     NUM+2
        ldd     CPADR+4
        sbcb    CPDAT+5
        sbca    CPDAT+4
        std     NUM
        ldx     #NUM
        ldb     #4
        lbsr    phexn
        ldx     #msg_bytes
        lbra    puts

; the sink of xrecv : D bytes at XBUF, in requests of CPMAX at most
cp_sink:
        std     CPLEN
        ldx     #XBUF
        stx     CPSRC
sk10:   ldd     CPLEN
        cmpd    #CPMAX
        bls     sk11
        ldd     #CPMAX
sk11:   std     CPCHK
        ldw     CPCHK
        ldx     CPSRC
        ldy     #CPBUF+9
        tfm     x+,y+
        stx     CPSRC
        ldw     CPCHK
        lda     #OP_WR
        lbsr    cp_xact
        bcs     sk19
        ldd     CPCHK
        lbsr    cp_next
        ldd     CPLEN
        subd    CPCHK
        std     CPLEN
        bne     sk10
        andcc   #$FE
sk19:   rts

; cp ls : S-records ; the address of a record is the one in the companion
cp_ls:  lda     #1
        sta     LSCP
        lbra    ls_go

; a record that is good, for the companion : from CPBUF+9 to LSPTR, at the address of the record
cp_record:
        ldd     LSPTR+2
        subd    #CPBUF+9
        beq     rc9
        tfr     d,w
        clrd
        std     CPADR+2
        ldd     ADR
        std     CPADR+4
        ldd     ADR+2
        std     CPADR+6
        lda     #OP_WR
        lbsr    cp_xact
        bcc     rc9
        lbsr    cp_why
        lbra    restart
rc9:    rts

; ---------------------------------------------------------------- tables and messages
.macro  cpcmd name, routine, width
        .long   \name
        .long   \routine
        .byte   \width
.endm
cp_cmds:
        cpcmd   n_info, cp_info, 0
        cpcmd   n_link, cp_lstat, 0
        cpcmd   n_rb, cp_read, 1
        cpcmd   n_rw, cp_read, 2
        cpcmd   n_rl, cp_read, 4
        cpcmd   n_rq, cp_read, 8
        cpcmd   n_wb, cp_write, 1
        cpcmd   n_ww, cp_write, 2
        cpcmd   n_wl, cp_write, 4
        cpcmd   n_wq, cp_write, 8
        cpcmd   n_d, cp_dump, 1
        cpcmd   n_f, cp_fill, 0
        cpcmd   n_crc, cp_crc32, 0
        cpcmd   n_memtest, cp_memtest, 8
        cpcmd   n_ls, cp_ls, 0
        cpcmd   n_rx, cp_rx, 0
        cpcmd   n_reset, cp_reset, 0
        .long   0
n_cp:        .asciz "cp"
n_memtest:   .asciz "memtest"
msg_clflags: .asciz "companion link: flags "
msg_clsoc:   .asciz ", locked in the SoC "
msg_clown:   .asciz ", locked in the companion "
msg_clrst:   .asciz "the link is held in reset (link on)\r\n"
msg_clnoclk: .asciz "SoC to companion: no clock\r\n"
msg_clout:   .asciz "SoC to companion: "
msg_clin:    .asciz "companion to SoC: "
msg_clall:   .asciz "all lanes locked\r\n"
msg_clfail:  .asciz "failed lanes:"
msg_cla:     .asciz " A"
msg_cldout:  .asciz " D_out"
msg_cldin:   .asciz " D_in"
msg_clnofr:  .asciz "unknown, no control frame from the SoC\r\n"
msg_clnone:  .asciz "no lane locked (no clock, or a SoC without this report)\r\n"
msg_cpnone:  .asciz "the companion does not answer\r\n"
msg_cpbad:   .asciz "wrong response of the companion\r\n"
msg_cpst:    .asciz "refused by the companion, status "
msg_cpinfo:  .asciz "debug master version "
msg_cpmax:   .asciz ", MAXLEN "
msg_cpstat:  .asciz ", status "
msg_cperr:   .asciz " words in error"
msg_cpfirst: .asciz ", first at "
