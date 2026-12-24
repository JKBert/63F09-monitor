; settings.s : the MRAM (MR25H256A, 32 KiB, SPI 63F52), its three zones, the settings of the monitor, flow control of the ACIA0.
;   $0000-$0FFF  monitor : "MON1", baud divisor (2), flags (bit 0 : RTS/CTS), 0, CRC-32 of these 8 bytes
;   $0100        board : "MAC1", MAC address of the Ethernet of the SoC (6), of the companion (6), CRC-32 of these 16
;                bytes ; all zero : not set.  A property of the board : the monitor keeps it, both consoles read it
;   $0140        board : "VID1", width (2), height (2) of the screen, CRC-32 of these 8 bytes ; zero or wrong : auto (the
;                console asks the screen).  set video WxH|auto ; handed to the console in the information block
;   $0180        board : "FNT1", size of the characters (0 auto, 1, 2), 3 zeros, CRC-32 of these 8 bytes.  set font
;   $0200-$03FF  SRM console : its variables, one place for the consoles A and B ("CNS1", length, strings, CRC-32)
;   $1000-$47FF  parameters of console A ; $4800-$7FFF parameters of console B (their content belongs to the console)
; The MRAM sleeps between two uses : whoever uses it wakes it first (WAKE, then 400 us).
; Copyright (C) 2026 Dr. BERTRAND Joel, Claude

SPI       = $FFFEC000           ; +0 data, +1 status (bit 7 DR) / control (bit 0 DIV), +2 SS15-8, +3 SS7-0
SPIDIV    = 9                   ; SCK = PERCLK / (2 x 10) = 20 MHz
MRSEL     = $FFFD               ; the MRAM is selected by SS1
ZONEA     = $1000
ZONEB     = $4800
ZONESZ    = $3800
F_RTSCTS  = $01
MACAT     = $0100
VIDAT     = $0140
VIDW      = $FFFCF748           ; 2 : width asked for, 0 : auto
VIDH      = $FFFCF74A           ; 2 : height
FONTV     = $FFFCF74C           ; 1 : size of the characters asked for, 0 : auto
FONTAT    = $0180

BAUD      = $FFFCF1D2           ; 2 : divisor in use at the next start
FLOW      = $FFFCF1D4           ; 1 : flags
SVALID    = $FFFCF1D5           ; 1 : the settings come from the MRAM
TXGUARD   = $FFFCF1D6           ; 1 : putc does not wait for ever (start)
BRK       = $FFFCF1D7           ; 1 : a BREAK has been received
MADR      = $FFFCF1D8           ; 2
MACNEW    = $FFFCF740           ; 6 : the address typed
AFEON     = $FFFCF1DA           ; 1 : RTS/CTS in use

; ---------------------------------------------------------------- SPI and MRAM
spi_init:
        ldd     #$FFFF
        std     SPI+2
        lda     #$01            ; DIV : the next accesses of +0 and +1 are the divisor
        sta     SPI+1
        clr     SPI
        lda     #SPIDIV
        sta     SPI+1
        lda     SPI             ; nothing received yet
        rts

; A : sent ; A : received
spi_x:  pshs    b
        sta     SPI
sx1:    ldb     SPI+1
        bpl     sx1
        lda     SPI
        puls    b,pc

mr_sel: pshs    d
        ldd     #MRSEL
        std     SPI+2
        puls    d,pc
mr_end: pshs    d
        ldd     #$FFFF
        std     SPI+2
        puls    d,pc

; at least 400 us : B of the BAC is the frequency of the cores in MHz, one turn takes 2 cycles or more
mr_delay:
        pshs    d,x
        ldb     BAC+31
        ldx     #0
        abx
md1:    ldb     #200
md2:    decb
        bne     md2
        leax    -1,x
        bne     md1
        puls    d,x,pc

mr_one: lbsr    mr_sel          ; A : a command alone
        bsr     spi_x
        bra     mr_end
mr_wake:                        ; (no register changed)
        pshs    a
        lbsr    mr_delay        ; tPU, after a power up
        lda     #$AB
        bsr     mr_one
        lbsr    mr_delay        ; tRDP
        puls    a,pc
