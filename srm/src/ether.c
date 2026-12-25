/* ether.c : the two Ethernet controllers of the machine, polled. ewa0 : 63F62
   of the SoC, the CPU copies the frames through its FIFOs. ewb0 : 63F63 of the
   companion, a master of the DDR4 with rings of descriptors.
   Copyright (C) 2026 Dr. BERTRAND Joël, Claude */
#include "net.h"

/* ------------------------------------------------------------------ 63F62
   (SoC), 16-bit registers big endian */
#define ETH(r)          REG8(0xFFFE0000UL + (r))
#define ETH_CTRL        0x00	/* 0 RX_EN, 1 TX_EN, 2 BCAST, 7 RESET */
#define ETH_STATUS      0x01	/* 0 RX_AVAIL */
#define ETH_INT_EN      0x02
#define ETH_MAC         0x04
#define ETH_RX_DATA     0x10
#define ETH_RX_LEN      0x12
#define ETH_RX_CMD      0x14
#define ETH_TX_DATA     0x18
#define ETH_TX_FREE     0x1A
#define ETH_TX_LEN      0x1C
#define ETH_TX_CMD      0x1E

/* ------------------------------------------------------------------ 63F63
   (companion, slot 3), 32-bit little endian */
#define GETH_REG(r)     REG32(0xE0018000UL + 8 * (r))
#define GETH_ID         0
/* 0 TX_EN, 1 RX_EN, 4 BC_EN, 9:8 speed, 31 RESET */
#define GETH_CTRL       1
#define GETH_STATUS     2		/* 0 link, 2:1 speed */
#define GETH_IRQ_STATUS 3
#define GETH_IRQ_MASK   4
#define GETH_MAC_HI     5
#define GETH_MAC_LO     6
#define GETH_TX_BASE_HI 9
#define GETH_TX_BASE_LO 10
#define GETH_TX_SIZE    11
#define GETH_TX_HEAD    12
#define GETH_RX_BASE_HI 14
#define GETH_RX_BASE_LO 15
#define GETH_RX_SIZE    16
#define GETH_RX_HEAD    17

#define RX_N            16
#define TX_N            4
#define BUFFER_SIZE     2048

/* in the work area : the two rings, then the buffers */
#define RINGS           (work_area() + WORK_NET + 0x0000)
#define TX_RING         (RINGS)
#define RX_RING         (RINGS + 0x100)
#define TX_BUFFER(i)    (work_area() + WORK_NET + 0x1000 + BUFFER_SIZE * (i))
#define RX_BUFFER(i)    (TX_BUFFER(TX_N) + BUFFER_SIZE * (i))

#define TIMEOUT         0x00100000UL

static unsigned unit_open = 2;	/* 2 : none */
static unsigned tx_at;
static unsigned rx_at;

static uint32_t
swap(uint32_t v)
{
	return (v << 24) | ((v & 0xFF00) << 8) | ((v >> 8) & 0xFF00) | (v >> 24);
}

static uint32_t
geth_rd(unsigned r)
{
	return swap(GETH_REG(r));
}

static void
geth_wr(unsigned r, uint32_t v)
{
	GETH_REG(r) = swap(v);
}

/* A descriptor : address (8), length or size (2), status (2), flags or length
   received (2), 2. */
static void
descriptor(uint32_t at, uint32_t buffer, uint16_t length)
{
	volatile uint32_t *d = (volatile uint32_t *) at;

	d[0] = 0;
	d[1] = buffer;
	d[2] = (uint32_t) length << 16;
	d[3] = 0;
}

static void
rx_give(unsigned i)
{
	descriptor(RX_RING + 16 * i, RX_BUFFER(i), BUFFER_SIZE);
}

static int
geth_open(const uint8_t *mac)
{
	uint32_t n;
	uint32_t status = 0;
	uint32_t control;
	unsigned i;

	if (link_start() != 0 || geth_rd(GETH_ID) != 0x63F63001UL)
	{
		print("ewb0: no Ethernet in the companion\n");
		return -1;
	}

	geth_wr(GETH_CTRL, 0x80000000UL);
	geth_wr(GETH_IRQ_MASK, 0);
	/* the two rings and the buffers, nothing else */
	iommu_open(IOM_ETHERNET, IOM_STATIC, RINGS, 0xE000,
			IOM_READ | IOM_WRITE, 0);

	for(i = 0; i < RX_N; i++)
	{
		rx_give(i);
	}

	tx_at = 0;
	rx_at = 0;
	geth_wr(GETH_MAC_HI, ((uint32_t) mac[0] << 8) | mac[1]);
	geth_wr(GETH_MAC_LO,
			((uint32_t) mac[2] << 24) | ((uint32_t) mac[3] << 16) | ((uint32_t)
					mac[4] << 8) | mac[5]);
	geth_wr(GETH_TX_BASE_HI, 0);
	geth_wr(GETH_TX_BASE_LO, TX_RING);
	geth_wr(GETH_TX_SIZE, TX_N);
	geth_wr(GETH_RX_BASE_HI, 0);
	geth_wr(GETH_RX_BASE_LO, RX_RING);
	geth_wr(GETH_RX_SIZE, RX_N);
	geth_wr(GETH_RX_HEAD, RX_N - 1);	/* one descriptor is always kept free */

	/* the speed of the line, which the PHY says in band */
	for(n = 0; n < TIMEOUT && ((status = geth_rd(GETH_STATUS)) & 1) == 0; n++)
	{
		if (interrupted())
		{
			return -1;
		}
	}

	control = ((status & 1) != 0) ? (status >> 1) & 3 : 2;
	geth_wr(GETH_CTRL, 0x13 | (control << 8));
	return 0;
}

