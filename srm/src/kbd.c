/* kbd.c : the PS/2 keyboard of the SoC (63F20), polled ; scan codes of set 2, US or French layout, ASCII only.
   Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#include "srm.h"

#define KB_STATUS       REG8(0xFFFE2000)        /* bit 0 : a byte is there ; write : 3 CLR, 0 EN */
#define KB_DATA         REG8(0xFFFE2001)

/* scan codes $0D to $5D, then $61 (the key left of Z on the ISO keyboards) */
struct key { uint8_t code; char normal, shifted, altgr; };

static const struct key us[] =
{
    { 0x0D, '\t', '\t', 0 }, { 0x0E, '`', '~', 0 }, { 0x15, 'q', 'Q', 0 }, { 0x16, '1', '!', 0 }, { 0x1A, 'z', 'Z', 0 },
    { 0x1B, 's', 'S', 0 }, { 0x1C, 'a', 'A', 0 }, { 0x1D, 'w', 'W', 0 }, { 0x1E, '2', '@', 0 }, { 0x21, 'c', 'C', 0 },
    { 0x22, 'x', 'X', 0 }, { 0x23, 'd', 'D', 0 }, { 0x24, 'e', 'E', 0 }, { 0x25, '4', '$', 0 }, { 0x26, '3', '#', 0 },
    { 0x29, ' ', ' ', 0 }, { 0x2A, 'v', 'V', 0 }, { 0x2B, 'f', 'F', 0 }, { 0x2C, 't', 'T', 0 }, { 0x2D, 'r', 'R', 0 },
    { 0x2E, '5', '%', 0 }, { 0x31, 'n', 'N', 0 }, { 0x32, 'b', 'B', 0 }, { 0x33, 'h', 'H', 0 }, { 0x34, 'g', 'G', 0 },
    { 0x35, 'y', 'Y', 0 }, { 0x36, '6', '^', 0 }, { 0x3A, 'm', 'M', 0 }, { 0x3B, 'j', 'J', 0 }, { 0x3C, 'u', 'U', 0 },
    { 0x3D, '7', '&', 0 }, { 0x3E, '8', '*', 0 }, { 0x41, ',', '<', 0 }, { 0x42, 'k', 'K', 0 }, { 0x43, 'i', 'I', 0 },
    { 0x44, 'o', 'O', 0 }, { 0x45, '0', ')', 0 }, { 0x46, '9', '(', 0 }, { 0x49, '.', '>', 0 }, { 0x4A, '/', '?', 0 },
    { 0x4B, 'l', 'L', 0 }, { 0x4C, ';', ':', 0 }, { 0x4D, 'p', 'P', 0 }, { 0x4E, '-', '_', 0 }, { 0x52, '\'', '"', 0 },
    { 0x54, '[', '{', 0 }, { 0x55, '=', '+', 0 }, { 0x5B, ']', '}', 0 }, { 0x5D, '\\', '|', 0 }, { 0x61, '\\', '|', 0 },
};

static const struct key fr[] =
{
    { 0x0D, '\t', '\t', 0 }, { 0x15, 'a', 'A', 0 }, { 0x16, '&', '1', 0 }, { 0x1A, 'w', 'W', 0 }, { 0x1B, 's', 'S', 0 },
    { 0x1C, 'q', 'Q', 0 }, { 0x1D, 'z', 'Z', 0 }, { 0x1E, 0, '2', '~' }, { 0x21, 'c', 'C', 0 }, { 0x22, 'x', 'X', 0 },
    { 0x23, 'd', 'D', 0 }, { 0x24, 'e', 'E', 0 }, { 0x25, '\'', '4', '{' }, { 0x26, '"', '3', '#' }, { 0x29, ' ', ' ', 0 },
    { 0x2A, 'v', 'V', 0 }, { 0x2B, 'f', 'F', 0 }, { 0x2C, 't', 'T', 0 }, { 0x2D, 'r', 'R', 0 }, { 0x2E, '(', '5', '[' },
    { 0x31, 'n', 'N', 0 }, { 0x32, 'b', 'B', 0 }, { 0x33, 'h', 'H', 0 }, { 0x34, 'g', 'G', 0 }, { 0x35, 'y', 'Y', 0 },
    { 0x36, '-', '6', '|' }, { 0x3A, ',', '?', 0 }, { 0x3B, 'j', 'J', 0 }, { 0x3C, 'u', 'U', 0 }, { 0x3D, 0, '7', '`' },
    { 0x3E, '_', '8', '\\' }, { 0x41, ';', '.', 0 }, { 0x42, 'k', 'K', 0 }, { 0x43, 'i', 'I', 0 }, { 0x44, 'o', 'O', 0 },
    { 0x45, 0, '0', '@' }, { 0x46, 0, '9', '^' }, { 0x49, ':', '/', 0 }, { 0x4A, '!', 0, 0 }, { 0x4B, 'l', 'L', 0 },
    { 0x4C, 'm', 'M', 0 }, { 0x4D, 'p', 'P', 0 }, { 0x4E, ')', 0, ']' }, { 0x52, 0, '%', 0 }, { 0x54, '^', 0, 0 },
    { 0x55, '=', '+', '}' }, { 0x5B, '$', 0, 0 }, { 0x5D, '*', 0, 0 }, { 0x61, '<', '>', 0 },
};

