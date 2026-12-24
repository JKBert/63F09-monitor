; nor.s : AMC windows, parallel NOR (AMD / Spansion commands, CFI), CRC-32, console headers, commands nor and win.
; Copyright (C) 2026 Dr. BERTRAND Joel, Claude
;
; Two x8 NOR of 512 KiB : console A at $80000000, console B at $80080000 (window 0 of the AMC on $F-8000-0000, 1 MiB).

; ---------------------------------------------------------------- AMC
amc_init:                       ; window 0 : BASE $F80000, MASK $FFFF00, byte side, ATT 3
        ldd     #$F800
        std     AMC+0
        clr     AMC+2
        ldd     #$FFFF
        std     AMC+3
        clr     AMC+5
        lda     #$83
        sta     AMC+6
        rts

; ---------------------------------------------------------------- link to the companion (LINK_SPEC.md, 2.4)
; link [status] : the state.  link on : release RST_n, wait READY then LINKUP, then LINK_EN ; link off : LINK_EN then RST_n to 0.
; Bit 2 of LINK_CTRL (the ACIA1) is not changed.
c_link: ldu     #n_on
        lbsr    word
        beq     lk_on
        ldu     #n_off
        lbsr    word
        beq     lk_off
        ldu     #n_status
        lbsr    word
        beq     lk_show
        lbsr    atend
        beq     lk_show
        lbra    syntax
lk_on:  lda     AMC+$21
        sta     LKOLD
        ora     #$02
        sta     AMC+$21
        lda     #$01            ; READY
        bsr     lk_wait
        bcs     lk_none
        lda     #$03            ; READY and LINKUP
        bsr     lk_wait
        bcs     lk_down
        lda     AMC+$21
        ora     #$01
        sta     AMC+$21
        bra     lk_show
lk_none:
        ldx     #msg_nocomp
        bra     lk_fail
lk_down:
        ldx     #msg_nolink
lk_fail:
        lda     LKOLD
        sta     AMC+$21
        lbra    puts
lk_off: lda     AMC+$21
        anda    #$FE
        sta     AMC+$21
        anda    #$FC
        sta     AMC+$21
lk_show:
        ldx     #msg_link
        lbsr    puts
        ldx     #msg_ready
        lda     AMC+$20
        bita    #$01
        bsr     lk_yes
        ldx     #msg_up
        lda     AMC+$20
        bita    #$02
        bsr     lk_yes
        ldx     #msg_en
        lda     AMC+$21
        bita    #$01
        bsr     lk_yes
        lbra    crlf
; the name at X, then yes / no according to Z
lk_yes: pshs    cc
        lbsr    puts
        ldx     #msg_no
        puls    cc              ; after the LDX, which changes Z
        beq     ly1
        ldx     #msg_yes
ly1:    lbra    puts
; waits about 1 s for the bits A of LINK_STATUS ; carry set : not seen
lk_wait:
        pshs    d,x
        pshs    w
        ldb     BAC+31
        clra
        tfr     d,w
lw0:    ldx     #WAITLOOPS/2
lw1:    lda     AMC+$20
        anda    2,s             ; the mask : the A pushed, above W
        cmpa    2,s
        beq     lw8
        leax    -1,x
        bne     lw1
        decw
        bne     lw0
        puls    w
        puls    d,x
        orcc    #$01
        rts
lw8:    puls    w
        puls    d,x
        andcc   #$FE
        rts

; ---------------------------------------------------------------- CRC-32 (reflected, $EDB88320), by nibbles
crc_init:
        ldq     #$FFFFFFFF
        stq     CRC
        rts
crc_end:
        com     CRC
        com     CRC+1
        com     CRC+2
        com     CRC+3
        rts
; adds Y bytes at X (X moves, Y ends at 0)
crc_add:
        pshs    d,u
        pshs    w
        cmpy    #0
        beq     ca9
ca1:    lda     ,x+
        pshs    a
        eora    CRC+3
        bsr     crc_nib
        puls    a
        lsra
        lsra
        lsra
        lsra
        eora    CRC+3
        bsr     crc_nib
        leay    -1,y
        bne     ca1
ca9:    puls    w
        puls    d,u
        rts
crc_nib:
        anda    #$0F
        ldb     #4
        mul
        ldu     #crctab
        leau    d,u
        ldq     CRC
        lsrd
        rorw
        lsrd
        rorw
        lsrd
        rorw
        lsrd
        rorw
        eord    ,u
        eorw    2,u
        stq     CRC
        rts

