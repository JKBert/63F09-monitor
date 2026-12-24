; xfer.s : loading from the ACIA0 : XMODEM-CRC and S-records, commands rx and ls.
; Copyright (C) 2026 Dr. BERTRAND Joel, Claude

SOH     = 1
STX     = 2
EOT     = 4
ACK     = 6
NAK     = 21
CAN     = 24

; a character within about 1 s ; carry set : none
getct:  pshs    x
        pshs    w
        pshs    d
        ldb     BAC+31
        clra
        tfr     d,w
        puls    d
gt0:    ldx     #WAITLOOPS/2
gt1:    lbsr    kbhit
        bne     gt5
        leax    -1,x
        bne     gt1
        decw
        bne     gt0
        puls    w
        puls    x
        orcc    #$01
        rts
gt5:    lbsr    getc
        puls    w
        puls    x
        andcc   #$FE
        rts

; D = CRC-16 (XMODEM) of D and the byte E
crc16:  eorr    a,e             ; x = high ^ byte
        tfr     e,a
        lsra
        lsra
        lsra
        lsra
        eorr    a,e             ; x ^= x >> 4
        tfr     e,a             ; high = low ^ (x << 4) ^ (x >> 3)
        lsla
        lsla
        lsla
        lsla
        eorr    b,a
        tfr     e,b
        lsrb
        lsrb
        lsrb
        eorr    b,a
        tfr     e,b             ; low = (x << 5) ^ x
        lslb
        lslb
        lslb
        lslb
        lslb
        eorr    e,b
        rts

; receives a file ; each block is given to the routine X (D = length, data in XBUF) before it is acknowledged.
; Carry set : abandoned.
xrecv:  stx     XSINK
        lda     #1
        sta     XBLK
        clr     XERR
        ldb     #60             ; 'C' every second until the sender starts
xr0:    lda     #'C'
        lbsr    putc
        lbsr    getct
        bcc     xr2
        decb
        bne     xr0
        bra     xr_abort
xr1:    ldb     #10
xr1a:   bsr     getct
        bcc     xr2
        decb
        bne     xr1a
        bra     xr_abort
xr2:    cmpa    #SOH
        beq     xr_128
        cmpa    #STX
        beq     xr_1k
        cmpa    #EOT
        beq     xr_end
        cmpa    #CAN
        beq     xr_fail
        cmpa    #3              ; Ctrl-C typed
        beq     xr_abort
        bra     xr_bad
xr_128: ldd     #128
        bra     xr3
xr_1k:  ldd     #1024
xr3:    std     XLEN
        lbsr    getct
        bcs     xr_bad
        sta     XNUM
        lbsr    getct
        bcs     xr_bad
        sta     XNOT
        ldy     #XBUF
        ldu     #0              ; the CRC
        stu     XCRC
        ldw     XLEN
xr4:    lbsr    getct
        bcs     xr_bad
        sta     ,y+
        pshs    w               ; crc16 uses E, the high byte of the counter
        tfr     a,e
        ldd     XCRC+2
        bsr     crc16
        std     XCRC+2
        puls    w
        decw
        bne     xr4
        lbsr    getct
        bcs     xr_bad
        cmpa    XCRC+2
        bne     xr_bad1
        lbsr    getct
        bcs     xr_bad
        cmpa    XCRC+3
        bne     xr_bad
        lda     XNUM
        coma
        cmpa    XNOT
        bne     xr_bad
        lda     XNUM
        cmpa    XBLK
        beq     xr5
        inca
        cmpa    XBLK            ; the previous block again : acknowledged, not used twice
        bne     xr_abort
        bra     xr6
xr5:    ldd     XLEN
        jsr     [XSINK]
        bcs     xr_abort
        inc     XBLK
        clr     XERR
xr6:    lda     #ACK
        lbsr    putc
        bra     xr1
xr_bad1:
        lbsr    getct
xr_bad: lbsr    getct           ; wait for silence, then ask again
        bcc     xr_bad
        inc     XERR
        lda     XERR
        cmpa    #10
        beq     xr_abort
        lda     #NAK
        lbsr    putc
        bra     xr1
xr_end: lda     #ACK
        lbsr    putc
        andcc   #$FE
        rts
xr_abort:
        lda     #CAN
        lbsr    putc
        lbsr    putc
        lbsr    putc
xr9:    lbsr    getct           ; what the sender still sends is thrown away
        bcc     xr9
xr_fail:
        orcc    #$01
        rts