static int
soc_open(const uint8_t *mac)
{
	volatile uint32_t n;
	unsigned i;

	ETH(ETH_CTRL) = 0x80;

	for(n = 0; n < 1000; n++)
	{
	}

	ETH(ETH_INT_EN) = 0;

	for(i = 0; i < 6; i++)
	{
		ETH(ETH_MAC + i) = mac[i];
	}

	ETH(ETH_CTRL) = 0x07;		/* RX, TX, broadcast */
	return 0;
}

int
ether_open(unsigned unit, const uint8_t *mac)
{
	ether_close();

	if ((unit == 0 ? soc_open(mac) : geth_open(mac)) != 0)
	{
		return -1;
	}

	unit_open = unit;
	return 0;
}

void
ether_close(void)
{
	if (unit_open == 0)
	{
		ETH(ETH_CTRL) = 0x80;
	}
	else if (unit_open == 1)
	{
		geth_wr(GETH_CTRL, 0x80000000UL);
		iommu_close(IOM_ETHERNET, IOM_STATIC, 0);
	}

	unit_open = 2;
}

int
ether_send(const uint8_t *frame, unsigned n)
{
	uint32_t k;
	unsigned i;

	if (unit_open == 0)
	{
		for(k = 0; k < TIMEOUT; k++)
		{
			unsigned space = (unsigned) ETH(ETH_TX_FREE) << 8;

			space |= ETH(ETH_TX_FREE + 1);

			if (space >= n)
			{
				break;
			}
		}

		if (k == TIMEOUT)
		{
			return -1;
		}

		for(i = 0; i < n; i++)
		{
			ETH(ETH_TX_DATA) = frame[i];
		}

		ETH(ETH_TX_LEN) = (uint8_t) (n >> 8);
		ETH(ETH_TX_LEN + 1) = (uint8_t) n;
		ETH(ETH_TX_CMD) = 1;
		return 0;
	}
	else if (unit_open == 1)
	{
		volatile uint16_t *status =
				(volatile uint16_t *) (TX_RING + 16 * tx_at + 10);

		memcpy((void *) TX_BUFFER(tx_at), frame, n);
		descriptor(TX_RING + 16 * tx_at, TX_BUFFER(tx_at), (uint16_t) n);
		tx_at = (tx_at + 1) % TX_N;
		geth_wr(GETH_TX_HEAD, tx_at);

		for(k = 0; k < TIMEOUT; k++)	/* one frame at a time */
		{
			if ((*status & 1) != 0)
			{
				return (*status & 2) != 0 ? -1 : 0;
			}
		}
	}

	return -1;
}

unsigned
ether_receive(uint8_t *frame)
{
	unsigned n = 0;
	unsigned i;

	if (unit_open == 0)
	{
		if ((ETH(ETH_STATUS) & 1) == 0)
		{
			return 0;
		}

		n = (unsigned) ETH(ETH_RX_LEN) << 8;
		n |= ETH(ETH_RX_LEN + 1);

		if (n <= FRAME_MAX)
		{
			for(i = 0; i < n; i++)
			{
				frame[i] = ETH(ETH_RX_DATA);
			}
		}
		else
		{
			n = 0;
		}

		ETH(ETH_RX_CMD) = 1;
	}
	else if (unit_open == 1)
	{
		volatile uint16_t *d = (volatile uint16_t *) (RX_RING + 16 * rx_at);
		uint16_t status = d[5];

		if ((status & 1) == 0)
		{
			return 0;
		}

		n = d[6];

		if ((status & 0x019E) == 0 && n <= FRAME_MAX)
		{
			memcpy(frame, (const void *) RX_BUFFER(rx_at), n);
		}
		else
		{
			n = 0;
		}

		rx_give(rx_at);
		rx_at = (rx_at + 1) % RX_N;
		geth_wr(GETH_RX_HEAD, (rx_at + RX_N - 1) % RX_N);
	}

	return n;
}