; ---------------------------------------------------------------- NOR primitives (X : base of the chip)
nor_cmd:                        ; unlock, then the command A
        pshs    a
        lda     #$AA
        sta     $AAA,x
        lda     #$55
        sta     $555,x
        puls    a
        sta     $AAA,x
        rts

nor_read:                       ; back to the array
        pshs    a
        lda     #$F0
        sta     ,x
        puls    a
        rts

; end of the operation at Y : DQ6 stops toggling ; carry set : DQ5 or too long
nor_wait:
        pshs    a,u
        ldu     #0
        stu     WCOUNT
nw1:    lda     ,y
        eora    ,y
        anda    #$40
        beq     nw8
        lda     ,y
        bita    #$20
        beq     nw2
        lda     ,y
        eora    ,y
        anda    #$40
        beq     nw8
        bra     nw9
nw2:    ldu     WCOUNT
        leau    1,u
        stu     WCOUNT
        cmpu    #$04000000
        blo     nw1
nw9:    bsr     nor_read
        puls    a,u
        orcc    #$01
        rts
nw8:    puls    a,u
        andcc   #$FE
        rts

; programs B at Y, verifies ; carry set : failed
nor_prog:
        pshs    a
        cmpb    #$FF            ; erased cells already read $FF
        beq     np5
        lda     #$A0
        bsr     nor_cmd
        stb     ,y
        bsr     nor_wait
        bcs     np9
np5:    cmpb    ,y
        bne     np9
        puls    a
        andcc   #$FE
        rts
np9:    puls    a
        orcc    #$01
        rts

; erases the sector that holds Y ; carry set : failed
nor_erase:
        pshs    a
        lda     #$80
        lbsr    nor_cmd
        lda     #$AA
        sta     $AAA,x
        lda     #$55
        sta     $555,x
        lda     #$30
        sta     ,y
        lbsr    nor_wait
        bcs     ne9
        lda     ,y
        cmpa    #$FF
        bne     ne9
        puls    a
        andcc   #$FE
        rts
ne9:    puls    a
        orcc    #$01
        rts

; CFI query of the chip X ; Z set : "QRY" answered.  The chip stays in CFI mode : nor_read after.
nor_cfi:
        pshs    a
        lbsr    nor_read
        lda     #$98
        sta     $AA,x
        lda     $20,x
        cmpa    #'Q'
        bne     nc9
        lda     $22,x
        cmpa    #'R'
        bne     nc9
        lda     $24,x
        cmpa    #'Y'
nc9:    puls    a
        rts

; sector of the chip X that holds the offset SOFF : SBEG and SSIZE ; carry set : beyond the chip
nor_sector:
        pshs    d,x,y,u
        pshs    w
        lbsr    nor_cfi
        bne     ns9
        ldu     #0
        stu     SBEG
        ldb     $58,x           ; number of erase regions
        stb     NREG
        leay    $5A,x
ns1:    tst     NREG
        beq     ns9
        lda     2,y             ; sectors of the region - 1
        ldb     ,y
        addd    #1
        std     NSEC
        clr     SSIZE           ; size of a sector : 256 * the next 16 bits
        lda     6,y
        ldb     4,y
        std     SSIZE+1
        clr     SSIZE+3
ns2:    ldu     SBEG
        ldx     SSIZE
        addr    x,u             ; end of this sector
        cmpu    SOFF
        bhi     ns8
        stu     SBEG
        ldd     NSEC
        subd    #1
        std     NSEC
        bne     ns2
        dec     NREG
        leay    8,y
        bra     ns1
ns8:    andcc   #$FE
        bra     ns10
ns9:    orcc    #$01
ns10:   pshs    cc
        ldx     5,s             ; the chip again (above CC, W, D)
        lbsr    nor_read
        puls    cc
        puls    w
        puls    d,x,y,u
        rts

; ---------------------------------------------------------------- consoles
; state of the console of the chip X : A = 0 none, 1 bad header, 2 bad image, 3 valid ; GEN
con_state:
        pshs    b,x,y,u
        lbsr    nor_read
        clr     GEN
        clr     GEN+1
        clr     GEN+2
        clr     GEN+3
        ldu     #magic
        leay    ,x
        ldb     #8
