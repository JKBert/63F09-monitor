; spd.s : size of the DDR4 of the companion, read from the SPD EEPROM of each module through the TWI (63F54) of the SoC
; (SoC and companion on the same board : SCL and SDA of the sockets are on the TWI of the SoC).
; Copyright (C) 2026 Dr. BERTRAND Joel, Claude

TWI       = $FFFEB000           ; +0 data, +1 command, +2 status, +4-5 divisor, +6-7 address of the device
SPDDIV    = 1599                ; 62.5 kHz : the timing of START of the standard mode is met
SPDBUF    = $FFFCF750           ; 16 : bytes 0 to 15 of the SPD
SPDDEV    = $FFFCF760           ; 1 : $50 to $57
SPDTOT    = $FFFCF762           ; 2 : total, in units of 32 MB
SPDN      = $FFFCF764           ; 1 : modules found
; TWI commands : bit 0 START (or next byte), 1 read, 2 MACK, 3 STOP, 4 reset

; waits for the command to be done ; carry set : too long, or no acknowledge
tw_wait:
        pshs    a,x
        ldx     #$00100000
tw1:    lda     TWI+2
        bita    #$02            ; busy
        beq     tw2
        leax    -1,x
        bne     tw1
        bra     tw3
tw2:    bita    #$04            ; ACK error
        bne     tw3
        andcc   #$FE
        puls    a,x,pc
tw3:    orcc    #$01
        puls    a,x,pc

; A : the byte received ; carry set : none
tw_get: pshs    x
        ldx     #$00100000
tg1:    lda     TWI+2
        bmi     tg2
        bita    #$04
        bne     tg3
        leax    -1,x
        bne     tg1
tg3:    orcc    #$01
        puls    x,pc
tg2:    lda     TWI
        andcc   #$FE
        puls    x,pc

; A : device ; resets the controller and selects the device
tw_dev: pshs    a,b
        ldb     #$10
        stb     TWI+1
        ldd     #SPDDIV
        std     TWI+4
        puls    a,b
        clr     TWI+6
        sta     TWI+7
        rts

; bytes 0 to 15 of the EEPROM at SPDDEV into SPDBUF ; carry set : nobody there
spd_read:
        lda     SPDDEV
        bsr     tw_dev
        clr     TWI             ; word address 0
        lda     #$01
        sta     TWI+1
        bsr     tw_wait
        bcs     sr9
        ldx     #SPDBUF
        ldb     #15
sr1:    lda     #$07            ; read, MACK : another byte follows
        sta     TWI+1
        bsr     tw_get
        bcs     sr9
        sta     ,x+
        decb
        bne     sr1
        lda     #$0B            ; the last one : no MACK, STOP
        sta     TWI+1
        bsr     tw_get
        bcs     sr9
        sta     ,x
        andcc   #$FE
sr9:    rts

; command spd
c_spd:  clrd
        std     SPDTOT
        clr     SPDN
        ; page 0 of the EEPROMs (SPA0, address $36) : a warm start may have left them on page 1
        lda     #$36
        bsr     tw_dev
        clr     TWI
        lda     #$09
        sta     TWI+1
        lbsr    tw_wait
        lda     #$50
        sta     SPDDEV
sp1:    bsr     spd_read
        bcs     sp8
        inc     SPDN
        ldx     #msg_spd
        lbsr    puts
        lda     SPDDEV
        lbsr    phex2
        ldx     #msg_spdcol
        lbsr    puts
        lda     SPDBUF+2        ; $0C : DDR4
        cmpa    #$0C
        bne     sp_bad
        ldb     SPDBUF+4        ; density of a die
        andb    #$0F
        cmpb    #9
        bhi     sp_bad
        ldx     #spd_die
        aslb
        abx
        ldd     ,x              ; units of 32 MB
        std     SPDBUF+14       ; (bytes 14 and 15 are not used)
        ; times bus width / device width = 2 ^ (1 + bus code - width code)
        ldb     SPDBUF+13
        andb    #$07
        incb
        lda     SPDBUF+12
        anda    #$07
        pshs    a
        subb    ,s+
        blt     sp_bad
        ldx     #0
        abx                     ; X : the number of shifts
        ldd     SPDBUF+14
sp2:    cmpx    #0
        beq     sp3
        lsld
        leax    -1,x
        bra     sp2
        ; times the ranks, and the dies of a 3DS stack
sp3:    std     SPDBUF+14
        ldb     SPDBUF+12
        lsrb
        lsrb
        lsrb
        andb    #$07
        incb                    ; ranks
        lda     SPDBUF+6
        anda    #$03
        cmpa    #$02            ; 3DS
        bne     sp4
        lda     SPDBUF+6
        lsra
        lsra
        lsra
        lsra
        anda    #$07
        inca
        mul                     ; D = ranks x dies, at most 64
sp4:    tfr     b,a             ; A : how many times
        ldx     #0
        tfr     a,b
        abx
        clrd
sp5:    addd    SPDBUF+14
        leax    -1,x
        cmpx    #0
        bne     sp5
        std     SPDBUF+14
        addd    SPDTOT
        std     SPDTOT
        ldd     SPDBUF+14
        lbsr    pgb
        bra     sp8
sp_bad: ldx     #msg_spdbad
        lbsr    puts
sp8:    lda     SPDDEV
        inca
        sta     SPDDEV
        cmpa    #$58
        blo     sp1
        tst     SPDN
        bne     sp9
        ldx     #msg_spdnone
        lbra    puts
sp9:    ldx     #msg_total
        lbsr    puts
        ldd     SPDTOT

; D units of 32 MB, printed in GB, then end of line
pgb:    lsrd
        lsrd
        lsrd
        lsrd
        lsrd
        tfr     b,a
        lbsr    pdec
        ldx     #msg_gb
        lbra    puts

spd_die:        .word   1, 2, 4, 8, 16, 32, 64, 128, 48, 96        ; 256 Mb to 32 Gb, 12 Gb, 24 Gb
n_spd:          .asciz "spd"
msg_spd:        .asciz "SPD $"
msg_spdcol:      .asciz ": "
msg_spdbad:     .asciz "not a DDR4 SPD\r\n"
msg_spdnone:    .asciz "no SPD EEPROM on the TWI\r\n"
msg_total:      .asciz "DDR4 "
msg_gb:         .asciz " GB\r\n"
