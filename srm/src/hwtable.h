/* hwtable.h : the table of the hardware (SPEC_HWTABLE.md).  Copyright (C)
   2026 Dr. BERTRAND Joel, Claude

   Everything is big endian.  A header of 24 bytes : magic "HWT1", version and
   size of an entry (16 bits each), number of entries, total size, CRC-32
   (IEEE, this field taken as 0), 0.  An entry of 32 bytes : identifier (type
   in bits 31-12, version in 11-0), bus, instance, flags (16 bits), physical
   address (64 bits, 36 used), size, kind and number of the interrupt, 0 (16
   bits), clock in Hz, second window of registers (0 : none). */
#ifndef HWTABLE_H
#define HWTABLE_H

#include <stddef.h>
#include <stdint.h>

#define HWT_MAGIC           0x48575431UL
#define HWT_VERSION         1
#define HWT_HEADER          24
#define HWT_ENTRY           32
#define HWT_MAX_ENTRIES     128
#define HWT_MAX_ENTRY       256
#define HWT_SLOTS           16

#define HWT_BUS_SOC         0
#define HWT_BUS_COMPANION   1	/* instance : the slot */

#define HWT_USED            0x0001	/* flags : used by the console */

#define HWT_IRQ_NONE        0
#define HWT_IRQ_EIRQ        1	/* a line of the SoC */
#define HWT_IRQ_COMPANION   2	/* a source of the interrupt of the companion */

/* the total size of the table at t, of at most max bytes ; 0 : it is not one.
   Nothing past max is read. */
size_t hwt_check(const uint8_t *t, size_t max);

/* the table for the system, written at out (room bytes) : the one of the ROM,
   then one entry for each slot of the companion whose register 0 is neither 0
   nor $FFFFFFFF.  The entry of the SoC of type used_type and instance
   used_instance is marked HWT_USED.  Returns its size ; 0 : the table of the
   ROM is not one, or there is no room. */
size_t hwt_build(const uint8_t *rom, size_t rom_max,
		const uint32_t slot_id[HWT_SLOTS], uint32_t used_type,
		unsigned used_instance, uint8_t *out, size_t room);

#endif