cs1:    lda     ,u+
        cmpa    ,y+
        bne     cs_none
        decb
        bne     cs1
        lbsr    crc_init
        leay    ,x
        pshs    x
        ldy     #60
        lbsr    crc_add
        lbsr    crc_end
        puls    x
        ldu     CRC
        cmpu    60,x
        bne     cs_head
        ldu     8,x             ; version of the format
        cmpu    #1
        bne     cs_head
        leau    64,x            ; linked for one chip (offset 24, 0 : anywhere) : this one ?
        cmpu    24,x
        beq     cs0
        ldu     24,x
        bne     cs_head
cs0:    ldu     16,x            ; length of the image
        cmpu    #CONMAX
        bhi     cs_head
        ldu     12,x
        stu     GEN
        lbsr    crc_init
        pshs    x
        ldy     16,x
        leax    64,x
        lbsr    crc_add
        lbsr    crc_end
        puls    x
        ldu     CRC
        cmpu    20,x
        bne     cs_img
        lda     #3
        bra     cs9
cs_none:
        clra
        bra     cs9
cs_head:
        lda     #1
        bra     cs9
cs_img: lda     #2
cs9:    puls    b,x,y,u
        rts

; the console that boots : X = its chip, A = 1 ; A = 0 : none.  STA, STB and the generations are filled.
con_choose:
        ldx     #NORA
        lbsr    con_state
        sta     STATEA
        ldu     GEN
        stu     GENA
        ldx     #NORB
        lbsr    con_state
        sta     STATEB
        ldu     GEN
        stu     GENB
        lda     STATEA
        cmpa    #3
        bne     cc_b
        lda     STATEB
        cmpa    #3
        bne     cc_isa
        ldu     GENB
        cmpu    GENA
        bhi     cc_isb
cc_isa: ldx     #NORA
        lda     #1
        rts
cc_b:   lda     STATEB
        cmpa    #3
        bne     cc_no
cc_isb: ldx     #NORB
        lda     #1
        rts
cc_no:  clra
        rts

; one line for the console of the chip X : state A, generation in GEN
con_show:                       ; X is kept
        pshs    x
        pshs    a
        lda     #'A'
        cmpx    #NORA
        beq     sh1
        lda     #'B'
sh1:    pshs    x
        ldx     #msg_console
        lbsr    puts
        puls    x
        lbsr    putc
        ldx     #msg_colon
        lbsr    puts
        puls    a
        pshs    a
        ldx     #msg_cnone
        tsta
        beq     sh8
        ldx     #msg_chead
        cmpa    #1
        beq     sh8
        ldx     #msg_cimage
        cmpa    #2
        beq     sh8
        ldx     #msg_cvalid
        lbsr    puts
        ldx     #GEN
        ldb     #4
        lbsr    phexn
        ldx     #msg_space
sh8:    lbsr    puts
        puls    a
        puls    x
        rts

; ---------------------------------------------------------------- command nor
c_nor:  ldu     #n_info
        lbsr    word
        beq     nor_info
        ldu     #n_check
        lbsr    word
        lbeq    nor_check
        ldu     #n_erase
        lbsr    word
        lbeq    nor_erase_cmd
        ldu     #n_nprog
        lbsr    word
        lbeq    nor_prog_cmd
        ldu     #n_flash
        lbsr    word
        lbeq    nor_flash
        lbra    syntax

nor_info:
        ldx     #NORA
        bsr     chip_info
        ldx     #NORB
        bsr     chip_info
        lbra    nor_check

chip_info:
        pshs    x
        ldx     #msg_nor
        lbsr    puts
        ldx     ,s
        stx     NUM
        ldx     #NUM
        ldb     #4
        lbsr    phexn
        ldx     #msg_colon
        lbsr    puts
        ldx     ,s
        lbsr    nor_cfi
        beq     ci1
        lbsr    nor_read
        ldx     #msg_absent
        lbsr    puts
        puls    x
        rts
ci1:    lda     $4E,x           ; size = 2^n
        pshs    a
        lbsr    nor_read
        lda     #$90
        lbsr    nor_cmd
        lda     ,x
        ldb     2,x
        lbsr    nor_read
        pshs    b
        lbsr    phex2
        lbsr    space
        puls    a
        lbsr    phex2
        ldx     #msg_size
        lbsr    puts
        puls    a
        lbsr    phex2
        ldx     ,s
        clr     SOFF
        clr     SOFF+1
        clr     SOFF+2
        clr     SOFF+3
        lbsr    nor_sector
        bcs     ci9
        ldx     #msg_sector
        lbsr    puts
        ldx     #SSIZE
        ldb     #4
        lbsr    phexn
