/* boot.h : what the SRM console gives to the system it boots.  Copyright (C) 2026 Dr. BERTRAND Joel, Claude

   At the entry of the kernel : Q = BOOT_MAGIC, X = address of the struct boot_info, 32-bit mode of the console, MMU off, IRQ,
   FIRQ and EIRQ masked, CPU 0 only.  S is the stack of the console : the kernel loads its own first.  Every number is big endian,
   every address a physical address of the DDR4 ; strings end with a zero. */
#ifndef BOOT_H
#define BOOT_H

#include <stdint.h>

#define BOOT_MAGIC          0x63F09B00UL
#define BOOT_VERSION        1

#define BOOT_FPU_SHARED     0x01                /* flags */
#define BOOT_COMPANION      0x02                /* the link to the companion is up */

#define BOOT_ACIA0          0                   /* console */
#define BOOT_ACIA1          1
#define BOOT_SCREEN         2

struct boot_module
{
    uint32_t    start, end;                     /* end : the first byte after it */
    uint32_t    cmdline;                        /* its path, then its arguments */
    uint32_t    reserved;
};

struct boot_info
{
    uint32_t    magic, version;
    uint32_t    size;                           /* of this block, with the table and the strings which follow it */
    uint32_t    memory_mb;                      /* DDR4 ; 0 : unknown */
    uint32_t    cpus, mhz, flags;
    uint32_t    console, bauddiv;
    uint32_t    cmdline;                        /* the arguments of the kernel */
    uint32_t    osflags;                        /* boot_osflags, or boot -flags */
    uint32_t    device, file;                   /* where it was booted from */
    uint32_t    serial;                         /* serial number of the board */
    uint32_t    kernel_start, kernel_end;       /* lowest and first byte after the highest segment */
    uint32_t    module_count;
    uint32_t    modules;                        /* address of the table of struct boot_module */
    uint32_t    free_from;                      /* first byte after the kernel, the modules and this block */
    uint8_t     mac_soc[8], mac_cmp[8];         /* 6 bytes used */
};

#endif
