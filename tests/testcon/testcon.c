/*
 * testcon.c : test console.  It takes the hand-over of the monitor, starts the link to the companion and shows a banner on
 * the graphics output (1920 x 1080) with the Gallant font, through the alias of the SoC without MMU ($D0000000 : frame
 * memory, $E0000000 : registers).  Then it echoes what the ACIA0 receives ; Ctrl-P calls the monitor (cont comes back).
 *
 * On a board, the HDMI transmitter (ADV7511, TWI of the SoC) must also be set : not done here.
 *
 * Copyright (C) 2026 Dr. BERTRAND Joel, Claude
 */

#include <stdint.h>

#include "gallant.h"
#include "video_modes.h"

void mon_putc(int c);
void mon_puts(const char *s);
char mon_getc(void);
void mon_monitor(void);

/* Information block of the monitor */
struct info
{
    uint8_t     version;
    uint8_t     console;            /* 'A' or 'B' */
    uint16_t    bauddiv;
    uint32_t    chip;
    uint32_t    chip_size;
    uint32_t    entry;
    uint32_t    monitor_ram;
    uint8_t     flags;
    uint8_t     mram_select;
    uint16_t    zone;
    uint16_t    zone_size;
    uint16_t    video_width;        /* set video ; 0 : ask the screen */
    uint16_t    video_height;
    uint8_t     font;               /* set font : 1, 2 ; 0 : by the density of the screen */
};

#define REG8(a)         (*(volatile uint8_t *) (a))
#define REG32(a)        (*(volatile uint32_t *) (a))

#define LINK_STATUS     REG8(0xFFFE1020)        /* bit 0 ready, bit 1 link up */
#define LINK_CTRL       REG8(0xFFFE1021)        /* bit 0 LINK_EN, bit 1 RST_n */

#define GFX_REG(r)      REG32(0xE0008000 + 8 * (r))     /* slot 1, little-endian */
#define FRAME           ((volatile uint8_t *) 0xD0000000)

#define TWI_DATA        REG8(0xFFFEB000)
#define TWI_CMD         REG8(0xFFFEB001)        /* 0 start or next byte, 1 read, 2 MACK, 3 stop, 4 reset */
#define TWI_STATUS      REG8(0xFFFEB002)        /* bit 7 byte received, 2 no acknowledge, 1 busy */
#define TWI_DIV_HI      REG8(0xFFFEB004)
#define TWI_DIV_LO      REG8(0xFFFEB005)
#define TWI_ADDR_HI     REG8(0xFFFEB006)
#define TWI_ADDR_LO     REG8(0xFFFEB007)

/* The EDID of the screen, as the HDMI transmitter ADV7511 holds it (its default address).  The set-up of the transmitter
   itself is not written yet (its programming guide is missing) : not tried on a board. */
#define EDID_DEVICE     0x3F

#define TIMEOUT         0x00400000UL

/* The mode shown, and the bytes per line of the frame. */
static const struct video_mode  *mode;
static uint16_t                 width, height;
static uint32_t                 bpl;
static uint8_t                  screen_cm;          /* width of the screen, 0 : unknown */

/* Above this density (pixels per centimetre, about 127 dpi) the characters are doubled. */
#define DENSE           50

static uint32_t swap(uint32_t v)
{
    return (v << 24) | ((v & 0xFF00) << 8) | ((v >> 8) & 0xFF00) | (v >> 24);
}

static void gfx_wr(unsigned r, uint32_t v)
{
    GFX_REG(r) = swap(v);
}

static uint32_t gfx_rd(unsigned r)
{
    return swap(GFX_REG(r));
}

/* Waits for the bits of mask of the link to be set ; 0 : they are. */
static int link_wait(uint8_t mask)
{
    uint32_t n;

    for(n = 0; n < TIMEOUT; n++)
    {
        if((LINK_STATUS & mask) == mask)
        {
            return 0;
        }
    }

    return -1;
}

static int link_start(void)
{
    LINK_CTRL = LINK_CTRL | 0x02;

    if(link_wait(0x01) != 0 || link_wait(0x03) != 0)
    {
        return -1;
    }

    LINK_CTRL = LINK_CTRL | 0x01;
    return 0;
}

/* Waits for the TWI to have nothing to do ; 0 : done and acknowledged. */
static int twi_done(void)
{
    uint32_t n;

    for(n = 0; n < TIMEOUT; n++)
    {
        if((TWI_STATUS & 0x02) == 0)
        {
            return (TWI_STATUS & 0x04) != 0;
        }
    }

    return -1;
}