ci9:    lbsr    crlf
        puls    x
        rts

nor_check:
        ldx     #NORA
        bsr     one_check
        ldx     #NORB
        bsr     one_check
        lbsr    con_choose
        tsta
        beq     ck1
        pshs    x
        ldx     #msg_boots
        lbsr    puts
        puls    x
        lda     #'A'
        cmpx    #NORA
        beq     ck2
        lda     #'B'
ck2:    lbsr    putc
        lbra    crlf
ck1:    ldx     #msg_nocons
        lbra    puts
one_check:
        lbsr    con_state
        lbsr    con_show
        tsta
        cmpa    #3
        bne     oc9
        pshs    x
        leax    32,x            ; the label, 28 characters
        ldb     #28
oc1:    lda     ,x+
        beq     oc2
        lbsr    putc
        decb
        bne     oc1
oc2:    puls    x
oc9:    lbra    crlf

; y : the command was confirmed
confirm:
        pshs    x
        ldx     #msg_confirm
        lbsr    puts
        lbsr    getc
        lbsr    putc
        lbsr    crlf
        puls    x
        cmpa    #'y'
        rts

; the chip of the address in X : X = base, SOFF = offset ; carry set : not in the NOR
chip_of:
        cmpx    #NORA
        blo     co9
        cmpx    #NORB+CHIP
        bhs     co9
        pshs    u
        ldu     #NORA
        cmpx    #NORB
        blo     co1
        ldu     #NORB
co1:    subr    u,x
        stx     SOFF
        tfr     u,x
        puls    u
        andcc   #$FE
        rts
co9:    orcc    #$01
        rts

nor_erase_cmd:
        lbsr    need
        stq     ADR
        lbsr    need
        stq     LEN
        ldx     LEN
        beq     er9
        lbsr    confirm
        bne     er9
er1:    ldx     ADR
        bsr     chip_of
        bcs     er_range
        lbsr    waiting
        beq     er_waits
        lbsr    nor_sector
        bcs     er_range
        ldy     SBEG
        addr    x,y
        lbsr    nor_erase
        bcs     er_fail
        ldu     SSIZE           ; bytes of the request done with this sector : SBEG + SSIZE - SOFF
        ldy     SBEG
        addr    y,u
        ldy     SOFF
        subr    y,u
        cmpu    LEN
        bhs     er9
        ldy     LEN
        subr    u,y
        sty     LEN
        ldx     ADR
        addr    u,x
        stx     ADR
        bra     er1
er9:    rts
er_range:
        ldx     #msg_range
        lbra    puts
er_fail:
        ldx     #msg_norfail
        lbra    puts

er_waits:
        ldx     #msg_norwaits
        lbra    puts

nor_prog_cmd:                   ; nor prog adr src n
        lbsr    need
        stq     ADR
        lbsr    need
        stq     ADR2
        lbsr    need
        stq     LEN
pr1:    lbsr    count
        beq     er9
        ldx     ADR
        lbsr    chip_of
        bcs     er_range
        lbsr    waiting
        beq     er_waits
        ldy     ADR
        ldu     ADR2
        ldb     ,u+
        stu     ADR2
        lbsr    nor_prog
        bcs     er_fail
        leay    1,y
        sty     ADR
        bra     pr1

; ---------------------------------------------------------------- flashing of the inactive console, by XMODEM
nor_flash:
        lbsr    con_choose
        ldu     #NORA
        clr     GEN
        clr     GEN+1
        clr     GEN+2
        clr     GEN+3
        tst     INMON           ; a console waits : the other chip, whatever its generation, and newer than both
        bne     flw
        tsta
        beq     fl1             ; none : console A, generation 1
        cmpx    #NORA
        bne     fl0
        ldu     #NORB
        ldy     GENA
        sty     GEN
        bra     fl1
fl0:    ldy     GENB
        sty     GEN
        bra     fl1
flw:    ldu     #NORB
        ldx     INFO+4
        cmpx    #NORA
        beq     flw1
        ldu     #NORA
flw1:   lda     STATEA
        cmpa    #3
        bne     flw2
        ldy     GENA
        sty     GEN
flw2:   lda     STATEB
        cmpa    #3
        bne     fl1
        ldy     GENB
        cmpy    GEN
        bls     fl1
        sty     GEN
