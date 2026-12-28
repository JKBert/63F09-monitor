/* boot.h : what the SRM console gives to the system it boots. Copyright (C)
   2026 Dr. BERTRAND Joel, Claude

   At the entry of the kernel : Q = BOOT_MAGIC, X = address of the struct
   boot_info, 32-bit mode of the console, MMU off, IRQ, FIRQ and EIRQ masked,
   CPU 0 only. S is the stack of the console : the kernel loads its own first.
   Every number is big endian, every address a physical address of the DDR4 ;
   strings end with a zero. */
#ifndef BOOT_H
#define BOOT_H

#include <stdint.h>

#define BOOT_MAGIC          0x63F09B00UL
#define BOOT_VERSION        4

#define BOOT_FPU_SHARED     0x01	/* flags */
#define BOOT_COMPANION      0x02	/* the link to the companion is up */
#define BOOT_HAS_SCREEN     0x04	/* a screen answers (EDID) */
#define BOOT_HAS_KEYBOARD   0x08	/* a PS/2 keyboard answers */

#define BOOT_RESERVED       4
#define BOOT_SLOTS          16

#define BOOT_ACIA0          0	/* console */
#define BOOT_ACIA1          1
#define BOOT_SCREEN         2

struct boot_module
{
	/* end : the first byte after it */
	uint32_t start;
	uint32_t end;
	uint32_t cmdline;			/* its path, then its arguments */
	uint32_t reserved;
};

struct boot_region
{
	/* 0, 0 : unused entry */
	uint32_t start;
	uint32_t size;
};

/* The HWRPB of this machine.

   halt : JSR to this address gives the machine to the console, which prompts ;
   "continue" returns after the JSR with every register as it was. The console
   stops the other cores itself (register 0 of the BAC) and starts them again
   on "continue". Before : MMU off, 32-bit mode as received, supervisor, a
   stack, IRQ, FIRQ and EIRQ masked, no transfer of the disks in progress (the USB ones
   included : no command of the bulk only transport without its status).  After :
   EIRQ are still masked, and the system sets again the devices it uses (ACIA0,
   screen, keyboard, disks) : the console has used them.  On every USB disk it
   does the reset recovery (Bulk-Only Mass Storage Reset, then
   CLEAR_FEATURE(ENDPOINT_HALT) on both endpoints) : the data toggles have
   changed if the console has read it. The reserved regions
   must not have been written.

   smp_start : every core starts from the reset vector, in the monitor ; a core
   other than 0 goes to the address written here (physical, 32 bits), with X =
   that address, MD = $39, no stack, every interrupt masked. Write it, then set
   the bit of the core in the register 0 of the BAC. One core at a time. 0 : the
   monitor does not do this. */
struct boot_info
{
	uint32_t magic;
	uint32_t version;
	/* of this block, with the table and the strings which follow it */
	uint32_t size;
	uint32_t memory_mb;			/* DDR4 ; 0 : unknown */
	uint32_t cpus;
	uint32_t mhz;
	uint32_t flags;
	uint32_t console;
	uint32_t bauddiv;
	uint32_t cmdline;			/* the arguments of the kernel */
	uint32_t osflags;			/* boot_osflags, or boot -flags */
	/* where it was booted from */
	uint32_t device;
	uint32_t file;
	uint32_t serial;			/* serial number of the board */
	/* lowest and first byte after the highest segment */
	uint32_t kernel_start;
	uint32_t kernel_end;
	uint32_t module_count;
	uint32_t modules;			/* address of the table of struct boot_module */
	/* first byte after the kernel, the modules and this block */
	uint32_t free_from;
	/* 6 bytes used */
	uint8_t mac_soc[8];
	uint8_t mac_cmp[8];
	uint32_t halt;
	uint32_t smp_start;
	/* [0] internal RAM (monitor, console), [1] buffers of the console */
	struct boot_region reserved[BOOT_RESERVED];
	/* register 0 of each slot of the companion ; $FFFFFFFF : no block, or no
	   link */
	uint32_t slot_id[BOOT_SLOTS];
	/* 0 : the console is not on the screen ; 24 bits by pixel */
	uint32_t screen_frame;
	uint32_t screen_registers;
	uint32_t screen_width;
	uint32_t screen_height;
	uint32_t screen_stride;
	/* base of the NOR chip of the running console */
	uint32_t nor_console;
	/* address of the variables in the MRAM ("CNS1") */
	uint32_t mram_variables;
	/* version 3. JSR or JMP to this address boots the same system again :
	   same device, file and flags. Same conditions as halt, it does not come
	   back. The SoC is reset, so that every core starts again from nothing. */
	uint32_t reboot;
	/* version 4. The table of the hardware (hwtable.h, SPEC_HWTABLE.md), in
	   this block ; 0, 0 : none.  The system copies it and checks it. */
	uint32_t hwtable;
	uint32_t hwtable_size;
};

#endif