/* One byte read with the command cmd ; -1 : none. */
static int twi_get(uint8_t cmd)
{
    uint32_t n;

    TWI_CMD = cmd;

    for(n = 0; n < TIMEOUT; n++)
    {
        uint8_t st = TWI_STATUS;

        if((st & 0x80) != 0)
        {
            return TWI_DATA;
        }

        if((st & 0x04) != 0)
        {
            break;
        }
    }

    return -1;
}

/* The size of the preferred mode of the screen (first detailed timing of its EDID) and its width in centimetres (0 : not
   said) ; 0 : read. */
static int edid_size(uint16_t *w, uint16_t *h, uint8_t *cm)
{
    static const uint8_t    head[8] = { 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0 };

    uint8_t     edid[128];
    uint8_t     sum;
    unsigned    i;
    int         c;

    TWI_CMD = 0x10;                             /* reset */
    TWI_DIV_HI = 1599 >> 8;                     /* 62.5 kHz */
    TWI_DIV_LO = 1599 & 0xFF;
    TWI_ADDR_HI = 0;
    TWI_ADDR_LO = EDID_DEVICE;
    TWI_DATA = 0;                               /* offset 0 */
    TWI_CMD = 0x01;

    if(twi_done() != 0)
    {
        return -1;
    }

    for(i = 0, sum = 0; i < 128; i++)
    {
        /* read ; the last byte without MACK and with STOP */
        if((c = twi_get((i < 127) ? 0x07 : 0x0B)) < 0)
        {
            return -1;
        }

        edid[i] = (uint8_t) c;
        sum += edid[i];
    }

    for(i = 0; i < 8; i++)
    {
        if(edid[i] != head[i])
        {
            return -1;
        }
    }

    if(sum != 0)
    {
        return -1;
    }

    *cm = edid[21];

    if(edid[54] == 0 && edid[55] == 0)
    {
        return -1;
    }

    *w = edid[56] | ((uint16_t) (edid[58] & 0xF0) << 4);
    *h = edid[59] | ((uint16_t) (edid[61] & 0xF0) << 4);
    return 0;
}

static const struct video_mode *find_mode(uint16_t w, uint16_t h)
{
    unsigned i;

    for(i = 0; i < VIDEO_NMODES; i++)
    {
        if(video_modes[i].hact == w && video_modes[i].vact == h)
        {
            return &video_modes[i];
        }
    }

    return 0;
}

/* set video first, then the screen, then 1920 x 1080 ; returns where the choice comes from. */
static const char *choose_mode(const struct info *info)
{
    const char  *from = "set video";
    uint16_t    w, h;
    int         edid = edid_size(&w, &h, &screen_cm);

    mode = find_mode(info->video_width, info->video_height);

    if(mode == 0 && edid == 0)
    {
        mode = find_mode(w, h);
        from = "EDID";
    }

    if(mode == 0)
    {
        mode = find_mode(1920, 1080);
        from = "default";
    }

    width = mode->hact;
    height = mode->vact;
    bpl = 3UL * width;
    return from;
}

/* Waits for the bit of the register r of the controller to be set ; 0 : it is. */
static int gfx_wait(unsigned r, uint32_t mask, uint32_t value)
{
    uint32_t n;

    for(n = 0; n < TIMEOUT; n++)
    {
        if((gfx_rd(r) & mask) == value)
        {
            return 0;
        }
    }

    return -1;
}

/* The pixel clock of the mode, through the reconfiguration port of its MMCM (registers 28 and 29) ; display off. */
static int pixel_clock(void)
{
    unsigned i;

    gfx_wr(28, 1);                              /* reset of the MMCM */

    if(gfx_wait(28, 0x08, 0x08) != 0)
    {
        return -1;
    }

    for(i = 0; i < VIDEO_NDRP; i++)
    {
        uint32_t address = (uint32_t) mode->drp[i].addr << 16;
        uint16_t old;

        gfx_wr(29, address);

        if(gfx_wait(29, 0x80000000UL, 0) != 0)
        {
            return -1;
        }

        old = (uint16_t) gfx_rd(29);
        gfx_wr(29, 0x80000000UL | address | (uint16_t) ((old & mode->drp[i].mask) | mode->drp[i].data));

        if(gfx_wait(29, 0x80000000UL, 0) != 0)
        {
            return -1;
        }
    }

    gfx_wr(28, 0);
    return gfx_wait(28, 0x02, 0x02);            /* locked */
}

