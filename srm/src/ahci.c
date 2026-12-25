/* ahci.c : the disks and drives of an AHCI card under the PCIe of the
   companion (63F70).  The card is the device 0 of the bus 1 : no switch.

   The two windows of the PCIe are opened over the DDR4 for one command and
   closed after it : the memory which they hide is never read through them.
   The card is master of the bus only while a command runs, and its port is
   stopped after it : nothing of the console stays reachable by a DMA.
   What the card and the drive answer is not trusted : sizes are checked,
   waits are bounded.
   Copyright (C) 2026 Dr. BERTRAND Joël, Claude */
#include "srm.h"

#define PCIE_REG(r)		REG32(0xE0000000UL + 0x8000UL * 2 + 8 * (r))
#define ID_63F70		0x63F70001UL

#define ECAM_BASE		0x70000000UL	/* bus 0 and bus 1 : 2 MiB */
#define ECAM_LOG2		21
#define MEM_BASE		0x71000000UL	/* the registers of the card */
#define MEM_LOG2		24
#define MEM_PCI			0xE0000000UL	/* where they are on the bus */

#define ROOT			ECAM_BASE
#define CARD			(ECAM_BASE + 0x00100000UL)

#define CLASS_AHCI		0x010601UL
#define TIMEOUT			0x00400000UL
#define PIECE			0x00400000UL	/* bytes of one region (PRDT) */

/* registers of a port */
#define P_CLB			0x00
#define P_CLBU			0x04
#define P_FB			0x08
#define P_FBU			0x0C
#define P_IS			0x10
#define P_IE			0x14
#define P_CMD			0x18
#define P_TFD			0x20
#define P_SIG			0x24
#define P_SSTS			0x28
#define P_SERR			0x30
#define P_CI			0x38

/* in the work area */
#define LIST			(work_area() + WORK_AHCI)
#define FIS				(LIST + 0x400)
#define TABLE			(LIST + 0x800)

static uint32_t abar;			/* for the processor, window open */
static uint32_t ports;			/* implemented */

static uint32_t
swap(uint32_t v)
{
	return (v << 24) | ((v & 0xFF00) << 8) | ((v >> 8) & 0xFF00) | (v >> 24);
}

/* a little endian word, of the card or of a structure of AHCI */
static uint32_t
rd(uint32_t a)
{
	return swap(REG32(a));
}

static void
wr(uint32_t a, uint32_t v)
{
	REG32(a) = swap(v);
}

static void
pcie_wr(unsigned r, uint32_t v)
{
	PCIE_REG(r) = swap(v);
}

static void
pause(void)
{
	volatile uint32_t n;

	for(n = 0; n < 2000; n++)
	{
	}
}

/* 0 : the bits of mask reach value */
static int
await(uint32_t address, uint32_t mask, uint32_t value)
{
	uint32_t n;

	for(n = 0; n < TIMEOUT; n++)
	{
		if ((rd(address) & mask) == value)
		{
			return 0;
		}
	}

	return -1;
}

static void
pcie_close(void)
{
	/* the card is no more master, the windows are closed */
	wr(CARD + 0x04, 0);
	pcie_wr(2, 0);
	iommu_close(IOM_PCIE, IOM_DATA, 0);
	iommu_close(IOM_PCIE, IOM_STATIC, 0);
}

/* The windows, the root port, the card and its BAR.  0 : an AHCI controller
   is there, abar is set and the windows are open. */
