/* boot.c : boot [device] [-file path] [-flags f]. The file is a kernel (ELF32),
   or a text which names one kernel and modules :
       kernel /boot/kernel  arguments
       module /boot/initrd  arguments
   Every file is found and every address checked before anything is loaded. What
   the kernel receives : boot.h.
   Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#include "net.h"
#include "boot.h"
#include "hwtable.h"

#define BAC(n)          REG8(0xFFFEA000 + (n))

#define CONFIG          (work_area() + WORK_CONFIG)	/* the text, 4 KiB */
/* the first 4 KiB of the kernel */
#define HEAD            (work_area() + WORK_HEAD)
#define CONFIG_MAX      4095
#define MODULES         16
#define SEGMENTS        16
#define PAGE            4096UL
/* the information block with its table and its strings, at most */
#define INFO_SIZE       (2 * PAGE)
#define EM_M6809        0xF509

struct item
{
	const char *path;
	const char *args;
	struct node node;
	uint32_t start;
};

struct segment
{
	uint32_t offset;
	uint32_t address;
	uint32_t filesz;
	uint32_t memsz;
};

static struct item kernel;
static struct item module[MODULES];
static unsigned modules;
static unsigned segments;
static struct segment segment[SEGMENTS];
static uint32_t entry;
static uint32_t limit;

