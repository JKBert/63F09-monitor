/* serial.c : the ACIA1 of the SoC, polled, at the speed of the ACIA0. The
   monitor has turned it to its outside port (bit 2 of LINK_CTRL) before the
   console starts, and puts it back there after cont.
   Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#include "srm.h"

/* 0 status / control, 1 data, 2-3 divisor */
#define ACIA(n)         REG8(0xFFFEE004 + (n))
#define FIFO_CTRL       REG8(0xFFFEE010)

void
acia1_open(void)
{
	ACIA(0) = 0x03;				/* reset */
	ACIA(2) = (uint8_t) (info->bauddiv >> 8);
	ACIA(3) = (uint8_t) info->bauddiv;
	ACIA(0) = 0x15;				/* 8N1, /16, no interrupt */
	/* FIFOs, emptied : TDRE then does not depend on CTS */
	FIFO_CTRL = 0x19;
}

void
acia1_putc(char c)
{
	uint32_t n;

	/* a line that takes nothing does not stop the console */
	for(n = 0; n < 0x40000UL && (ACIA(0) & 0x02) == 0; n++)
	{
	}

	ACIA(1) = (uint8_t) c;
}

int
acia1_getc(void)
{
	return (ACIA(0) & 0x01) != 0 ? ACIA(1) : -1;
}

/* ------------------------------------------------------------------ the ACIA0,
   polled : for a halted system, whose vectors and interrupt masks are not those
   of the monitor any more */
/* 0 status / control, 1 data, 2-3 divisor, 8 FIFOs */
#define ACIA0(n)        REG8(0xFFFEE000 + (n))

/* the transmit FIFO and the transmitter empty (bit 3 of FSTAT), not for ever :
   CTS may hold them */
static void
acia0_drain(void)
{
	uint32_t n;

	for(n = 0; n < 0x100000UL && (ACIA0(14) & 0x08) == 0; n++)
	{
	}
}

void
acia0_open(void)
{
	/* what the system has just written is not lost */
	acia0_drain();
	ACIA0(0) = 0x03;
	ACIA0(2) = (uint8_t) (info->bauddiv >> 8);
	ACIA0(3) = (uint8_t) info->bauddiv;
	ACIA0(0) = 0x15;			/* 8N1, /16, no interrupt */
	ACIA0(8) = 0x19;			/* FEN, both FIFOs emptied */
	/* RTS/CTS again, as the monitor set it (settings.s) : asked for (bit 0 of the flags), and CTS active now (bit 3
	   of the status is CTS_n) */
	if ((info->flags & 0x01) != 0 && (ACIA0(0) & 0x08) == 0)
	{
		ACIA0(8) = 0x03;		/* FEN, AFE */
	}
}

void
acia0_putc(char c)
{
	uint32_t n;

	for(n = 0; n < 0x40000UL && (ACIA0(0) & 0x02) == 0; n++)
	{
	}

	ACIA0(1) = (uint8_t) c;
}

int
acia0_getc(void)
{
	return (ACIA0(0) & 0x01) != 0 ? ACIA0(1) : -1;
}