static int
pcie_open(void)
{
	uint32_t size;
	uint32_t n;

	/* a halted system keeps its own settings of the PCIe */
	if (console_halted() || link_start() != 0 || swap(PCIE_REG(0)) != ID_63F70)
	{
		return -1;
	}

	pcie_wr(2, 0);
	pcie_wr(6, 1);				/* the link of the PCIe */

	for(n = 0; (swap(PCIE_REG(1)) & 2) == 0; n++)
	{
		if (n == 200)
		{
			return -1;			/* no card */
		}

		pause();
	}

	pcie_wr(8, ECAM_BASE);
	pcie_wr(9, 0);
	pcie_wr(10, ECAM_LOG2);
	pcie_wr(12, MEM_BASE);
	pcie_wr(13, 0);
	pcie_wr(14, MEM_LOG2);
	pcie_wr(15, MEM_PCI);
	pcie_wr(3, 1);				/* secondary bus */
	pcie_wr(4, 1);				/* subordinate bus */
	pcie_wr(2, 3);				/* ECAM and 32 bit memory */

	/* the root port : buses 0, 1, 1 ; its window ; master */
	wr(ROOT + 0x18, 0x00010100UL);
	wr(ROOT + 0x20, 0xE0F0E000UL);
	wr(ROOT + 0x04, 0x06);

	if (rd(CARD) == 0xFFFFFFFFUL || (rd(CARD + 0x08) >> 8) != CLASS_AHCI)
	{
		pcie_close();
		return -1;
	}

	/* BAR5 : memory of 32 bits, of a size which fits in the window */
	wr(CARD + 0x04, 0);
	wr(CARD + 0x24, 0xFFFFFFFFUL);
	size = rd(CARD + 0x24);
	size = ~(size & ~0x0FUL) + 1;

	if ((rd(CARD + 0x24) & 0x07) != 0 || size < 0x180
			|| size > (1UL << MEM_LOG2))
	{
		pcie_close();
		return -1;
	}

	wr(CARD + 0x24, MEM_PCI);
	wr(CARD + 0x04, 0x02);		/* memory, not yet master */
	abar = MEM_BASE;
	wr(abar + 0x04, 0x80000000UL);	/* AHCI mode */
	ports = rd(abar + 0x0C);

	/* the ports whose registers are inside the BAR */
	for(n = 0; n < 32; n++)
	{
		if (0x100 + 0x80 * (n + 1) > size)
		{
			ports &= ~(1UL << n);
		}
	}

	return 0;
}

static uint32_t
port_base(unsigned p)
{
	return abar + 0x100 + 0x80 * p;
}

/* A device with an established link on the port ; its signature, else 0 */
static uint32_t
signature(unsigned p)
{
	if (p >= 32 || (ports & (1UL << p)) == 0
			|| (rd(port_base(p) + P_SSTS) & 0x0F) != 3)
	{
		return 0;
	}

	return rd(port_base(p) + P_SIG);
}

/* The port does not run any more : no list, no FIS received.  0 : done */
static int
port_stop(uint32_t port)
{
	wr(port + P_CMD, rd(port + P_CMD) & ~0x01UL);

	if (await(port + P_CMD, 0x8000, 0) != 0)
	{
		return -1;
	}

	wr(port + P_CMD, rd(port + P_CMD) & ~0x10UL);
	return await(port + P_CMD, 0x4000, 0);
}

/* One command in the slot 0.  cdb : a packet of 12 bytes, else NULL.
   bytes of data at address (at most PIECE), to the drive if out.
   0 : done, *moved bytes. */