static uint32_t
be32(const uint8_t *p)
{
	return ((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16) | ((uint32_t) p[2]
			<< 8) | p[3];
}

static unsigned
be16(const uint8_t *p)
{
	return (unsigned) ((p[0] << 8) | p[1]);
}

/* 1 : [address, address + size) is in the DDR4 and leaves the buffers of the
   console alone */
static int
usable(uint32_t address, uint32_t size)
{
	uint32_t work = work_area();

	if (address > limit || size > limit - address)
	{
		return 0;
	}

	if (!net_memory_free(address, size))	/* a file of the network is there */
	{
		return 0;
	}

	return address + size <= work || address >= work + WORK_SIZE;
}

/* ------------------------------------------------------------------ the data
   of a file into memory */
struct sink
{
	uint32_t at;				/* in the file */
	uint32_t to;				/* module : address ; head : size wanted */
	uint32_t max;				/* module : bytes at to */
};

static int
to_module(const uint8_t *data, unsigned n, void *context)
{
	struct sink *s = context;

	if (n > s->max - s->at)		/* never more than the size which was checked */
	{
		return 1;
	}

	memcpy((void *) (s->to + s->at), data, n);
	s->at += n;
	return interrupted();
}

static int
to_head(const uint8_t *data, unsigned n, void *context)
{
	struct sink *s = context;

	if (n > s->to - s->at)
	{
		n = (unsigned) (s->to - s->at);
	}

	memcpy((void *) (HEAD + s->at), data, n);
	s->at += n;
	return s->at >= s->to;
}

/* each byte of the file goes to the segments which hold it */
static int
to_segments(const uint8_t *data, unsigned n, void *context)
{
	struct sink *s = context;
	unsigned i;

	for(i = 0; i < segments; i++)
	{
		const struct segment *g = &segment[i];
		uint32_t from = s->at > g->offset ? s->at : g->offset;
		uint32_t end = g->offset + g->filesz;
		uint32_t to = s->at + n < end ? s->at + n : end;

		if (from < to)
		{
			memcpy((void *) (g->address + (from - g->offset)),
					data + (from - s->at), to - from);
		}
	}

	s->at += n;
	return interrupted();
}

/* ------------------------------------------------------------------ the ELF of
   the kernel */
static const char *
read_elf(const struct filesystem *fs)
{
	const uint8_t *h = (const uint8_t *) HEAD;
	struct sink s = { 0, 0, 0 };
	uint32_t phoff;
	uint32_t size = (uint32_t) kernel.node.size;
	uint32_t start = 0xFFFFFFFFUL;
	unsigned i;
	unsigned count;
	unsigned each;
	unsigned inside = 0;

	s.to = size < PAGE ? size : PAGE;

	if (size < 52 || fs->read(&kernel.node, to_head, &s) < 0 || s.at < s.to)
	{
		return "cannot be read";
	}

	if (memcmp(h, "\177ELF", 4) != 0 || h[4] != 1 || h[5] != 2 ||
			be16(h + 16) != 2 || be16(h + 18) != EM_M6809)
	{
		return "not an executable ELF of the 63F09";
	}

	entry = be32(h + 24);
	phoff = be32(h + 28);
	each = be16(h + 42);
	count = be16(h + 44);

	if (each < 32 || count == 0 || count > 64 || phoff > s.at ||
			(uint32_t) each * count > s.at - phoff)
	{
		return "program headers not understood";
	}

	segments = 0;

	for(i = 0; i < count; i++)
	{
		const uint8_t *p = h + phoff + i * each;
		struct segment *g;

		if (be32(p) != 1 || be32(p + 20) == 0)	/* PT_LOAD */
		{
			continue;
		}

		if (segments == SEGMENTS)
		{
			return "too many segments";
		}

		g = &segment[segments++];
		g->offset = be32(p + 4);
		g->address = be32(p + 12);
		g->filesz = be32(p + 16);
		g->memsz = be32(p + 20);

		if (g->filesz > g->memsz || g->offset > size ||
				g->filesz > size - g->offset)
		{
			return "a segment is not complete";
		}

		if (!usable(g->address, g->memsz))
		{
			print("segment at %x, %u bytes\n", g->address, g->memsz);
			return "outside the DDR4, or over the buffers of the console";
		}

		inside |= (entry >= g->address && entry - g->address < g->memsz);
		start = g->address < start ? g->address : start;
	}

	if (!inside)
	{
		return "the entry is in no segment";
	}

	kernel.start = start;
	return 0;
}

/* ------------------------------------------------------------------ the list
   of the files */
static char *
word(char **p)
{
	char *w;
	char *to;
	int quoted = 0;

	while(**p == ' ' || **p == '\t')
	{
		(*p)++;
	}

	w = to = *p;

	while(**p != '\0' && (quoted || (**p != ' ' && **p != '\t')))
	{
		if (**p == '"')
		{
			quoted = !quoted;
			(*p)++;
		}
		else
		{
			*to++ = *(*p)++;
		}
	}

	if (**p != '\0')
	{
		(*p)++;
	}

	*to = '\0';

	while(**p == ' ' || **p == '\t')
	{
		(*p)++;
	}

	return w;
}

static const char *
read_config(char *text)
{
	char *line = text;

	kernel.path = 0;
	modules = 0;

	while(*line != '\0')
	{
		char *end = line;
		char *p = line;
		char *key;

		while(*end != '\0' && *end != '\n')
		{
			end++;
		}

		if (*end == '\n')
		{
			*end++ = '\0';
		}

		line = end;

		if (end - p > 1 && *(end - 2) == '\r')
		{
			*(end - 2) = '\0';
		}

		key = word(&p);

		if (*key == '\0' || *key == '#')
		{
			continue;
		}

		if (strcmp(key, "kernel") == 0 && kernel.path == 0)
		{
			kernel.path = word(&p);
			kernel.args = p;
		}
		else if (strcmp(key, "module") == 0 && modules < MODULES)
		{
			module[modules].path = word(&p);
			module[modules].args = p;
			modules++;
		}
		else
		{
			return "a line is not \"kernel path\" (once) or "
					"\"module path\" (16 at most)";
		}
	}

	return (kernel.path == 0 || kernel.path[0] == '\0') ? "no kernel" : 0;
}

/* ------------------------------------------------------------------ the
   information block */
/* the strings of the information block : where the next one goes, and how many
   bytes are left there */
struct strings
{
	char *at;
	size_t left;
	int full;
};

/* a copy of s with its final zero ; 0 when the block has no room for it */
static uint32_t
put_string(struct strings *to, const char *s)
{
	size_t length = strlen(s);
	char *at = to->at;

	if (to->full || length >= to->left)
	{
		to->full = 1;
		return 0;
	}

	memcpy(at, s, length);
	at[length] = '\0';
	to->at = at + length + 1;
	to->left -= length + 1;
	return (uint32_t) at;
}

/* the table of the blocks of the SoC : in the ROM of the monitor, its address
   at $FFFFFFB8 (an older monitor has something else there : the table is then
   refused) */
#define ROM_BASE    0xFFFF0000UL
#define ROM_HWTABLE 0xFFFFFFB8UL
#define TYPE_ACIA   0x63F50UL

/* after the strings of the block, on a multiple of 4 */
static void
hardware(struct boot_info *b, struct strings *s)
{
	uint32_t rom = REG32(ROM_HWTABLE);
	uint8_t *at = (uint8_t *) (((uint32_t) s->at + 3) & ~3UL);
	size_t skip = (size_t) (at - (uint8_t *) s->at);
	size_t size;

	if (s->full || rom < ROM_BASE || rom >= ROM_HWTABLE || skip > s->left)
	{
		return;
	}

	size = hwt_build((const uint8_t *) rom, ROM_HWTABLE - rom, b->slot_id,
			b->console == BOOT_SCREEN ? 0 : TYPE_ACIA,
			b->console == BOOT_ACIA1 ? 1 : 0, at, s->left - skip);

	if (size != 0)
	{
		b->hwtable = (uint32_t) at;
		b->hwtable_size = (uint32_t) size;
		s->at = (char *) at + size;
		s->left -= skip + size;
	}
}

/* 0 : the strings do not fit in the block */
static int
information(struct boot_info *b, uint32_t kernel_end, const char *device,
		const char *file, const char *osflags)
{
	struct boot_module *m = (struct boot_module *) (b + 1);
	struct strings s =
	{
		(char *) (m + modules),
		INFO_SIZE - sizeof *b - modules * sizeof *m,
		0
	};
	char serial[17];
	unsigned i;
	unsigned cpus = BAC(29) >> 4;

	memset(b, 0, sizeof *b);
	b->magic = BOOT_MAGIC;
	b->version = BOOT_VERSION;
	b->memory_mb = memory_size();
	b->cpus = cpus != 0 ? cpus : 1;
	b->mhz = BAC(31);
	b->flags = ((BAC(29) & 0x08) ? BOOT_FPU_SHARED : 0)
			| (link_up() ? BOOT_COMPANION : 0);
	b->console = console_graphics() ? BOOT_SCREEN
			: console_on_acia0() ? BOOT_ACIA0 : BOOT_ACIA1;
	b->bauddiv = info->bauddiv;
	b->cmdline = put_string(&s, kernel.args);
	b->osflags = put_string(&s, osflags);
	b->device = put_string(&s, device);
	b->file = put_string(&s, file);
	board_serial(serial);
	b->serial = put_string(&s, serial);
	b->kernel_start = kernel.start;
	b->kernel_end = kernel_end;
	b->module_count = modules;
	b->modules = (uint32_t) m;

	for(i = 0; i < modules; i++)
	{
		m[i].start = module[i].start;
		m[i].end = module[i].start + (uint32_t) module[i].node.size;
		m[i].cmdline = put_string(&s, module[i].path);
		m[i].reserved = 0;

		if (module[i].args[0] != '\0' && !s.full)
		{
			/* over the zero of the path */
			s.at[-1] = ' ';
			(void) put_string(&s, module[i].args);
		}
	}

	b->flags |= (screen_present() ? BOOT_HAS_SCREEN : 0)
			| (kbd_present() ? BOOT_HAS_KEYBOARD : 0);
	b->halt = (uint32_t) halt_entry;
	b->reboot = (uint32_t) reboot_entry;
	b->smp_start = info->version >= 3 ? 0xFFFCF3D4UL : 0;
	b->reserved[0].start = 0xFFFC0000UL;
	b->reserved[0].size = 0x10000UL;
	b->reserved[1].start = work_area();
	b->reserved[1].size = WORK_SIZE;

	for(i = 0; i < BOOT_SLOTS; i++)
	{
		b->slot_id[i] = link_up() ? REG32(0xE0000000UL + 0x8000UL * i)
				: 0xFFFFFFFFUL;
	}

	if (console_graphics())
	{
		b->screen_frame = 0xD0000000UL;
		b->screen_registers = 0xE0008000UL;
		gfx_describe(&b->screen_width, &b->screen_height, &b->screen_stride);
	}

	b->nor_console = info->chip;
	b->mram_variables = 0x0200;
	board_mac(0, b->mac_soc);
	board_mac(1, b->mac_cmp);
	hardware(b, &s);
	b->size = (uint32_t) (s.at - (char *) b);
	b->free_from = ((uint32_t) s.at + PAGE - 1) & ~(PAGE - 1);
	return !s.full;
}

/* ------------------------------------------------------------------ reboot */
#define REQUEST		200

/* device, file and flags of the system started, separated by tabs ; empty : too long to be kept */
static char request[REQUEST];

static int
request_append(size_t *at, const char *s)
{
	size_t l = strlen(s);

	if (l >= REQUEST - *at - 1)
	{
		return 0;
	}

	memcpy(request + *at, s, l);
	*at += l;
	request[*at] = '\0';
	return 1;
}

static void
request_keep(const char *device, const char *file, const char *flags)
{
	size_t at = 0;

	request[0] = '\0';

	if (!request_append(&at, device) || !request_append(&at, "\t") ||
			!request_append(&at, file) || !request_append(&at, "\t") ||
			!request_append(&at, flags))
	{
		request[0] = '\0';
	}
}

void
boot_save_request(void)
{
	if (request[0] == '\0' || set_variable("reboot_request", request) != 0)
	{
		print("reboot: what was booted cannot be kept\n");
	}
}

/* request : the variable reboot_request */
void
boot_again(const char *value)
{
	static char copy[REQUEST];
	static char words[][8] = { "boot", "-file", "-flags" };
	char *argv[6];
	char *file;
	char *flags;
	int argc;
	size_t l = strlen(value);

	if (l >= sizeof copy)
	{
		print("reboot: reboot_request is too long\n");
		return;
	}

	memcpy(copy, value, l + 1);
	file = strchr(copy, '\t');
	flags = file != 0 ? strchr(file + 1, '\t') : 0;

	if (flags == 0)
	{
		print("reboot: reboot_request is not understood\n");
		return;
	}

	*file++ = '\0';
	*flags++ = '\0';
	argv[0] = words[0];
	argv[1] = copy;
	argc = 2;

	if (file[0] != '\0')
	{
		argv[argc++] = words[1];
		argv[argc++] = file;
	}

	if (flags[0] != '\0')
	{
		argv[argc++] = words[2];
		argv[argc++] = flags;
	}

	boot_command(argc, argv);
}

/* ------------------------------------------------------------------ boot */
void
boot_command(int argc, char **argv)
{
	const char *device = 0;
	const char *file = 0;
	const char *flags = 0;
	const char *wrong = 0;
	const struct filesystem *fs;
	struct sink s = { 0, 0, 0 };
	uint32_t kernel_end = 0;
	uint32_t at;
	uint32_t size;
	unsigned i;
	const char *from = "boot";
	int network;

	for(i = 1; i < (unsigned) argc; i++)
	{
		if (strcmp(argv[i], "-file") == 0 && i + 1 < (unsigned) argc)
		{
			file = argv[++i];
		}
		else if (strcmp(argv[i], "-flags") == 0 && i + 1 < (unsigned) argc)
		{
			flags = argv[++i];
		}
		else if (file == 0 && (argv[i][0] == '/' || (argv[i][0] != '-' &&
								device != 0 && net_device(device))))
		{
			file = argv[i];
		}
		else if (argv[i][0] != '-' && device == 0)
		{
			device = argv[i];
		}
		else
		{
			print("boot [device] [-file path] [-flags f]\n");
			return;
		}
	}

	device = device != 0 ? device : get_variable("bootdef_dev");
	flags = flags != 0 ? flags : get_variable("boot_osflags");
	network = net_device(device);

	/* from the network : the command, then net_file, then the server ;
	   boot_file is a path on a disk */
	if (file == 0 && network && get_variable("net_file")[0] != '\0')
	{
		file = get_variable("net_file");
		from = "net_file";
	}

	if (file == 0 && !network)
	{
		file = get_variable("boot_file");
	}

	if (device[0] == '\0' || (!network && file[0] == '\0'))
	{
		print("boot: no %s ; give it, or set %s\n",
				device[0] == '\0' ? "device" : "file",
				device[0] == '\0' ? "bootdef_dev" : "boot_file");
		return;
	}

	fs = fs_open(device);

	if (fs == 0)
	{
		return;
	}

	if (network)
	{
		if (file == 0)
		{
			file = net_server_file();
			from = "the server";
		}

		if (file[0] == '\0')
		{
			print("boot: no file name (boot %s -file name, set net_file, "
					"or the DHCP server)\n", device);
			return;
		}

		print("file %s (%s)\n", file, from);
	}

	limit = memory_size();
	/* what the CPU reaches without MMU */
	limit = (limit == 0 || limit >= 2048) ? 0x80000000UL : limit << 20;

	if (fs_find(fs, file, &kernel.node) != 0 || kernel.node.type != FS_FILE)
	{
		print("%s: not found\n", file);
		return;
	}

	/* a kernel alone, or the list of the files */
	s.at = 0;
	s.to = kernel.node.size < 4 ? (uint32_t) kernel.node.size : 4;

	if (fs->read(&kernel.node, to_head, &s) < 0)
	{
		print("%s: cannot be read\n", file);
		return;
	}

	if (s.at == 4 && memcmp((const void *) HEAD, "\177ELF", 4) == 0)
	{
		kernel.path = file;
		kernel.args = "";
		modules = 0;
	}
	else
	{
		struct node config = kernel.node;

		if (config.size > CONFIG_MAX)
		{
			print("%s: neither an ELF nor a list of files (too long)\n", file);
			return;
		}

		s.at = 0;
		s.to = CONFIG;
		s.max = CONFIG_MAX;

		if (fs->read(&config, to_module, &s) != 0 || s.at != config.size)
		{
			print("%s: cannot be read\n", file);
			return;
		}

		((char *) CONFIG)[s.at] = '\0';
		wrong = read_config((char *) CONFIG);

		if (wrong != 0)
		{
			print("%s: %s\n", file, wrong);
			return;
		}

		if (fs_find(fs, kernel.path, &kernel.node) != 0 ||
				kernel.node.type != FS_FILE)
		{
			print("%s: not found\n", kernel.path);
			return;
		}
	}

	wrong = read_elf(fs);

	if (wrong != 0)
	{
		print("%s: %s\n", kernel.path, wrong);
		return;
	}

	for(i = 0; i < segments; i++)
	{
		uint32_t end = segment[i].address + segment[i].memsz;

		kernel_end = end > kernel_end ? end : kernel_end;
	}

	for(i = 0; i < modules; i++)
	{
		if (fs_find(fs, module[i].path, &module[i].node) != 0 ||
				module[i].node.type != FS_FILE)
		{
			print("%s: not found\n", module[i].path);
			return;
		}
	}

	/* again : the files of the network have taken memory */
	for(i = 0; i < segments; i++)
	{
		if (!usable(segment[i].address, segment[i].memsz))
		{
			print("segment at %x, %u bytes: over the files read from the "
					"network\n", segment[i].address, segment[i].memsz);
			return;
		}
	}

	/* the places of the modules, then of the information block */
	at = (kernel_end + PAGE - 1) & ~(PAGE - 1);

	for(i = 0; i <= modules; i++)
	{
		if (i < modules)
		{
			size = (module[i].node.size >> 32) !=
					0 ? 0xFFFFF000UL : (uint32_t) module[i].node.size;
		}
		else
		{
			size = INFO_SIZE;
		}

		if (!usable(at, size) && at < work_area() + WORK_SIZE &&
				work_area() + WORK_SIZE < limit)
		{
			at = work_area() + WORK_SIZE;
		}

		if (!usable(at, size))
		{
			print("not enough memory\n");
			return;
		}

		if (i < modules)
		{
			module[i].start = at;
			at += (size + PAGE - 1) & ~(PAGE - 1);
		}
	}

	print("kernel %s at %x, entry %x\n", kernel.path, kernel.start, entry);

	for(i = 0; i < segments; i++)
	{
		memset((void *) (segment[i].address + segment[i].filesz), 0,
				segment[i].memsz - segment[i].filesz);
	}

	s.at = 0;

	if (fs->read(&kernel.node, to_segments, &s) != 0 ||
			s.at != kernel.node.size)
	{
		print("%s: not loaded\n", kernel.path);
		return;
	}

	for(i = 0; i < modules; i++)
	{
		print("module %s at %x, %u bytes\n", module[i].path, module[i].start,
				(uint32_t) module[i].node.size);
		s.at = 0;
		s.to = module[i].start;
		s.max = (uint32_t) module[i].node.size;

		if (fs->read(&module[i].node, to_module, &s) != 0 ||
				s.at != module[i].node.size)
		{
			print("%s: not loaded\n", module[i].path);
			return;
		}
	}

	if (!information((struct boot_info *) at, kernel_end, device, file, flags))
	{
		print("boot: the names and arguments are too long\n");
		return;
	}

	/* last : no DMA behind the back of the system (information() looks for
	   the keyboard, which starts the USB) */
	net_close();
	usb_close();
	iommu_close_all();
	request_keep(device, file != 0 ? file : "", flags);
	print("starting\n");
	enter_kernel(entry, (const void *) at, BOOT_MAGIC);
}
