/* srm.h : SRM console of the 63F09. Copyright (C) 2026 Dr. BERTRAND Joel,
   Claude */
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
	uint8_t version;
	uint8_t console;			/* 'A' or 'B' */
	uint16_t bauddiv;
	uint32_t chip;
	uint32_t chip_size;
	uint32_t entry;
	uint32_t monitor_ram;
	uint8_t flags;
	uint8_t mram_select;
	uint16_t zone;				/* parameters of this console in the MRAM */
	uint16_t zone_size;
	uint16_t video_width;
	uint16_t video_height;
	uint8_t font;
};

extern const struct info *info;

/* services of the monitor (crt0.s) */
void mon_putc(int c);
char mon_getc(void);
int mon_kbhit(void);
void mon_monitor(void);

/* io.c */
void put_char(char c);
unsigned utf8_next(const uint8_t *s, unsigned n, uint32_t *code);
/* %s %c %d %u %x, width, 0 ; l for 32 bits is implied (int has 32 bits) */
void print(const char *format, ...);
int parse_seconds(const char *v);		/* 0 to 600, else -1 */
int interrupted(void);			/* Ctrl-C typed */
int get_line(char *line, int size);	/* 0 : Ctrl-C */
int parse_hex(const char *s, uint64_t *v);	/* 0 : done */
int parse_dec(const char *s, unsigned *v);

#define VERSION     "0.1"

/* banner.c */
void banner(void);

/* gfx.c */
void gfx_logo(void);			/* at the top left, with a border */
void gfx_beside_logo(void);		/* the next text on the right of the logo */
void gfx_below_logo(void);
int gfx_open(uint16_t video_width, uint16_t video_height, unsigned font);
/* the screen as set */
void gfx_describe(uint32_t *width, uint32_t *height, uint32_t *stride);
void gfx_putc(char c);
unsigned gfx_columns(void);
unsigned console_width(void);	/* characters in a line */
int screen_present(void);		/* an EDID is read */

/* kbd.c : PS/2 keyboard of the SoC */
void kbd_open(const char *layout);
int kbd_getc(void);				/* -1 : nothing */
/* keeps what is typed while the console works */
void kbd_poll(void);
int kbd_ctrlc(void);
int kbd_present(void);

/* main.c */
void halted_console(void);		/* the prompt until continue */

/* serial.c : the ACIA1 on its outside port (the ACIA0 is the one of the
   monitor) */
void acia1_open(void);
void acia1_putc(char c);
int acia1_getc(void);			/* -1 : nothing */
void acia0_open(void);			/* the ACIA0 polled, for a halted system */
void acia0_putc(char c);
int acia0_getc(void);

/* io.c : the console is the serial line or the screen and the keyboard */
void console_select(void);		/* from the variable console */
int console_halted(void);		/* a system is stopped */
void console_halt(void);
void console_continue(void);
int console_graphics(void);
int console_on_acia0(void);		/* 1 : what the monitor says is seen */
void console_resume(void);		/* after the monitor */
char console_getc(void);

/* nvram.c : MRAM and variables */
const char *get_variable(const char *name);	/* a variable of the console */
void board_serial(char *s);		/* 17 bytes ; empty : not set */
void board_mac(unsigned which, uint8_t *mac);	/* 0 : SoC, 1 : companion */
/* set video, set font_size */
void board_display(uint16_t *width, uint16_t *height, unsigned *font);
uint32_t crc32(const void *p, size_t n);
/* 0 : done ; value NULL : cleared */
int set_variable(const char *name, const char *value);
int show_variable(const char *name);	/* name NULL : all ; 0 : done */

/* flash.c */
/* flash [device] file : the other NOR */
void flash_console(int argc, char **argv);

/* rtc.c */
void show_date(void);
uint8_t rtc_seconds(void);		/* the register, BCD */
int set_date(const char *day, const char *time);

/* mem.c */
void examine(int argc, char **argv);
void deposit(int argc, char **argv);
void test_memory(int argc, char **argv);

/* The buffers of the console in the DDR4 : 4 MiB at the top of what the CPU
   reaches, or at 2 MiB when the size is unknown */