; rx adr : into the RAM
c_rx:   lbsr    need
        stq     ADR
        stq     ADR2
        ldx     #msg_send
        lbsr    puts
        ldx     #ram_sink
        lbsr    xrecv
        ldx     #msg_xfail
        lbcs    puts
        ldx     ADR2
        ldu     ADR
        subr    u,x
        stx     NUM
        ldx     #NUM
        ldb     #4
        lbsr    phexn
        ldx     #msg_bytes
        lbra    puts
ram_sink:
        tfr     d,w
        ldx     #XBUF
        ldy     ADR2
        tfm     x+,y+
        sty     ADR2
        andcc   #$FE
        rts

; a hexadecimal digit from the line into A ; carry set : not one
hexin:  lbsr    getc
        cmpa    #3
        beq     ls_stop
        suba    #'0'
        cmpa    #9
        bls     hi8
        adda    #'0'
        ora     #$20
        suba    #'a'
        cmpa    #5
        bhi     hi9
        adda    #10
hi8:    andcc   #$FE
        rts
hi9:    orcc    #$01
        rts
; a byte into A, added to SSUM ; carry set : not hexadecimal
hexbyte:
        bsr     hexin
        bcs     hb9
        lsla
        lsla
        lsla
        lsla
        pshs    a
        bsr     hexin
        bcs     hb8
        ora     ,s+
        pshs    a
        adda    SSUM
        sta     SSUM
        puls    a
        andcc   #$FE
        rts
hb8:    leas    1,s
        orcc    #$01
hb9:    rts
ls_stop:
        lbra    restart

; ls : S-records into the memory ; the entry address becomes the default of g
c_ls:   clr     LSCP
ls_go:  ldx     #msg_lsend
        lbsr    puts
        ldu     #0
        stu     LEN             ; bytes
        clr     FERR            ; bad records
ls1:    lbsr    getc
        cmpa    #3
        lbeq    restart
        cmpa    #'S'
        bne     ls1
        ldx     LEN             ; the count before this record
        stx     ADR2
        lbsr    getc
        suba    #'0'
        cmpa    #9
        bhi     ls_bad
        sta     STYPE
        clr     SSUM
        bsr     hexbyte
        bcs     ls_bad
        sta     SCNT
        ldx     #alen
        ldb     STYPE
        abx
        ldb     ,x
        stb     SALEN
        clr     ADR
        clr     ADR+1
        clr     ADR+2
        clr     ADR+3
        ldx     #ADR+4
        clra
        negd
        leax    d,x             ; the address is right-aligned in ADR
ls2:    lbsr    hexbyte
        bcs     ls_bad
        sta     ,x+
        dec     SCNT
        dec     SALEN
        bne     ls2
        ldx     #CPBUF+9
        stx     LSPTR
ls3:    lda     SCNT            ; data, then the checksum
        cmpa    #1
        bls     ls4
        lbsr    hexbyte
        bcs     ls_bad
        dec     SCNT
        ldb     STYPE
        cmpb    #1
        blo     ls3
        cmpb    #3
        bhi     ls3
        tst     LSCP
        beq     ls3m
        ldx     LSPTR
        sta     ,x+
        stx     LSPTR
        bra     ls3c
ls3m:   ldx     ADR
        sta     ,x+
        stx     ADR
ls3c:   ldx     LEN
        leax    1,x
        stx     LEN
        bra     ls3
ls4:    lbsr    hexbyte
        bcs     ls_bad
        lda     SSUM
        cmpa    #$FF
        bne     ls_bad
        tst     LSCP
        beq     ls4m
        lda     STYPE
        cmpa    #3
        bhi     ls4m
        cmpa    #1
        blo     ls4m
        lbsr    cp_record
ls4m:   lda     STYPE
        cmpa    #7
        blo     ls1
        ldx     ADR
        stx     GOADR
        ldx     #LEN
        ldb     #4
        lbsr    phexn
        ldx     #msg_bytes
        lbsr    puts
        ldx     #msg_entry
        lbsr    puts
        ldx     #GOADR
        ldb     #4
        lbsr    phexn
        ldx     #msg_errors
        lbsr    puts
        lda     FERR
        lbsr    phex2
        lbra    crlf
ls_bad: ldx     ADR2            ; a refused record does not count
        stx     LEN
        inc     FERR
        bra     ls1

alen:   .byte   2,2,3,4,2,2,3,4,3,2
msg_bytes:  .asciz " bytes"
msg_lsend:  .asciz "send the S-records (Ctrl-C stops)\r\n"
msg_entry:  .asciz ", entry "
msg_errors: .asciz ", bad records "
