/* gfx.c : the text screen of the console on the 63F45 (Gallant font), through the alias of the SoC without MMU ($D0000000 :
   frame memory, $E0000000 : registers).  On a board, the HDMI transmitter (ADV7511) must also be set : not done here.
   Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#include "srm.h"
#include "gallant.h"
#include "video_modes.h"
#include "logo.h"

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
static void choose_mode(uint16_t video_width, uint16_t video_height)
{
    uint16_t    w, h;
    int         edid = edid_size(&w, &h, &screen_cm);

    mode = find_mode(video_width, video_height);

    if(mode == 0 && edid == 0)
    {
        mode = find_mode(w, h);
    }

    if(mode == 0)
    {
        mode = find_mode(1920, 1080);
    }

    width = mode->hact;
    height = mode->vact;
    bpl = 3UL * width;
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

int screen_present(void)
{
    uint16_t    w, h;
    uint8_t     cm;

    return edid_size(&w, &h, &cm) == 0;
}

#define INK             0x000000UL
#define PAPER           0xFFFFFFUL
#define MARGIN          16

static unsigned scale, columns, rows, column, row;

/* The character c in the cell (x, y). */
static void cell(unsigned x, unsigned y, char c)
{
    volatile uint8_t    *line = FRAME + (uint32_t) (MARGIN + 22 * scale * y) * bpl + (uint32_t) (MARGIN + 12 * scale * x) * 3;
    unsigned            r, k, i, j;

    if((unsigned char) c < GALLANT_FIRST || (unsigned char) c > GALLANT_LAST)
    {
        c = ' ';
    }

    for(r = 0; r < 22; r++)
    {
        uint16_t bits = gallant[(unsigned char) c - GALLANT_FIRST][r];

        for(j = 0; j < scale; j++, line += bpl)
        {
            volatile uint8_t *p = line;

            for(k = 0; k < 12; k++)
            {
                uint8_t v = (bits & (0x8000U >> k)) ? 0 : 0xFF;

                for(i = 0; i < 3 * scale; i++)
                {
                    *p++ = v;
                }
            }
        }
    }
}

/* The cursor under the current cell : its two last rows inverted, on, then off with a second call. */
static void cursor(void)
{
    volatile uint8_t    *line = FRAME + (uint32_t) (MARGIN + 22 * scale * row + 20 * scale) * bpl
                                + (uint32_t) (MARGIN + 12 * scale * column) * 3;
    unsigned            j, i;

    for(j = 0; j < 2 * scale; j++, line += bpl)
    {
        for(i = 0; i < 36 * scale; i++)
        {
            line[i] ^= 0xFF;
        }
    }
}

/* Every line up by one, by the 2D engine ; the last one is cleared. */
static void scroll(void)
{
    unsigned step = 22 * scale;

    gfx_wr(17, 0);
    gfx_wr(18, width / 2);
    gfx_wr(19, (uint32_t) MARGIN << 16);
    gfx_wr(20, ((uint32_t) (step * (rows - 1)) << 16) | width);
    gfx_wr(21, 0);
    gfx_wr(22, width / 2);
    gfx_wr(23, (uint32_t) (MARGIN + step) << 16);
    gfx_wr(16, 0x100 | (0xC << 2) | 2);
    (void) gfx_wait(26, 0x01, 0);
    gfx_wr(26, 0x06);
    fill(0, MARGIN + step * (rows - 1), width, step, PAPER);
}

void gfx_putc(char c)
{
    kbd_poll();                                 /* keys typed while a long output goes on */
    cursor();                                   /* it goes */

    switch(c)
    {
        case '\r':
            column = 0;
            break;

        case '\n':
            row++;
            break;

        case '\b':
            if(column > 0)
            {
                column--;
            }

            break;

        default:
            cell(column, row, c);
            column++;
            break;
    }

    if(column >= columns)
    {
        column = 0;
        row++;
    }

    if(row >= rows)
    {
        scroll();
        row = rows - 1;
    }

    cursor();
}

#define BORDER          32                      /* about : above, left and right of the logo */
#define BESIDE          36                      /* columns of the longest line beside the logo, and one */

/* The column of the text on the right of the logo, on the grid of the characters ; the logo is then set half way between the edge
   of the screen and this column. */
static unsigned beside_column(void)
{
    unsigned c = (2 * BORDER + scale * LOGO_WIDTH - MARGIN) / (12 * scale);

    return (c + BESIDE > columns) ? columns - BESIDE : c;    /* a narrow screen : the text must not wrap */
}

static unsigned logo_border(void)
{
    return (MARGIN + 12 * scale * beside_column() - scale * LOGO_WIDTH) / 2;
}

/* The logo, at the scale of the characters ; white stays the paper. */
void gfx_logo(void)
{
    unsigned    i, n, x = 0, y = 0, j, k, border = logo_border();

    cursor();

    for(i = 0; i < sizeof logo_runs / sizeof logo_runs[0]; i++)
    {
        for(n = 0; n < logo_runs[i][0]; n++)
        {
            if(logo_runs[i][1] != 0xFF)
            {
                for(j = 0; j < scale; j++)
                {
                    volatile uint8_t *p = FRAME + (uint32_t) (border + scale * y + j) * bpl + (uint32_t) (border + scale * x) * 3;

                    for(k = 0; k < 3 * scale; k++)
                    {
                        p[k] = logo_runs[i][1];
                    }
                }
            }

            if(++x == LOGO_WIDTH)
            {
                x = 0;
                y++;
            }
        }
    }

    /* the first line of text at the height of the top of the logo */
    column = 0;
    row = (border - MARGIN + 11 * scale) / (22 * scale);
    cursor();
}

void gfx_beside_logo(void)
{
    cursor();
    column = beside_column();
    cursor();
}

void gfx_below_logo(void)
{
    unsigned under = (logo_border() - MARGIN + scale * LOGO_HEIGHT + 22 * scale - 1) / (22 * scale);

    cursor();
    column = 0;

    if(row < under)
    {
        row = under;
    }

    cursor();
}

/* The screen set up and cleared ; font : 1, 2, 0 by the density of the screen.  0 : done. */
void gfx_describe(uint32_t *w, uint32_t *h, uint32_t *stride)
{
    *w = width;
    *h = height;
    *stride = bpl;
}

int gfx_open(uint16_t video_width, uint16_t video_height, unsigned font)
{
    choose_mode(video_width, video_height);

    if(gfx_start() != 0)
    {
        return -1;
    }

    scale = (font == 1 || font == 2) ? font : (screen_cm != 0 && width > DENSE * screen_cm) ? 2 : 1;
    columns = (width - 2 * MARGIN) / (12 * scale);
    rows = (height - 2 * MARGIN) / (22 * scale);
    column = row = 0;
    fill(0, 0, width, height, PAPER);
    gfx_wr(0, 0x01 | (mode->hsp ? 0x04 : 0) | (mode->vsp ? 0x08 : 0));
    cursor();
    return 0;
}
