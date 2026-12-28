/* kernel.c : the test kernel of boot : prints what it received on the ACIA0,
   polled.
   Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#include "boot.h"

#define ACIA(n)         (*(volatile uint8_t *) (0xFFFEE000UL + (n)))
/* the USB controller of the companion, and the window 2 of its IOMMU (client 8) */
#define USB(r)          (*(volatile uint32_t *) (0xE0040000UL + (r)))
#define IOM_USB_2       (*(volatile uint32_t *) (0xE0050000UL + 8 * 62))
#define IOM_USB_2_HIGH  (*(volatile uint32_t *) (0xE0050004UL + 8 * 62))
#define IOM_USB_3       (*(volatile uint32_t *) (0xE0050000UL + 8 * 63))
#define IOM_USB_3_HIGH  (*(volatile uint32_t *) (0xE0050004UL + 8 * 63))

uint8_t entry_cc;
uint32_t entry_magic;
const struct boot_info *entry_info;

static char zeroed[5000];		/* .bss */
static char initialised[] = "data";

static void
put(char c)
{
	while((ACIA(0) & 0x02) == 0)
	{
	}

	ACIA(1) = (uint8_t) c;
}

static void
text(const char *s)
{
	while(*s != '\0')
	{
		put(*s++);
	}
}

static void
hex(uint32_t v)
{
	int i;

	for(i = 28; i >= 0; i -= 4)
	{
		put("0123456789abcdef"[(v >> i) & 15]);
	}
}

static void
line(const char *name, uint32_t v)
{
	text(name);
	put('=');
	hex(v);
	text("\r\n");
}

static void
string(const char *name, uint32_t s)
{
	text(name);
	text("=[");
	text((const char *) s);
	text("]\r\n");
}

uint32_t call_halt(uint32_t address);
void secondary(void);
extern uint32_t second_count;
extern volatile uint32_t second_x;
extern volatile uint8_t second_ran;

static int
has(const char *s, const char *word)
{
	for(; *s != '\0'; s++)
	{
		unsigned i;

		for(i = 0; word[i] != '\0' && s[i] == word[i]; i++)
		{
		}

		if (word[i] == '\0')
		{
			return 1;
		}
	}

	return 0;
}

/* 1 : the second core is at work */
static uint32_t
second_moves(void)
{
	uint8_t before = *((volatile uint8_t *) &second_count + 3);
	uint32_t n;

	for(n = 0; n < 2000UL; n++)
	{
		if (*((volatile uint8_t *) &second_count + 3) != before)
		{
			return 1;
		}
	}

	return 0;
}

/* the second core, by what the HWRPB says */
static void
start_core(const struct boot_info *b)
{
	uint32_t n;

	second_ran = 0;
	*(volatile uint32_t *) b->smp_start = (uint32_t) secondary;
	*(volatile uint8_t *) 0xFFFEA000UL = 0x03;

	for(n = 0; n < 200000UL && second_ran == 0; n++)
	{
	}

	if (!has((const char *) b->osflags, "halt"))	/* else it goes on : the halt of the console has to stop it */
	{
		*(volatile uint8_t *) 0xFFFEA000UL = 0x01;
	}
	line("countat", (uint32_t) &second_count + 3);
	line("core1", second_ran);
	line("core1x", second_x == (uint32_t) secondary);
}

