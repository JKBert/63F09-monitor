/*
 * testcon.c : test console.  It takes the hand-over of the monitor, starts the link to the companion and shows a banner on
 * the graphics output (1920 x 1080) with the Gallant font, through the alias of the SoC without MMU ($D0000000 : frame
 * memory, $E0000000 : registers).  Then it echoes what the ACIA0 receives.
 *
 * On a board, the HDMI transmitter (ADV7511, TWI of the SoC) must also be set : not done here.
 *
 * Copyright (C) 2026 Dr. BERTRAND Joel, Claude
 */

#include <stdint.h>

#include "gallant.h"

void mon_putc(int c);
void mon_puts(const char *s);
char mon_getc(void);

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
};

#define REG8(a)         (*(volatile uint8_t *) (a))
#define REG32(a)        (*(volatile uint32_t *) (a))

#define LINK_STATUS     REG8(0xFFFE1020)        /* bit 0 ready, bit 1 link up */
#define LINK_CTRL       REG8(0xFFFE1021)        /* bit 0 LINK_EN, bit 1 RST_n */

#define GFX_REG(r)      REG32(0xE0008000 + 8 * (r))     /* slot 1, little-endian */
#define FRAME           ((volatile uint8_t *) 0xD0000000)

#define WIDTH           1920
#define HEIGHT          1080
#define BPL             (3 * WIDTH)             /* bytes per line */
#define TIMEOUT         0x00400000UL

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

/* Full rectangle by the 2D engine ; colour 0xRRGGBB. */
static void fill(unsigned x, unsigned y, unsigned w, unsigned h, uint32_t colour)
{
    gfx_wr(17, 0);
    gfx_wr(18, WIDTH / 2);
    gfx_wr(19, ((uint32_t) y << 16) | x);
    gfx_wr(20, ((uint32_t) h << 16) | w);
    gfx_wr(24, colour);
    gfx_wr(16, 0x100 | (0xC << 2) | 1);

    while((gfx_rd(26) & 0x01) != 0)
    {
    }

    gfx_wr(26, 0x06);
}

/* 1920 x 1080 ; 0 : done. */
static int gfx_start(void)
{
    static const uint16_t mode[8] =
    {
        WIDTH, 88, 44, 148,
        HEIGHT, 4, 5, 36
    };

    uint32_t n;
    unsigned i;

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

    for(i = 0; i < 8; i++)
    {
        gfx_wr(4 + i, mode[i]);
    }

    gfx_wr(2, 0);
    gfx_wr(3, WIDTH / 2);                       /* pitch in words of 6 bytes */
    return 0;
}

/* A string at (x, y), characters twice as large as the font, grey level for the ink, the paper is kept. */
static void text(unsigned x, unsigned y, const char *s, uint8_t grey)
{
    volatile uint8_t    *line;
    volatile uint8_t    *p;
    uint16_t            bits;
    unsigned            c, row, col, i;

    for(; *s != '\0'; s++, x += 24)
    {
        c = (unsigned char) *s;

        if(c < GALLANT_FIRST || c > GALLANT_LAST)
        {
            c = '?';
        }

        line = FRAME + (uint32_t) y * BPL + (uint32_t) x * 3;

        for(row = 0; row < 22; row++, line += 2 * BPL)
        {
            bits = gallant[c - GALLANT_FIRST][row];

            for(col = 0, p = line; col < 12; col++, p += 6, bits <<= 1)
            {
                if((bits & 0x8000) != 0)
                {
                    for(i = 0; i < 6; i++)
                    {
                        p[i] = grey;
                        p[BPL + i] = grey;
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
    else if(gfx_start() != 0)
    {
        mon_puts("No graphics controller.\r\n");
    }
    else
    {
        who[8] = info->console;
        who[27] = '0' + info->version;

        fill(0, 0, WIDTH, HEIGHT, 0xFFFFFF);    /* white screen, dark blue band */
        fill(0, 64, WIDTH, 140, 0x102060);
        gfx_wr(0, 0x0D);                        /* on, HS and VS active high */

        text(96, 112, "63F09 SoC - test console", 0xFF);
        text(96, 260, "ABCDEFGHIJKLMNOPQRSTUVWXYZ abcdefghijklmnopqrstuvwxyz 0123456789", 0);
        text(96, 308, "Gallant 12x22  !\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~", 0);
        text(96, 356, who, 0);
        mon_puts("Banner on the graphics output. Characters are echoed.\r\n");
    }

    for(;;)
    {
        mon_putc(mon_getc());
    }
}