mr_sleep:
        pshs    a
        lda     #$B9
        bsr     mr_one
        puls    a,pc

; A : command, then the address MADR
mr_head:
        lbsr    mr_sel
        lbsr    spi_x
        lda     MADR
        lbsr    spi_x
        lda     MADR+1
        lbra    spi_x

; D : address in the MRAM, X : in the RAM, Y : bytes (not 0) ; X and Y move
mr_read:
        std     MADR
        lda     #$03
        bsr     mr_head
mr1:    clra
        lbsr    spi_x
        sta     ,x+
        leay    -1,y
        bne     mr1
        bra     mr_end
mr_write:
        std     MADR
        lda     #$06            ; write enable
        lbsr    mr_one
        lda     #$02
        bsr     mr_head
mw1:    lda     ,x+
        lbsr    spi_x
        leay    -1,y
        bne     mw1
        bra     mr_end

; ---------------------------------------------------------------- settings of the monitor
set_defaults:
        ldd     #BAUDDIV
        std     BAUD
        lda     #F_RTSCTS
        sta     FLOW
        clr     SVALID
        rts

set_load:
        bsr     set_defaults
        lbsr    spi_init
        lbsr    mr_wake
        ldd     #0
        ldx     #XBUF
        ldy     #12
        lbsr    mr_read
        lbsr    mr_sleep
        ldx     #mr_magic
        ldy     #XBUF
        ldb     #4
sl1:    lda     ,x+
        cmpa    ,y+
        bne     sl9
        decb
        bne     sl1
        lbsr    crc_init
        ldx     #XBUF
        ldy     #8
        lbsr    crc_add
        lbsr    crc_end
        ldx     CRC
        cmpx    XBUF+8
        bne     sl9
        ldd     XBUF+4
        std     BAUD
        lda     XBUF+6
        sta     FLOW
        inc     SVALID
sl9:    rts

set_save:
        ldx     mr_magic
        stx     XBUF
        ldd     BAUD
        std     XBUF+4
        lda     FLOW
        sta     XBUF+6
        clr     XBUF+7
        lbsr    crc_init
        ldx     #XBUF
        ldy     #8
        lbsr    crc_add
        lbsr    crc_end
        ldx     CRC
        stx     XBUF+8
        lbsr    mr_wake
        ldd     #0
        ldx     #XBUF
        ldy     #12
        lbsr    mr_write
        lbsr    mr_sleep
        lda     #1
        sta     SVALID
        rts

; ---------------------------------------------------------------- MAC addresses of the board
; XBUF : the record of the MRAM ; an empty one (both addresses zero) when it is blank or wrong
mac_load:
        lbsr    mr_wake
        ldd     #MACAT
        ldx     #XBUF
        ldy     #20
        lbsr    mr_read
        lbsr    mr_sleep
        ldx     XBUF
        cmpx    mac_magic
        bne     ml_no
        lbsr    mac_crc
        ldx     CRC
        cmpx    XBUF+16
        bne     ml_no
        rts
ml_no:  ldx     mac_magic
        stx     XBUF
        ldx     #XBUF+4
        ldb     #12
ml1:    clr     ,x+
        decb
        bne     ml1
        rts
mac_crc:
        lbsr    crc_init
        ldx     #XBUF
        ldy     #16
        lbsr    crc_add
        lbra    crc_end

mac_save:
        lbsr    mac_crc
        ldx     CRC
        stx     XBUF+16
        lbsr    mr_wake
        ldd     #MACAT
        ldx     #XBUF
        ldy     #20
        lbsr    mr_write
        lbra    mr_sleep

; ---------------------------------------------------------------- video mode of the board
; VIDW, VIDH : from the record of the MRAM, 0 when it is blank or wrong
vid_load:
        lbsr    spi_init
        lbsr    mr_wake
        ldd     #VIDAT
        ldx     #XBUF
        ldy     #12
        lbsr    mr_read
        lbsr    mr_sleep
        clrd
        std     VIDW
        std     VIDH
        ldx     XBUF
        cmpx    vid_magic
        bne     vl9
        lbsr    vid_crc
        ldx     CRC
        cmpx    XBUF+8
        bne     vl9
        ldd     XBUF+4
        std     VIDW
        ldd     XBUF+6
        std     VIDH
