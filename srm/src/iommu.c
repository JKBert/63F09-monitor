/* Windows of the IOMMU of the companion (63F68, slot 10) : no DMA passes
   outside of them, and all are closed after a reset.
   Copyright (C) 2026 Dr. BERTRAND Joel, Claude

   The console uses the windows 2 and 3 of a client, so that the windows 0 and 1
   of a halted system are left alone, and it puts back what it has found : the
   drivers of the console still work after a halt. */
#include "srm.h"

#define IOM(r)			REG32(0xE0050000UL + 8 * (r))
#define IOM_HIGH(r)		REG32(0xE0050004UL + 8 * (r))
#define IOM_ID			0x63F68001UL

#define IOM_STATUS		2
#define IOM_FIRST		3
#define IOM_APPLIED		5
#define IOM_WINDOW(c, w)	(32 + 4 * ((c) - 1) + (w))

#define IOM_OPEN		(1UL << 31)
#define IOM_TIMEOUT		0x00100000UL

static uint32_t
swap(uint32_t v)
{
	return (v << 24) | ((v & 0xFF00) << 8) | ((v >> 8) & 0xFF00) | (v >> 24);
}

/* An older companion has no IOMMU : the slot reads as ones. */
static int
present(void)
{
	return link_up() && swap(IOM(0)) == IOM_ID;
}

/* Close a window and wait : no new line passes afterwards. */
static void
close_window(unsigned client, unsigned window)
{
	uint32_t n;

	IOM_HIGH(IOM_WINDOW(client, window)) = 0;

	for(n = 0; n < IOM_TIMEOUT; n++)
	{
		if ((swap(IOM(IOM_APPLIED)) & (1UL << (client - 1))) != 0)
		{
			return;
		}
	}

	print("iommu: a window of the client %u does not close\n", client);
}

/* The pages of the bytes at address, with the rights IOM_READ and IOM_WRITE
   (of the device).  saved, when not null, gets the previous window. */
void
iommu_open(unsigned client, unsigned window, uint32_t address, uint32_t bytes,
		uint32_t rights, struct iom_window *saved)
{
	unsigned r = IOM_WINDOW(client, window);

	if (!present())
	{
		return;
	}

	if (saved != 0)
	{
		saved->first = swap(IOM(r));
		saved->last = swap(IOM_HIGH(r));
	}

	close_window(client, window);

	/* nothing to transfer, or beyond the addresses : left closed */
	if (bytes == 0 || bytes - 1 > 0xFFFFFFFFUL - address)
	{
		return;
	}

	IOM(r) = swap(address >> 12);
	IOM_HIGH(r) = swap(((address + bytes - 1) >> 12) | rights | IOM_OPEN);
}

/* Close the window ; saved, when not null, is put back. */
void
iommu_close(unsigned client, unsigned window, const struct iom_window *saved)
{
	unsigned r = IOM_WINDOW(client, window);
	uint32_t status;

	if (!present())
	{
		return;
	}

	close_window(client, window);
	status = swap(IOM(IOM_STATUS));

	/* a refusal during a halt belongs to the system : it stays */
	if ((status & 1) != 0 && !console_halted())
	{
		uint32_t first = swap(IOM(IOM_FIRST));

		print("iommu: DMA refused, client %u, address %08X\n",
				(unsigned) ((first >> 24) & 0x0F),
				(unsigned) ((first & 0x00FFFFFFUL) << 12));
		IOM(IOM_STATUS) = swap(1);
	}

	if (saved != 0 && (saved->last & IOM_OPEN) != 0)
	{
		IOM(r) = swap(saved->first);
		IOM_HIGH(r) = swap(saved->last);
	}
}

/* Before a system is started : no device reaches the memory. */
void
iommu_close_all(void)
{
	unsigned c;
	unsigned w;

	if (!present())
	{
		return;
	}

	for(c = 1; c <= IOM_CLIENTS; c++)
	{
		for(w = 0; w < IOM_WINDOWS; w++)
		{
			IOM_HIGH(IOM_WINDOW(c, w)) = 0;
		}
	}

	IOM(IOM_STATUS) = swap(1);
}