static int
command(unsigned p, uint8_t op, const uint8_t *cdb, uint64_t lba,
		uint32_t count, uint32_t address, uint32_t bytes, uint32_t *moved)
{
	volatile uint8_t *t = (volatile uint8_t *) TABLE;
	uint32_t port = port_base(p);
	uint32_t n;
	unsigned i;
	int status = -1;

	if (bytes > PIECE || (bytes & 1) != 0 || (address & 1) != 0
			|| port_stop(port) != 0)
	{
		return -1;
	}

	memset((void *) LIST, 0, 0x900);
	/* the list, the FIS and the table of the command ; then the data */
	iommu_open(IOM_PCIE, IOM_STATIC, LIST, 0x1000,
			IOM_READ | IOM_WRITE, 0);
	iommu_open(IOM_PCIE, IOM_DATA, address, bytes, IOM_WRITE, 0);
	/* FIS : host to device, a command */
	t[0] = 0x27;
	t[1] = 0x80;
	t[2] = op;
	t[3] = (cdb != NULL && bytes != 0) ? 1 : 0;	/* PACKET with DMA */
	t[4] = (uint8_t) lba;
	t[5] = (uint8_t) (lba >> 8);
	t[6] = (uint8_t) (lba >> 16);
	t[7] = 0x40;
	t[8] = (uint8_t) (lba >> 24);
	t[9] = (uint8_t) (lba >> 32);
	t[10] = (uint8_t) (lba >> 40);
	t[12] = (uint8_t) count;
	t[13] = (uint8_t) (count >> 8);

	if (cdb != NULL)
	{
		for(i = 0; i < 12; i++)
		{
			t[0x40 + i] = cdb[i];
		}
	}

	if (bytes != 0)
	{
		wr(TABLE + 0x80, address);
		wr(TABLE + 0x8C, bytes - 1);
	}

	/* header of the slot 0 : FIS of 5 words, ATAPI, one region or none */
	wr(LIST, 5 | (cdb != NULL ? 0x20UL : 0) | ((uint32_t) (bytes != 0) << 16));
	wr(LIST + 8, TABLE);

	wr(port + P_CLB, LIST);
	wr(port + P_CLBU, 0);
	wr(port + P_FB, FIS);
	wr(port + P_FBU, 0);
	wr(port + P_IE, 0);
	wr(port + P_SERR, 0xFFFFFFFFUL);
	wr(port + P_IS, 0xFFFFFFFFUL);
	wr(CARD + 0x04, 0x06);		/* master for this command */
	wr(port + P_CMD, rd(port + P_CMD) | 0x10);

	/* neither busy nor data requested */
	if (await(port + P_TFD, 0x88, 0) == 0)
	{
		wr(port + P_CMD, rd(port + P_CMD) | 0x01);
		wr(port + P_CI, 1);

		for(n = 0; n < TIMEOUT; n++)
		{
			if ((rd(port + P_IS) & (1UL << 30)) != 0)
			{
				break;			/* error of the task file */
			}

			if ((rd(port + P_CI) & 1) == 0)
			{
				status = (rd(port + P_TFD) & 0x01) != 0 ? -1 : 0;
				break;
			}
		}
	}

	if (port_stop(port) != 0)
	{
		status = -1;
	}

	wr(CARD + 0x04, 0x02);

	if (moved != NULL)
	{
		*moved = rd(LIST + 4);
	}

	return status;
}

/* The signature of the port p of the card ; 0 : nothing */
uint32_t
ahci_signature(unsigned p)
{
	uint32_t s;

	if (pcie_open() != 0)
	{
		return 0;
	}

	s = signature(p);
	pcie_close();
	return s;
}

void
ahci_signatures(uint32_t *s, unsigned n)
{
	unsigned p;
	int there = (pcie_open() == 0);

	/* one opening for all the ports : without a card, it waits for the link */
	for(p = 0; p < n; p++)
	{
		s[p] = there ? signature(p) : 0;
	}

	if (there)
	{
		pcie_close();
	}
}

/* IDENTIFY (PACKET) DEVICE to the address.  0 : done */
int
ahci_identify(unsigned p, uint32_t address)
{
	uint32_t s;
	int status = -1;

	if (pcie_open() != 0)
	{
		return -1;
	}

	s = signature(p);

	if (s != 0)
	{
		status = command(p, s == 0xEB140101UL ? 0xA1 : 0xEC, NULL, 0, 0,
				address, 512, NULL);
	}

	pcie_close();
	return status;
}

/* READ DMA EXT : count sectors.  0 : done */
int
ahci_read(unsigned p, uint64_t lba, uint32_t count, uint32_t address)
{
	int status = 0;

	if (pcie_open() != 0)
	{
		return -1;
	}

	while(status == 0 && count > 0)
	{
		uint32_t n = (count > PIECE / 512) ? PIECE / 512 : count;
		uint32_t moved;

		status = command(p, 0x25, NULL, lba, n, address, n * 512, &moved);

		if (moved != n * 512)
		{
			status = -1;
		}

		lba += n;
		count -= n;
		address += n * 512;
	}

	pcie_close();
	return status;
}

/* A packet of 12 bytes, bytes of data from the drive, all of them.
   0 : done */
int
ahci_packet(unsigned p, const uint8_t *cdb, uint32_t bytes, uint32_t address)
{
	uint32_t moved;
	int status;

	if (pcie_open() != 0)
	{
		return -1;
	}

	status = command(p, 0xA0, cdb, 0, 0, address, bytes, &moved);
	pcie_close();
	return (status == 0 && moved == bytes) ? 0 : -1;
}