vl9:    rts
vid_crc:
        lbsr    crc_init
        ldx     #XBUF
        ldy     #8
        lbsr    crc_add
        lbra    crc_end

vid_save:
        ldx     vid_magic
        stx     XBUF
        ldd     VIDW
        std     XBUF+4
        ldd     VIDH
        std     XBUF+6
        lbsr    vid_crc
        ldx     CRC
        stx     XBUF+8
        lbsr    mr_wake
        ldd     #VIDAT
        ldx     #XBUF
        ldy     #12
        lbsr    mr_write
        lbra    mr_sleep

; ---------------------------------------------------------------- size of the characters of the consoles
font_load:
        lbsr    spi_init
        lbsr    mr_wake
        ldd     #FONTAT
        ldx     #XBUF
        ldy     #12
        lbsr    mr_read
        lbsr    mr_sleep
        clr     FONTV
        ldx     XBUF
        cmpx    font_magic
        bne     fo9
        lbsr    vid_crc
        ldx     CRC
        cmpx    XBUF+8
        bne     fo9
        lda     XBUF+4
        cmpa    #2
        bhi     fo9
        sta     FONTV
fo9:    rts

font_save:
        ldx     font_magic
        stx     XBUF
        lda     FONTV
        sta     XBUF+4
        clr     XBUF+5
        clr     XBUF+6
        clr     XBUF+7
        lbsr    vid_crc
        ldx     CRC
        stx     XBUF+8
        lbsr    mr_wake
        ldd     #FONTAT
        ldx     #XBUF
        ldy     #12
        lbsr    mr_write
        lbra    mr_sleep

font_show:
        lbsr    font_load
        ldx     #msg_font
        lbsr    puts
        ldx     #n_auto
        lda     FONTV
        beq     fshow
        ldx     #n_f1
        cmpa    #1
        beq     fshow
        ldx     #n_f2
fshow:    lbsr    puts
        lbra    crlf

; set font 1|2|auto
se_font:
        clrb
        ldu     #n_auto
        lbsr    argword
        beq     sf1
        incb
        ldu     #n_f1
        lbsr    argword
        beq     sf1
        incb
        ldu     #n_f2
        lbsr    argword
        beq     sf1
        ldx     #msg_fontarg
        lbra    puts
sf1:    stb     FONTV
        bsr     font_save
        bra     font_show

; "video WxH" or "video auto"
vid_show:
        lbsr    vid_load
        ldx     #msg_video
        lbsr    puts
        ldy     #videos
vs1:    ldx     ,y
        beq     vs3
        ldd     4,y
        cmpd    VIDW
        bne     vs2
        ldd     6,y
        cmpd    VIDH
        beq     vs4
vs2:    leay    8,y
        bra     vs1
vs3:    ldx     #n_auto
vs4:    lbsr    puts
        lbra    crlf

; set video WxH|auto : the modes that the consoles know (tools/gen_video_modes.py of the companion)
se_video:
        ldy     #videos
sv1:    ldu     ,y
        beq     sv3
        lbsr    argword
        beq     sv2
        leay    8,y
        bra     sv1
sv2:    ldd     4,y
        std     VIDW
        ldd     6,y
        std     VIDH
        bra     sv4
sv3:    ldu     #n_auto
        lbsr    argword
        bne     sv_no
        clrd
        std     VIDW
        std     VIDH
sv4:    lbsr    vid_save
        lbra    vid_show
sv_no:  ldx     #msg_vidarg
        lbra    puts

; a digit at X (which moves) into A ; carry set : not one
hexd:   lda     ,x+
        suba    #'0'
        blo     hd_no
        cmpa    #9
        bls     hd_ok
        anda    #$DF            ; upper case
        suba    #7
        cmpa    #10
        blo     hd_no
        cmpa    #15
        bhi     hd_no