void
kmain(void)
{
	const struct boot_info *b = entry_info;
	const struct boot_module *m;
	uint32_t i;
	uint32_t k;
	uint32_t sum = 0;

	for(i = 0; i < sizeof zeroed; i++)
	{
		sum |= (uint8_t) zeroed[i];
	}

	text("\r\nKERNEL\r\n");
	line("magic", entry_magic);
	line("cc", entry_cc);
	line("bss", sum);
	string("data", (uint32_t) initialised);
	line("binfo", b->magic);
	line("version", b->version);
	line("memory", b->memory_mb);
	line("cpus", b->cpus);
	line("mhz", b->mhz);
	line("console", b->console);
	string("cmdline", b->cmdline);
	string("osflags", b->osflags);
	string("device", b->device);
	string("file", b->file);
	string("serial", b->serial);
	line("start", b->kernel_start);
	line("end", b->kernel_end);
	line("modules", b->module_count);
	line("free", b->free_from);
	line("info", (uint32_t) b);

	m = (const struct boot_module *) b->modules;

	for(i = 0; i < b->module_count; i++)
	{
		sum = 0;

		for(k = m[i].start; k < m[i].end; k++)
		{
			sum = sum * 31 + *(const uint8_t *) k;
		}

		line("module", m[i].start);
		line("size", m[i].end - m[i].start);
		line("sum", sum);
		string("args", m[i].cmdline);
	}

	line("halt", b->halt);
	line("smp", b->smp_start);
	line("flags", b->flags);
	line("res0", b->reserved[0].start);
	line("res0size", b->reserved[0].size);
	line("res1", b->reserved[1].start);
	line("res1size", b->reserved[1].size);
	line("slot9", b->slot_id[9]);
	line("slot15", b->slot_id[15]);
	line("frame", b->screen_frame);
	line("stride", b->screen_stride);
	line("nor", b->nor_console);
	line("mramvar", b->mram_variables);
	line("hwt", b->version >= 4 ? b->hwtable : 0);
	line("hwtsize", b->version >= 4 ? b->hwtable_size : 0);

	if (b->version >= 4 && b->hwtable != 0)
	{
		const uint32_t *t = (const uint32_t *) b->hwtable;

		line("hwtmagic", t[0]);
		line("hwtcount", t[2]);

		/* identifier, bus and instance, flags, address, interrupt */
		for(i = 0; i < t[2] && i < 128; i++)
		{
			const uint32_t *e = t + 6 + 8 * i;

			text("entry ");
			hex(e[0]);
			text(" ");
			hex(e[1]);
			text(" ");
			hex(e[2]);
			text(" ");
			hex(e[3]);
			text(" ");
			hex(e[5]);
			text("\r\n");
		}
	}

	if (has((const char *) b->osflags, "smp"))
	{
		start_core(b);
	}

	/* a USB of its own, which the halted console borrows and gives back */
	if (has((const char *) b->osflags, "usb"))
	{
		line("usbrun", USB(0x10) & 1);	/* the console has stopped it */
		USB(0x20) = 5;				/* CTRLDSSEGMENT */
		USB(0x24) = 0x01234000UL;	/* PERIODICBASE */
		USB(0x28) = 0x01235660UL;	/* ASYNCADDR */
		USB(0x18) = 0x15;			/* USBINTR */
		IOM_USB_2 = 0x00012345UL;	/* a window */
		IOM_USB_2_HIGH = 0xE0012345UL;
		IOM_USB_3 = 0x00005678UL;
		IOM_USB_3_HIGH = 0xE0005678UL;
	}

	if (has((const char *) b->osflags, "reboot") && b->version >= 3)
	{
		text("REBOOT\r\n");
		call_halt(b->reboot);	/* does not come back */
		text("NOT REBOOTED\r\n");
	}

	if (has((const char *) b->osflags, "halt"))
	{
		line("lost", call_halt(b->halt));
		line("moves", second_moves());
		line("lost2", call_halt(b->halt));	/* a second time */
		text("RESUMED\r\n");
	}

	if (has((const char *) b->osflags, "usb"))
	{
		line("usbcmd", USB(0x10));
		line("usbintr", USB(0x18));
		line("usbseg", USB(0x20));
		line("usbper", USB(0x24));
		line("usbasync", USB(0x28));
		line("usbctrl", USB(0x60));
		line("iom", IOM_USB_2);
		line("iomhigh", IOM_USB_2_HIGH);
		line("iomdata", IOM_USB_3);
		line("iomdatahigh", IOM_USB_3_HIGH);
	}

	text("END\r\n");
}