fl1:    stu     FBASE
        ldy     GEN
        leay    1,y
        sty     NEWGEN
        ldx     FBASE
        lbsr    nor_cfi
        bne     fl_noflash
        lbsr    nor_read
        lbsr    con_state
        lbsr    con_show
        lbsr    crlf
        ldx     #msg_flashq
        lbsr    puts
        lbsr    confirm
        bne     fl9
        lda     #LED_MON+P_FLASH
        sta     PIA0
        ldx     FBASE           ; the sector of the header first : no valid console from now on
        clr     SOFF
        clr     SOFF+1
        clr     SOFF+2
        clr     SOFF+3
        lbsr    nor_sector
        bcs     fl_fail
        leay    ,x
        lbsr    nor_erase
        bcs     fl_fail
        ldu     SSIZE
        stu     ERASED
        ldu     #0
        stu     FOFF
        clr     FERR
        ldx     #msg_send
        lbsr    puts
        ldx     #flash_sink
        lbsr    xrecv
        bcs     fl_xfer
        ldu     FOFF            ; the whole image ?
        cmpu    FLEN
        blo     fl_short
        ldx     FBASE           ; read back
        lbsr    crc_init
        ldy     HDR+16
        leax    64,x
        lbsr    crc_add
        lbsr    crc_end
        ldu     CRC
        cmpu    HDR+20
        bne     fl_crc
        ldu     NEWGEN
        stu     HDR+12
        lbsr    crc_init
        ldx     #HDR
        ldy     #60
        lbsr    crc_add
        lbsr    crc_end
        ldu     CRC
        stu     HDR+60
        ldx     FBASE           ; the header, last
        leay    ,x
        ldu     #HDR
fl2:    ldb     ,u+
        lbsr    nor_prog
        bcs     fl_fail
        leay    1,y
        cmpu    #HDR+64
        bne     fl2
        lbsr    con_state
        cmpa    #3
        bne     fl_crc
        ldx     #msg_flashed
        lbsr    puts
        lda     #LED_MON
        sta     PIA0
        lbra    nor_check
fl9:    rts
fl_noflash:
        lbsr    nor_read
        ldx     #msg_absent
        lbra    puts
fl_xfer:
        ldx     #msg_norfail
        lda     FERR
        cmpa    #1
        beq     fl_fail
        ldx     #msg_badfile
        cmpa    #2
        beq     fl8
        ldx     #msg_wrongchip
        cmpa    #3
        beq     fl8
        ldx     #msg_xfail
        bra     fl8
fl_short:
        ldx     #msg_short
        bra     fl8
fl_crc: ldx     #msg_crc
        bra     fl8
fl_fail:
        ldx     #msg_norfail
fl8:    lda     #LED_MON+LED_ERR+E_FLASH
        sta     PIA0
        lbra    puts

; a block of the XMODEM transfer : D bytes in XBUF ; carry set : stop
flash_sink:
        std     BLEN
        ldx     #XBUF
        ldu     FOFF
        cmpu    #0
        bne     fs2
        ldu     #magic          ; first block : the header of the file
        leay    ,x
        ldb     #8
fs0:    lda     ,u+
        cmpa    ,y+
        lbne    fs_bad
        decb
        bne     fs0
        lbsr    crc_init
        ldy     #60
        leax    ,x
        lbsr    crc_add
        lbsr    crc_end
        ldu     CRC
        cmpu    XBUF+60
        lbne    fs_bad
        ldu     XBUF+16
        cmpu    #CONMAX
        lbhi    fs_bad
        ldu     XBUF+24         ; linked for one chip : the one being flashed ?
        beq     fs1
        ldu     FBASE
        leau    64,u
        cmpu    XBUF+24
        lbne    fs_wrong
fs1:    ldu     XBUF+16
        leau    64,u
        stu     FLEN            ; bytes of the file
        ldx     #XBUF
        ldy     #HDR
        ldw     #64
        tfm     x+,y+
        ldu     #64
        stu     FOFF
        ldx     #XBUF+64
        ldd     BLEN
        subd    #64
        std     BLEN
fs2:    stx     FPTR
fs3:    ldd     BLEN
        beq     fs8
        ldu     FOFF
        cmpu    FLEN            ; the padding of the last block is not written
        bhs     fs8
        cmpu    ERASED
        blo     fs4
        stu     SOFF            ; a new sector
        ldx     FBASE
        lbsr    nor_sector
        bcs     fs_fail
        ldy     SBEG
        addr    x,y
        lbsr    nor_erase
        bcs     fs_fail
        ldu     SBEG
        ldy     SSIZE
        addr    y,u
        stu     ERASED