hd_ok:  andcc   #$FE
        rts
hd_no:  orcc    #$01
        rts

; the address "hh:hh:hh:hh:hh:hh" (or with "-") at PTR into the 6 bytes at U ; carry set : wrong
getmac: ldx     PTR
        lbsr    skip
        ldb     #6
gm1:    bsr     hexd
        bcs     gm_no
        lsla
        lsla
        lsla
        lsla
        sta     ,u
        bsr     hexd
        bcs     gm_no
        ora     ,u
        sta     ,u+
        decb
        beq     gm3
        lda     ,x+
        cmpa    #':'
        beq     gm1
        cmpa    #'-'
        beq     gm1
        bra     gm_no
gm3:    lbsr    skip
        tst     ,x
        bne     gm_no
        andcc   #$FE
        rts
gm_no:  orcc    #$01
        rts

; X : the name ; U : the 6 bytes
mac_line:
        lbsr    puts
        ldd     ,u
        ord     2,u
        ord     4,u
        bne     mn2
        ldx     #msg_notset
        lbra    puts
mn2:    ldb     #6
mn3:    lda     ,u+
        lbsr    phex2
        decb
        beq     mn4
        lda     #':'
        lbsr    putc
        bra     mn3
mn4:    lbra    crlf

mac_show:
        lbsr    mac_load
        ldu     #XBUF+4
        ldx     #msg_macsoc
        lbsr    mac_line
        ldu     #XBUF+10
        ldx     #msg_maccp
        lbsr    mac_line
        lbsr    vid_show
        lbra    font_show

; set mac soc|cp hh:hh:hh:hh:hh:hh
se_mac: ldu     #n_msoc
        lbsr    argword
        bne     sm1
        ldy     #XBUF+4
        bra     sm2
sm1:    ldu     #n_mcp
        lbsr    argword
        lbne    se_bad
        ldy     #XBUF+10
sm2:    ldu     #XBUF+64        ; the new address, apart : the record is read after it is checked
        lbsr    getmac
        bcs     sm_no
        lda     XBUF+64
        bita    #$01            ; a group address cannot be the address of a station
        bne     sm_no
        ldd     XBUF+64
        std     MACNEW
        ldd     XBUF+66
        std     MACNEW+2
        ldd     XBUF+68
        std     MACNEW+4
        pshs    y               ; where it goes
        lbsr    mac_load
        puls    x
        ldd     MACNEW
        std     ,x++
        ldd     MACNEW+2
        std     ,x++
        ldd     MACNEW+4
        std     ,x
        lbsr    mac_save
        lbra    mac_show
sm_no:  ldx     #msg_macarg
        lbra    puts

; ---------------------------------------------------------------- the ACIA0
; The FIFOs are always on : TDRE then does not depend on CTS.  RTS/CTS (AFE) when asked for and CTS is active now.
acia_init:
        lda     #$03
        sta     ACIA
        ldd     BAUD
        std     ACIA+2
        lda     #RXCTRL
        sta     ACIA
        clr     AFEON
        lda     #$19            ; FEN, the FIFOs emptied
        sta     ACIA+8
        lda     FLOW
        bita    #F_RTSCTS
        beq     ai9
        lda     ACIA
        bita    #$08            ; CTS_n high : no handshake on this line
        bne     ai9
        lda     #$03            ; FEN, AFE
        sta     ACIA+8
        inc     AFEON
ai9:    rts

; waits for the transmit FIFO and the transmitter to be empty, not for ever (CTS may hold them)
tx_drain:
        ldx     #$00100000
td1:    lda     ACIA+14         ; FSTAT
        bita    #$08
        bne     td9
        leax    -1,x
        bne     td1
td9:    rts

acia_noflow:
        lda     #$01
        sta     ACIA+8
        clr     AFEON
        rts

; ---------------------------------------------------------------- commands
; the next word of the line is the string at U : PTR moves past it, Z set
argword: pshs    a,x,u
        ldx     PTR
        lbsr    skip