#define WORK_SIZE       0x00400000UL
/* sectors of IDENTIFY and of the partition tables */
#define WORK_SATA       0x00000000UL
#define WORK_FS         0x00010000UL	/* file systems (fs.h) */
#define WORK_CONFIG     0x00180000UL	/* boot : the list of files */
#define WORK_HEAD       0x00190000UL	/* boot : the start of the kernel */
#define WORK_FLASH      0x00200000UL	/* flash : the file */
#define WORK_NET        0x00300000UL	/* network : rings and frames, 64 KiB */
#define WORK_AHCI       0x00310000UL	/* command of the AHCI card */
/* lists of the USB, 8 KiB, aligned on 4 KiB */
#define WORK_USB        0x00320000UL

uint32_t work_area(void);

/* iommu.c : the windows of the DMA of the companion */
#define IOM_CLIENTS     8
#define IOM_WINDOWS     4
/* the clients */
#define IOM_SATA(p)     (1 + (p))	/* ports 0 to 3 */
#define IOM_PCIE        6
#define IOM_ETHERNET    7
#define IOM_USB         8
/* the windows of the console : the structures of a driver, a transfer */
#define IOM_STATIC      2
#define IOM_DATA        3
/* rights of the device */
#define IOM_READ        (1UL << 29)
#define IOM_WRITE       (1UL << 30)

struct iom_window
{
	uint32_t first;
	uint32_t last;
};

void iommu_open(unsigned client, unsigned window, uint32_t address,
		uint32_t bytes, uint32_t rights, struct iom_window *saved);
void iommu_close(unsigned client, unsigned window,
		const struct iom_window *saved);
void iommu_close_all(void);

/* ahci.c : the card under the PCIe */
#define AHCI_PORTS      8
uint32_t ahci_signature(unsigned p);	/* 0 : nothing */
/* the signatures of the ports 0 to n - 1, with one opening of the card */
void ahci_signatures(uint32_t *s, unsigned n);
int ahci_identify(unsigned p, uint32_t address);
int ahci_read(unsigned p, uint64_t lba, uint32_t count, uint32_t address);
int ahci_packet(unsigned p, const uint8_t *cdb, uint32_t bytes,
		uint32_t address);

/* usb.c */
int usb_start(void);			/* 0 : running */
void usb_close(void);			/* no more DMA */
void usb_rescan(void);
int usb_keyboard(void);			/* 1 : there is one */
void usb_keyboard_poll(void);
int usb_disk_open(unsigned port, uint64_t *sectors);
int usb_disk_name(unsigned port, char *name);	/* 25 bytes */
int usb_disk_read(unsigned port, uint64_t lba, uint32_t count,
		uint32_t address);
/* kbd.c : a key of a USB keyboard */
void kbd_usage(uint8_t usage, uint8_t modifiers);

/* boot.c */
/* boot [device] [-file path] [-flags f] */
void boot_command(int argc, char **argv);

/* crt0.s */
void reboot_entry(void);
void rebooted_console(void);		/* called by reboot_entry (crt0.s) */
void boot_save_request(void);		/* what was booted, for the reboot */
void boot_again(const char *request);
void halt_entry(void);			/* for the system which was booted : boot.h */
void enter_kernel(uint32_t entry, const void *information, uint32_t magic)
		__attribute__((noreturn));

/* dev.c */
int link_start(void);			/* 0 : up */
int link_up(void);
/* DDR4 of the companion in MB, from the SPD ; 0 : unknown */
unsigned memory_size(void);
void show_devices(void);
void show_config(void);

#define BUS_SATA        0
#define BUS_AHCI        1
#define BUS_USB         2

struct disk
{
	unsigned port;
	int optical;				/* a CD or a DVD drive (ATAPI) */
	/* BUS_SATA, BUS_AHCI (card under the PCIe), BUS_USB */
	int bus;
	/* of 512 bytes */
	uint64_t start;
	uint64_t sectors;
};

/* "dka0", "dka0.1" ; 0 : done */
int disk_open(const char *name, struct disk *d);
/* to the DDR4 ; 0 : done */
int disk_read(const struct disk *d, uint64_t lba, unsigned count,
		uint32_t address);

/* fs.c : the files of a disk */
void list_files(int argc, char **argv);	/* ls [device] [path] */
void type_file(int argc, char **argv);	/* cat [device] path */
/* 0 : done */
int load_file(int argc, char **argv, uint32_t address, uint32_t max,
		uint32_t *length, const char *usage);

#endif