#define AHEAD   64                              /* characters typed ahead */

static char     ring[AHEAD];
static unsigned head, tail;
static int      french;
static uint8_t  breaking, extended, shift, control, altgr, caps;

void kbd_open(int layout_french)
{
    french = layout_french;
    head = tail = 0;
    breaking = extended = shift = control = altgr = caps = 0;
    KB_STATUS = 0x09;                           /* errors cleared, enabled, no interrupt */
}

static int decode(uint8_t code)
{
    const struct key    *k = french ? fr : us;
    unsigned            i, n = french ? sizeof fr / sizeof fr[0] : sizeof us / sizeof us[0];
    int                 up, ext;

    if(code == 0xF0)
    {
        breaking = 1;
        return -1;
    }

    if(code == 0xE0)
    {
        extended = 1;
        return -1;
    }

    up = breaking;
    ext = extended;
    breaking = extended = 0;

    if(code == 0x12 || code == 0x59)
    {
        if(!ext)                                /* E0 12 comes with some keys : not a shift */
        {
            shift = !up;
        }

        return -1;
    }

    if(code == 0x14)
    {
        control = !up;
        return -1;
    }

    if(code == 0x11)
    {
        if(ext)
        {
            altgr = !up;
        }

        return -1;
    }

    if(up)
    {
        return -1;
    }

    switch(code)
    {
        case 0x58: caps = !caps; return -1;
        case 0x5A: return '\r';
        case 0x66: return 8;
        case 0x76: return 27;
    }

    if(ext)
    {
        return (code == 0x4A) ? '/' : -1;       /* the / of the keypad ; arrows and the others : nothing */
    }

    for(i = 0; i < n; i++)
    {
        if(k[i].code == code)
        {
            char    c = k[i].normal;
            int     letter = (c >= 'a' && c <= 'z');

            if(control && letter)
            {
                return c & 0x1F;
            }

            c = altgr ? k[i].altgr : (shift ^ (caps && letter)) ? k[i].shifted : c;
            return c != 0 ? c : -1;
        }
    }

    return -1;
}

/* A keyboard answers the echo command ($EE) with $EE. */
int kbd_present(void)
{
    uint32_t n;

    KB_STATUS = 0x09;

    for(n = 0; n < 16 && (KB_STATUS & 0x01) != 0; n++)
    {
        (void) KB_DATA;
    }

    KB_DATA = 0xEE;

    for(n = 0; n < 400000UL; n++)
    {
        uint8_t st = KB_STATUS;

        if((st & 0x01) != 0 && KB_DATA == 0xEE)
        {
            return 1;
        }

        if((st & 0x10) != 0)                    /* nobody took the byte */
        {
            break;
        }
    }

    return 0;
}

/* The keyboard holds 16 bytes only : they are taken as soon as possible. */
void kbd_poll(void)
{
    while((KB_STATUS & 0x01) != 0)
    {
        int c = decode(KB_DATA);

        if(c >= 0 && head - tail < AHEAD)
        {
            ring[head++ % AHEAD] = (char) c;
        }
    }
}

int kbd_getc(void)
{
    kbd_poll();
    return (head != tail) ? ring[tail++ % AHEAD] : -1;
}

/* 1 : Ctrl-C was typed ; it takes with it everything typed before and after */
int kbd_ctrlc(void)
{
    unsigned i;

    kbd_poll();

    for(i = tail; i != head; i++)
    {
        if(ring[i % AHEAD] == 3)
        {
            tail = head;
            return 1;
        }
    }

    return 0;
}