wo1:    lda     ,u+
        beq     wo2
        cmpa    ,x+
        beq     wo1
        bra     wo9
wo2:    lda     ,x
        beq     wo3
        cmpa    #' '
        bne     wo9
wo3:    stx     PTR
        orcc    #$04
        puls    a,x,u,pc
wo9:    andcc   #$FB
        puls    a,x,u,pc

c_show: ldx     #msg_baud
        lbsr    puts
        ldy     #bauds
sh_b1:  ldx     ,y
        beq     sh_b3           ; a divisor that is not in the table
        ldd     4,y
        cmpd    BAUD
        beq     sh_b2
        leay    6,y
        bra     sh_b1
sh_b3:  lda     BAUD
        lbsr    phex2
        lda     BAUD+1
        lbsr    phex2
        bra     sh_b4
sh_b2:  lbsr    puts
sh_b4:  ldx     #msg_flownone
        lda     FLOW
        bita    #F_RTSCTS
        beq     sh_f1
        ldx     #msg_flowrts
sh_f1:  lbsr    puts
        ldx     #msg_saved
        lda     SVALID
        bne     sh_s1
        ldx     #msg_default
sh_s1:  lbsr    puts
        ldx     #msg_line
        lda     AFEON
        beq     sh_l1
        ldx     #msg_lineflow
sh_l1:  lbsr    puts
        lbra    mac_show

c_set:  ldu     #n_mac
        lbsr    argword
        lbeq    se_mac
        ldu     #n_video
        lbsr    argword
        lbeq    se_video
        ldu     #n_font
        lbsr    argword
        lbeq    se_font
        ldu     #n_baud
        bsr     argword
        beq     se_baud
        ldu     #n_flow
        lbsr    argword
        beq     se_flow
se_bad: ldx     #msg_setarg
        lbra    puts
se_baud:
        ldy     #bauds
se1:    ldu     ,y
        beq     se_bad
        lbsr    argword
        beq     se2
        leay    6,y
        bra     se1
se2:    ldd     4,y
        std     BAUD
        bra     se_save
se_flow:
        ldu     #n_rtscts
        lbsr    argword
        bne     se3
        lda     #F_RTSCTS
        bra     se4
se3:    ldu     #n_none
        lbsr    argword
        bne     se_bad
        clra
se4:    sta     FLOW
se_save:
        lbsr    set_save
        lbsr    c_show
        ldx     #msg_next
        lbra    puts

; D : the zone named by the next word (a or b) ; carry set : none
zone:   ldu     #n_a
        lbsr    argword
        bne     zo1
        ldd     #ZONEA
        andcc   #$FE
        rts
zo1:    ldu     #n_b
        lbsr    argword
        bne     zo2
        ldd     #ZONEB
        andcc   #$FE
        rts
zo2:    orcc    #$01
        rts

c_params:
        ldu     #n_perase
        lbsr    argword
        beq     pa_erase
        ldu     #n_copy
        lbsr    argword
        beq     pa_copy
pa_bad: ldx     #msg_paramsarg
        lbra    puts
pa_erase:
        bsr     zone
        bcs     pa_bad
        pshs    d
        ldx     #XBUF
        ldy     #1024
        lda     #$FF
pe1:    sta     ,x+
        leay    -1,y
        bne     pe1
        puls    d
        lbsr    mr_wake
        ldu     #ZONESZ/1024
pe2:    ldx     #XBUF
        ldy     #1024
        pshs    d
        lbsr    mr_write
        puls    d
        addd    #1024
        leau    -1,u
        cmpu    #0
        bne     pe2
        bra     pa_done
pa_copy:
        bsr     zone
        bcs     pa_bad
        pshs    d               ; the source
        lbsr    zone
        bcs     pa_bad2
        pshs    d
        lbsr    mr_wake
        ldu     #ZONESZ/1024
pc_1:   ldd     2,s
        ldx     #XBUF
        ldy     #1024
        lbsr    mr_read
        ldd     ,s
        ldx     #XBUF
        ldy     #1024
        lbsr    mr_write
        ldd     2,s
        addd    #1024
        std     2,s
        ldd     ,s
        addd    #1024
        std     ,s
        leau    -1,u
        cmpu    #0
        bne     pc_1
        leas    4,s
