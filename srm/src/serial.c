/* serial.c : the ACIA1 of the SoC, polled, at the speed of the ACIA0.  The monitor has turned it to its outside port (bit 2 of
   LINK_CTRL) before the console starts, and puts it back there after cont.
   Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#include "srm.h"

#define ACIA(n)         REG8(0xFFFEE004 + (n))  /* 0 status / control, 1 data, 2-3 divisor */
#define FIFO_CTRL       REG8(0xFFFEE010)

void acia1_open(void)
{
    ACIA(0) = 0x03;                             /* reset */
    ACIA(2) = (uint8_t) (info->bauddiv >> 8);
    ACIA(3) = (uint8_t) info->bauddiv;
    ACIA(0) = 0x15;                             /* 8N1, /16, no interrupt */
    FIFO_CTRL = 0x19;                           /* FIFOs, emptied : TDRE then does not depend on CTS */
}

void acia1_putc(char c)
{
    uint32_t n;

    for(n = 0; n < 0x40000UL && (ACIA(0) & 0x02) == 0; n++)    /* a line that takes nothing does not stop the console */
    {
    }

    ACIA(1) = (uint8_t) c;
}

int acia1_getc(void)
{
    return (ACIA(0) & 0x01) != 0 ? ACIA(1) : -1;
}
