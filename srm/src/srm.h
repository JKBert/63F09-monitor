/* srm.h : SRM console of the 63F09.  Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#ifndef SRM_H
#define SRM_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define REG8(a)         (*(volatile uint8_t *) (a))
#define REG32(a)        (*(volatile uint32_t *) (a))

/* Information block of the monitor */
struct info
{
    uint8_t     version;
    uint8_t     console;            /* 'A' or 'B' */
    uint16_t    bauddiv;
    uint32_t    chip;
    uint32_t    chip_size;
    uint32_t    entry;
    uint32_t    monitor_ram;
    uint8_t     flags;
    uint8_t     mram_select;
    uint16_t    zone;               /* parameters of this console in the MRAM */
    uint16_t    zone_size;
    uint16_t    video_width;
    uint16_t    video_height;
    uint8_t     font;
};

extern const struct info *info;

/* services of the monitor (crt0.s) */
void mon_putc(int c);
char mon_getc(void);
int mon_kbhit(void);
void mon_monitor(void);

/* io.c */
void put_char(char c);
void print(const char *format, ...);        /* %s %c %d %u %x, width, 0 ; l for 32 bits is implied (int has 32 bits) */
int interrupted(void);                      /* Ctrl-C typed */
int get_line(char *line, int size);         /* 0 : Ctrl-C */
int parse_hex(const char *s, uint64_t *v);  /* 0 : done */
int parse_dec(const char *s, unsigned *v);

#define VERSION     "0.1"

/* banner.c */
void banner(void);

/* gfx.c */
void gfx_logo(void);                        /* at the top left, with a border */
void gfx_beside_logo(void);                 /* the next text on the right of the logo */
void gfx_below_logo(void);
int gfx_open(uint16_t video_width, uint16_t video_height, unsigned font);
void gfx_describe(uint32_t *width, uint32_t *height, uint32_t *stride);     /* the screen as set */
void gfx_putc(char c);
int screen_present(void);                   /* an EDID is read */

/* kbd.c : PS/2 keyboard of the SoC */
void kbd_open(int french);
int kbd_getc(void);                         /* -1 : nothing */
void kbd_poll(void);                        /* keeps what is typed while the console works */
int kbd_ctrlc(void);
int kbd_present(void);

/* main.c */
void halted_console(void);                  /* the prompt until continue */

/* serial.c : the ACIA1 on its outside port (the ACIA0 is the one of the monitor) */
void acia1_open(void);
void acia1_putc(char c);
int acia1_getc(void);                       /* -1 : nothing */
void acia0_open(void);                      /* the ACIA0 polled, for a halted system */
void acia0_putc(char c);
int acia0_getc(void);

/* io.c : the console is the serial line or the screen and the keyboard */
void console_select(void);                  /* from the variable console */
int console_halted(void);                   /* a system is stopped */
void console_halt(void);
void console_continue(void);
int console_graphics(void);
int console_on_acia0(void);                 /* 1 : what the monitor says is seen */
void console_resume(void);                  /* after the monitor */
char console_getc(void);

/* nvram.c : MRAM and variables */
const char *get_variable(const char *name); /* a variable of the console */
void board_serial(char *s);                                             /* 17 bytes ; empty : not set */
void board_mac(unsigned which, uint8_t *mac);                           /* 0 : SoC, 1 : companion */
void board_display(uint16_t *width, uint16_t *height, unsigned *font);  /* set video, set font_size */
uint32_t crc32(const void *p, size_t n);
int set_variable(const char *name, const char *value);      /* 0 : done ; value NULL : cleared */
int show_variable(const char *name);                        /* name NULL : all ; 0 : done */

/* flash.c */
void flash_console(int argc, char **argv);   /* flash [device] file : the other NOR */

/* rtc.c */
void show_date(void);
uint8_t rtc_seconds(void);                  /* the register, BCD */
int set_date(const char *day, const char *time);

/* mem.c */
void examine(int argc, char **argv);
void deposit(int argc, char **argv);
void test_memory(int argc, char **argv);

/* The buffers of the console in the DDR4 : 4 MiB at the top of what the CPU reaches, or at 2 MiB when the size is unknown */
#define WORK_SIZE       0x00400000UL
#define WORK_SATA       0x00000000UL        /* sectors of IDENTIFY and of the partition tables */
#define WORK_FS         0x00010000UL        /* file systems (fs.h) */
#define WORK_CONFIG     0x00180000UL        /* boot : the list of files */
#define WORK_HEAD       0x00190000UL        /* boot : the start of the kernel */
#define WORK_FLASH      0x00200000UL        /* flash : the file */

uint32_t work_area(void);

/* boot.c */
void boot_command(int argc, char **argv);   /* boot [device] [-file path] [-flags f] */

/* crt0.s */
void halt_entry(void);                      /* for the system which was booted : boot.h */
void enter_kernel(uint32_t entry, const void *information, uint32_t magic) __attribute__((noreturn));

/* dev.c */
int link_start(void);                       /* 0 : up */
int link_up(void);
unsigned memory_size(void);                 /* DDR4 of the companion in MB, from the SPD ; 0 : unknown */
void show_devices(void);
void show_config(void);

struct disk
{
    unsigned    port;
    uint64_t    start, sectors;     /* of 512 bytes */
};

int disk_open(const char *name, struct disk *d);                                        /* "dka0", "dka0.1" ; 0 : done */
int disk_read(const struct disk *d, uint64_t lba, unsigned count, uint32_t address);    /* to the DDR4 ; 0 : done */

/* fs.c : the files of a disk */
void list_files(int argc, char **argv);     /* ls [device] [path] */
void type_file(int argc, char **argv);      /* cat [device] path */
int load_file(int argc, char **argv, uint32_t address, uint32_t max, uint32_t *length, const char *usage);  /* 0 : done */

#endif