pa_done:
        lbsr    mr_sleep
        ldx     #msg_done
        lbra    puts
pa_bad2:
        leas    2,s
        bra     pa_bad

.macro  baudrate name, div
        .long   n_\name
        .word   \div
.endm
bauds:
        baudrate 9600, 155
        baudrate 19200, 77
        baudrate 38400, 38
        baudrate 57600, 25
        baudrate 115200, 12
        baudrate 250000, 5
        baudrate 500000, 2
        baudrate 750000, 1
        baudrate 1500000, 0
        .long   0
        .word   0

mr_magic:       .ascii "MON1"
mac_magic:      .ascii "MAC1"
vid_magic:      .ascii "VID1"
font_magic:     .ascii "FNT1"
        .macro  videomode w, h
        .long   n_\w\()x\h
        .word   \w, \h
        .endm
videos:
        videomode 640, 480
        videomode 800, 600
        videomode 1024, 768
        videomode 1280, 720
        videomode 1280, 1024
        videomode 1600, 1200
        videomode 1920, 1080
        videomode 1920, 1200
        .long   0
n_640x480:      .asciz "640x480"
n_800x600:      .asciz "800x600"
n_1024x768:     .asciz "1024x768"
n_1280x720:     .asciz "1280x720"
n_1280x1024:    .asciz "1280x1024"
n_1600x1200:    .asciz "1600x1200"
n_1920x1080:    .asciz "1920x1080"
n_1920x1200:    .asciz "1920x1200"
n_video:        .asciz "video"
n_auto:         .asciz "auto"
n_font:         .asciz "font"
n_f1:           .asciz "1"
n_f2:           .asciz "2"
msg_font:       .asciz "font "
msg_fontarg:    .asciz "set font 1|2|auto\r\n"
msg_video:      .asciz "video "
msg_vidarg:     .asciz "set video auto|640x480|800x600|1024x768|1280x720|1280x1024|1600x1200|1920x1080|1920x1200\r\n"
n_mac:          .asciz "mac"
n_msoc:         .asciz "soc"
n_mcp:          .asciz "cp"
msg_macsoc:     .asciz "MAC SoC       "
msg_maccp:      .asciz "MAC companion "
msg_notset:     .asciz "not set\r\n"
msg_macarg:     .asciz "set mac soc|cp hh:hh:hh:hh:hh:hh (not a group address)\r\n"
n_9600:         .asciz "9600"
n_19200:        .asciz "19200"
n_38400:        .asciz "38400"
n_57600:        .asciz "57600"
n_115200:       .asciz "115200"
n_250000:       .asciz "250000"
n_500000:       .asciz "500000"
n_750000:       .asciz "750000"
n_1500000:      .asciz "1500000"
n_baud:         .asciz "baud"
n_flow:         .asciz "flow"
n_rtscts:       .asciz "rtscts"
n_none:         .asciz "none"
n_a:            .asciz "a"
n_b:            .asciz "b"
n_perase:        .asciz "erase"
n_copy:         .asciz "copy"
msg_baud:       .asciz "baud "
msg_flowrts:    .asciz ", flow rtscts"
msg_flownone:   .asciz ", flow none"
msg_saved:      .asciz " (MRAM)\r\n"
msg_default:    .asciz " (default)\r\n"
msg_line:       .asciz "this session: no hardware flow control\r\n"
msg_lineflow:   .asciz "this session: RTS/CTS\r\n"
msg_next:       .asciz "saved, used from the next start\r\n"
msg_setarg:     .asciz "set baud 9600..1500000 | set flow rtscts|none | set mac soc|cp address | set video mode|auto | set font 1|2|auto\r\n"
msg_paramsarg:  .asciz "params erase a|b | params copy a|b a|b\r\n"
msg_done:       .asciz "done\r\n"
msg_break:      .asciz "BREAK: MRAM settings ignored, 115200, no flow control\r\n"
