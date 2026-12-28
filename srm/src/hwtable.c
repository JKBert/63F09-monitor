/* hwtable.c : see hwtable.h.  Plain C, byte by byte : the tests compile it for
   the host.  Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#include "hwtable.h"

#define CRC_AT  16

/* the slots whose block has an interrupt : all but the 7 (ICAP), 11 to 14
   (empty) and 15 (the map).  Its bit in the word of the sources is the number
   of the slot (register 6 of the slot 15). */
#define SLOTS_WITH_IRQ  0x077FUL

static uint32_t
get16(const uint8_t *p)
{
	return ((uint32_t) p[0] << 8) | p[1];
}

static uint32_t
get32(const uint8_t *p)
{
	return (get16(p) << 16) | get16(p + 2);
}

static void
put16(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t) (v >> 8);
	p[1] = (uint8_t) v;
}

static void
put32(uint8_t *p, uint32_t v)
{
	put16(p, v >> 16);
	put16(p + 2, v);
}

/* of the size bytes of t, the field of the CRC taken as 0 */
static uint32_t
crc_of(const uint8_t *t, size_t size)
{
	uint32_t crc = 0xFFFFFFFFUL;
	size_t i;
	unsigned bit;

	for(i = 0; i < size; i++)
	{
		crc ^= (i >= CRC_AT && i < CRC_AT + 4) ? 0 : t[i];

		for(bit = 0; bit < 8; bit++)
		{
			crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xEDB88320UL : 0);
		}
	}

	return ~crc;
}

size_t
hwt_check(const uint8_t *t, size_t max)
{
	uint32_t entry;
	uint32_t count;
	uint32_t total;

	if (max < HWT_HEADER || get32(t) != HWT_MAGIC
			|| get16(t + 4) != HWT_VERSION)
	{
		return 0;
	}

	entry = get16(t + 6);
	count = get32(t + 8);
	total = get32(t + 12);

	/* bounded first : the product cannot overflow */
	if (entry < HWT_ENTRY || entry > HWT_MAX_ENTRY || (entry & 3) != 0
			|| count > HWT_MAX_ENTRIES
			|| total != HWT_HEADER + count * entry || total > max
			|| get32(t + CRC_AT) != crc_of(t, total))
	{
		return 0;
	}

	return total;
}

size_t
hwt_build(const uint8_t *rom, size_t rom_max,
		const uint32_t slot_id[HWT_SLOTS], uint32_t used_type,
		unsigned used_instance, uint8_t *out, size_t room)
{
	size_t size = hwt_check(rom, rom_max);
	uint32_t entry;
	uint32_t count;
	uint32_t slots = 0;
	uint8_t *e;
	size_t i;
	unsigned slot;

	if (size == 0)
	{
		return 0;
	}

	entry = get16(rom + 6);
	count = get32(rom + 8);

	for(slot = 0; slot < HWT_SLOTS; slot++)
	{
		if (slot_id[slot] != 0 && slot_id[slot] != 0xFFFFFFFFUL)
		{
			slots++;
		}
	}

	if (count + slots > HWT_MAX_ENTRIES || room < size
			|| (room - size) / entry < slots)
	{
		return 0;
	}

	for(i = 0; i < size; i++)
	{
		out[i] = rom[i];
	}

	for(i = 0; i < count; i++)
	{
		e = out + HWT_HEADER + i * entry;

		if (e[4] == HWT_BUS_SOC && (get32(e) >> 12) == used_type
				&& e[5] == used_instance)
		{
			put16(e + 6, get16(e + 6) | HWT_USED);
		}
	}

	e = out + size;

	for(slot = 0; slot < HWT_SLOTS; slot++)
	{
		if (slot_id[slot] == 0 || slot_id[slot] == 0xFFFFFFFFUL)
		{
			continue;
		}

		for(i = 0; i < entry; i++)
		{
			e[i] = 0;
		}

		put32(e, slot_id[slot]);
		e[4] = HWT_BUS_COMPANION;
		e[5] = (uint8_t) slot;
		/* the registers of the slot, $E_E0000000 and after */
		put32(e + 8, 0x0000000EUL);
		put32(e + 12, 0x8000UL * slot);
		put32(e + 16, 0x8000UL);

		if ((SLOTS_WITH_IRQ & (1UL << slot)) != 0)
		{
			e[20] = HWT_IRQ_COMPANION;
			e[21] = (uint8_t) slot;
		}

		e += entry;
	}

	size = (size_t) (e - out);
	put32(out + 8, count + slots);
	put32(out + 12, (uint32_t) size);
	put32(out + CRC_AT, crc_of(out, size));
	return size;
}