fs4:    ldx     FBASE
        ldy     FOFF
        addr    x,y
        ldu     FPTR
        ldb     ,u+
        stu     FPTR
        lbsr    nor_prog
        bcs     fs_fail
        ldu     FOFF
        leau    1,u
        stu     FOFF
        ldd     BLEN
        subd    #1
        std     BLEN
        bra     fs3
fs8:    andcc   #$FE
        rts
fs_fail:
        lda     #1
        bra     fs9
fs_bad: lda     #2
        bra     fs9
fs_wrong:
        lda     #3
fs9:    sta     FERR
        orcc    #$01
        rts

; ---------------------------------------------------------------- command win
c_win:  lbsr    atend
        beq     wn5
        lbsr    need            ; win n base mask attr
        cmpw    #3
        lbhi    syntax
        stf     NREG
        lbsr    need
        stq     ADR
        lbsr    need
        stq     ADR2
        lbsr    need
        stq     LEN
        lda     NREG
        ldb     #8
        mul
        ldx     #AMC
        leax    d,x
        lda     ADR+1
        sta     ,x
        ldd     ADR+2
        std     1,x
        lda     ADR2+1
        sta     3,x
        ldd     ADR2+2
        std     4,x
        lda     LEN+3
        sta     6,x
        rts
wn5:    clr     NREG
wn6:    lda     NREG
        lbsr    phex2
        ldx     #msg_colon
        lbsr    puts
        lda     NREG
        ldb     #8
        mul
        ldx     #AMC
        leax    d,x
        ldb     #3
        lbsr    phexn
        lbsr    space
        ldb     #3
        lbsr    phexn
        lbsr    space
        ldb     #1
        lbsr    phexn
        lbsr    crlf
        inc     NREG
        lda     NREG
        cmpa    #4
        bne     wn6
        rts

crctab: .long   0x00000000,0x1DB71064,0x3B6E20C8,0x26D930AC,0x76DC4190,0x6B6B51F4,0x4DB26158,0x5005713C
        .long   0xEDB88320,0xF00F9344,0xD6D6A3E8,0xCB61B38C,0x9B64C2B0,0x86D3D2D4,0xA00AE278,0xBDBDF21C
magic:  .ascii  "63F09CON"
n_on:     .asciz "on"
n_off:    .asciz "off"
n_status: .asciz "status"
msg_link:    .asciz "companion link:"
msg_ready:   .asciz " ready "
msg_up:      .asciz ", up "
msg_en:      .asciz ", enabled "
msg_yes:     .asciz "yes"
msg_no:      .asciz "no"
msg_nocomp:  .asciz "no companion (READY stays low)\r\n"
msg_nolink:  .asciz "the link does not come up\r\n"
n_info:  .asciz "info"
n_check: .asciz "check"
n_erase: .asciz "erase"
n_nprog: .asciz "prog"
n_flash: .asciz "flash"
msg_console: .asciz "console "
msg_colon:   .asciz ": "
msg_space:   .asciz " "
msg_cnone:   .asciz "none"
msg_chead:   .asciz "bad header"
msg_cimage:  .asciz "bad image CRC"
msg_cvalid:  .asciz "valid, generation "
msg_boots:   .asciz "boots: console "
msg_nor:     .asciz "NOR "
msg_absent:  .asciz "no NOR (no CFI answer)\r\n"
msg_size:    .asciz " size 2^"
msg_sector:  .asciz " sector "
msg_confirm: .asciz "confirm (y/n)? "
msg_range:   .asciz "not in the NOR\r\n"
msg_norwaits: .asciz "this chip holds the console that waits\r\n"
msg_norfail: .asciz "NOR operation failed\r\n"
msg_flashq:  .asciz "this console will be erased and written; "
msg_send:    .asciz "send the file with XMODEM (1K or 128)\r\n"
msg_badfile: .asciz "not a console file (header)\r\n"
msg_xfail:   .asciz "transfer failed\r\n"
msg_wrongchip: .asciz "image linked for the other NOR\r\n"
msg_short:   .asciz "file shorter than its header says\r\n"
msg_crc:     .asciz "image CRC wrong after writing\r\n"
msg_flashed: .asciz "console written and verified\r\n"