/* Full rectangle by the 2D engine ; colour 0xRRGGBB. */
static void fill(unsigned x, unsigned y, unsigned w, unsigned h, uint32_t colour)
{
    gfx_wr(17, 0);
    gfx_wr(18, width / 2);
    gfx_wr(19, ((uint32_t) y << 16) | x);
    gfx_wr(20, ((uint32_t) h << 16) | w);
    gfx_wr(24, colour);
    gfx_wr(16, 0x100 | (0xC << 2) | 1);

    while((gfx_rd(26) & 0x01) != 0)
    {
    }

    gfx_wr(26, 0x06);
}

/* The controller set for the mode chosen, display off ; 0 : done. */
static int gfx_start(void)
{
    uint16_t    timing[8];
    uint32_t    n;
    unsigned    i;

    if(gfx_rd(15) != 0x63F45001UL)
    {
        return -1;
    }

    for(n = 0; (gfx_rd(1) & 0x08) == 0; n++)
    {
        if(n == TIMEOUT)
        {
            return -1;
        }
    }

    gfx_wr(0, 0);

    if(pixel_clock() != 0)
    {
        return -1;
    }

    timing[0] = mode->hact;
    timing[1] = mode->hfp;
    timing[2] = mode->hsw;
    timing[3] = mode->hbp;
    timing[4] = mode->vact;
    timing[5] = mode->vfp;
    timing[6] = mode->vsw;
    timing[7] = mode->vbp;

    for(i = 0; i < 8; i++)
    {
        gfx_wr(4 + i, timing[i]);
    }

    gfx_wr(2, 0);
    gfx_wr(3, width / 2);                       /* pitch in words of 6 bytes */
    return 0;
}

/* A string at (x, y), characters scale times (1 or 2) as large as the font, grey level for the ink, the paper is kept ;
   cut at the right edge. */
static void text(unsigned x, unsigned y, const char *s, uint8_t grey, unsigned scale)
{
    volatile uint8_t    *line;
    volatile uint8_t    *p;
    uint16_t            bits;
    unsigned            c, row, col, i;

    for(; *s != '\0' && x + 12 * scale <= width; s++, x += 12 * scale)
    {
        c = (unsigned char) *s;

        if(c < GALLANT_FIRST || c > GALLANT_LAST)
        {
            c = '?';
        }

        line = FRAME + (uint32_t) y * bpl + (uint32_t) x * 3;

        for(row = 0; row < 22; row++, line += scale * bpl)
        {
            bits = gallant[c - GALLANT_FIRST][row];

            for(col = 0, p = line; col < 12; col++, p += 3 * scale, bits <<= 1)
            {
                if((bits & 0x8000) != 0)
                {
                    for(i = 0; i < 3 * scale; i++)
                    {
                        p[i] = grey;

                        if(scale == 2)
                        {
                            p[bpl + i] = grey;
                        }
                    }
                }
            }
        }
    }
}

int main(const struct info *info)
{
    static char who[] = "Console ?, monitor version ?";

    mon_puts("\r\nTest console\r\n");

    if(link_start() != 0)
    {
        mon_puts("The companion link does not start.\r\n");
    }
    else
    {
        const char  *from = choose_mode(info);
        unsigned    scale, left, step;

        mon_puts("Video mode from ");
        mon_puts(from);
        mon_puts("\r\n");

        if(gfx_start() != 0)
        {
            mon_puts("No graphics controller.\r\n");
        }
        else
        {
            who[8] = info->console;
            who[27] = '0' + info->version;
            scale = info->font;

            if(scale != 1 && scale != 2)
            {
                scale = (screen_cm != 0 && width > DENSE * screen_cm) ? 2 : 1;
            }
            left = width / 20;
            step = 24 * scale;

            fill(0, 0, width, height, 0xFFFFFF);    /* white screen, dark blue band */
            fill(0, 64, width, 140, 0x102060);
            /* on, with the polarities of the mode */
            gfx_wr(0, 0x01 | (mode->hsp ? 0x04 : 0) | (mode->vsp ? 0x08 : 0));

            text(left, 112, "63F09 SoC - test console", 0xFF, scale);
            text(left, 260, "ABCDEFGHIJKLMNOPQRSTUVWXYZ abcdefghijklmnopqrstuvwxyz 0123456789", 0, scale);
            text(left, 260 + step, "Gallant 12x22  !\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~", 0, scale);
            text(left, 260 + 2 * step, who, 0, scale);
            mon_puts("Banner on the graphics output. Characters are echoed.\r\n");
        }
    }

    for(;;)
    {
        char c = mon_getc();

        if(c == 0x10)                           /* Ctrl-P */
        {
            mon_monitor();
            mon_puts("Console again.\r\n");
        }
        else
        {
            mon_putc(c);
        }
    }
}
