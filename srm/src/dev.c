/* dev.c : link to the companion, size of its DDR4, disks and optical drives,
   configuration.
   Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#include "srm.h"

#define LINK_STATUS     REG8(0xFFFE1020)	/* bit 0 ready, bit 1 link up */
#define LINK_CTRL       REG8(0xFFFE1021)	/* bit 0 LINK_EN, bit 1 RST_n */
#define BAC(n)          REG8(0xFFFEA000 + (n))

#define TWI_DATA        REG8(0xFFFEB000)
#define TWI_CMD         REG8(0xFFFEB001)
#define TWI_STATUS      REG8(0xFFFEB002)
#define TWI_DIV_HI      REG8(0xFFFEB004)
#define TWI_DIV_LO      REG8(0xFFFEB005)
#define TWI_ADDR_HI     REG8(0xFFFEB006)
#define TWI_ADDR_LO     REG8(0xFFFEB007)

#define SATA_PORTS      4
/* slots 0, 4, 5, 6 */
#define SATA_REG(p, r)  REG32(0xE0000000UL \
		+ 0x8000UL * ((p) == 0 ? 0 : (p) + 3) + 8 * (r))

/* Buffer of the transfers, in the DDR4 : the same address for the console
   (alias) and for the devices. An operating system that waits for "continue"
   must leave it alone. */
#define BUFFER          (work_area() + WORK_SATA)

#define TIMEOUT         0x00400000UL
#define CD_BLOCK        2048U

int
link_up(void)
{
	return (LINK_STATUS & 0x03) == 0x03 && (LINK_CTRL & 0x01) != 0;
}

static int
link_wait(uint8_t mask)
{
	uint32_t n;

	for(n = 0; n < TIMEOUT / 4; n++)
	{
		if ((LINK_STATUS & mask) == mask)
		{
			return 0;
		}
	}

	return -1;
}

int
link_start(void)
{
	if (link_up())
	{
		return 0;
	}

	LINK_CTRL = LINK_CTRL | 0x02;

	if (link_wait(0x01) != 0 || link_wait(0x03) != 0)
	{
		return -1;
	}

	LINK_CTRL = LINK_CTRL | 0x01;
	return 0;
}

/* ------------------------------------------------------------------ SPD of the
   DDR4 modules */
static int
twi_done(void)
{
	uint32_t n;

	for(n = 0; n < TIMEOUT / 4; n++)
	{
		if ((TWI_STATUS & 0x02) == 0)
		{
			return (TWI_STATUS & 0x04) != 0;
		}
	}

	return -1;
}

static int
twi_get(uint8_t command)
{
	uint32_t n;

	TWI_CMD = command;

	for(n = 0; n < TIMEOUT / 4; n++)
	{
		uint8_t st = TWI_STATUS;

		if ((st & 0x80) != 0)
		{
			return TWI_DATA;
		}

		if ((st & 0x04) != 0)
		{
			break;
		}
	}

	return -1;
}

static void
twi_device(uint8_t device)
{
	TWI_CMD = 0x10;				/* reset */
	TWI_DIV_HI = 1599 >> 8;		/* 62.5 kHz */
	TWI_DIV_LO = 1599 & 0xFF;
	TWI_ADDR_HI = 0;
	TWI_ADDR_LO = device;
}

/* The capacity in MB of the module whose SPD is at the address device ; 0 :
   none. */
static unsigned
spd_size(uint8_t device)
{
	/* MB */
	static const uint16_t die[10] =
	{
		32, 64, 128, 256, 512, 1024, 2048, 4096, 1536, 3072
	};

	uint8_t spd[14];
	unsigned i;
	unsigned size;
	unsigned ranks;
	int c;

	twi_device(device);
	TWI_DATA = 0;
	TWI_CMD = 0x01;

	if (twi_done() != 0)
	{
		return 0;
	}

	for(i = 0; i < sizeof spd; i++)
	{
		if ((c = twi_get(i + 1 < sizeof spd ? 0x07 : 0x0B)) < 0)
		{
			return 0;
		}

		spd[i] = (uint8_t) c;
	}

	if (spd[2] != 0x0C || (spd[4] & 0x0F) > 9 ||
			1 + (spd[13] & 7) < (spd[12] & 7))
	{
		return 0;
	}

	size = (unsigned) die[spd[4] & 0x0F] << (1 + (spd[13] & 7) - (spd[12] & 7));
	ranks = 1 + ((spd[12] >> 3) & 7);

	if ((spd[6] & 3) == 2)		/* 3DS stack */
	{
		ranks *= 1 + ((spd[6] >> 4) & 7);
	}

	return size * ranks;
}

unsigned
memory_size(void)
{
	static unsigned size;
	static unsigned known;

	uint8_t device;

	if (!known)
	{
		twi_device(0x36);		/* page 0 of the EEPROMs */
		TWI_DATA = 0;
		TWI_CMD = 0x09;
		(void) twi_done();

		for(device = 0x50; device < 0x58; device++)
		{
			size += spd_size(device);
		}

		known = 1;
	}

	return size;
}

uint32_t
work_area(void)
{
	static uint32_t at;

	if (at == 0)
	{
		unsigned mb = memory_size();

		at = (mb < 16) ? 0x00200000UL : ((mb >=
						2048) ? 0x80000000UL : (uint32_t) mb << 20) - WORK_SIZE;
	}

	return at;
}

/* ------------------------------------------------------------------ SATA
   (63F98), by its registers */
static uint32_t
sata_rd(unsigned p, unsigned r)
{
	return SATA_REG(p, r);
}

static void
sata_wr(unsigned p, unsigned r, uint32_t v)
{
	SATA_REG(p, r) = v;
}

/* A command with its data at the DDR4 address ; 0 : done without error. */
static int
sata_engine(unsigned p, unsigned op, uint64_t lba, uint32_t count,
		uint32_t address)
{
	uint32_t n;
	uint32_t irq = 0;

	/* busy or waiting : the engine starts again */
	if ((sata_rd(p, 0x02) & 0x05) != 0)
	{
		sata_wr(p, 0x01, 0xC1);
		sata_wr(p, 0x01, 0xC0);
	}

	sata_wr(p, 0x03, 0x7F);
	sata_wr(p, 0x10, op);
	sata_wr(p, 0x11, (uint32_t) lba);
	sata_wr(p, 0x12, (uint32_t) (lba >> 32));
	sata_wr(p, 0x13, count);
	sata_wr(p, 0x14, address);
	sata_wr(p, 0x16, 0);
	sata_wr(p, 0x15, 1);

	for(n = 0; n < TIMEOUT && (irq = sata_rd(p, 0x03) & 0x0F) == 0; n++)
	{
	}

	sata_wr(p, 0x03, 0x7F);

	if (irq == 0 || (irq & 0x0C) != 0)
	{
		sata_wr(p, 0x01, 0xC1);
		sata_wr(p, 0x01, 0xC0);
		return -1;
	}

	return (op <= 1 || (sata_rd(p, 0x08) & 0x01) == 0) ? 0 : -1;
}

/* The same, with the window of the IOMMU on the data while the command runs :
   the device writes them, except for a write to the disk (op 1). */
static int
sata_transfer(unsigned p, unsigned op, uint64_t lba, uint32_t count,
		uint32_t address)
{
	struct iom_window saved = { 0, 0 };
	/* count : bytes for a packet (op 6), else sectors ; IDENTIFY has one */
	uint32_t bytes = (op == 6) ? count : ((op <= 1) ? count * 512 : 512);
	int status;

	iommu_open(IOM_SATA(p), IOM_DATA, address, bytes,
			(op == 1) ? IOM_READ : IOM_WRITE, &saved);
	status = sata_engine(p, op, lba, count, address);
	iommu_close(IOM_SATA(p), IOM_DATA, &saved);
	return status;
}

/* A packet of 12 bytes to an optical drive, its data (bytes, from the drive)
   at the DDR4 address.  0 : done, all the bytes are there. */
static int
atapi(const struct disk *d, const uint8_t *cdb, uint32_t bytes,
		uint32_t address)
{
	unsigned i;
	unsigned p = d->port;

	if (d->bus == BUS_AHCI)
	{
		return ahci_packet(p, cdb, bytes, address);
	}

	for(i = 0; i < 3; i++)
	{
		/* byte 0 of the packet in the bits 31 to 24 of the register $0C */
		sata_wr(p, 0x0C + i, ((uint32_t) cdb[4 * i] << 24)
				| ((uint32_t) cdb[4 * i + 1] << 16)
				| ((uint32_t) cdb[4 * i + 2] << 8) | cdb[4 * i + 3]);
	}

	if (sata_transfer(p, 6, 0, bytes, address) != 0)
	{
		return -1;
	}

	/* a short answer is an error : the buffer would keep old data */
	return (sata_rd(p, 0x0A) == bytes) ? 0 : -1;
}

/* The medium : the drive says first that it has changed, so several tries.
   0 : ready. */
static int
atapi_ready(const struct disk *d)
{
	static const uint8_t test[12] = { 0 };
	unsigned tries;

	for(tries = 0; tries < 4; tries++)
	{
		if (atapi(d, test, 0, BUFFER) == 0)
		{
			return 0;
		}
	}

	return -1;
}

/* READ (10) : blocks of 2048 bytes to the DDR4 ; 0 : done */
static int
atapi_read(const struct disk *d, uint32_t block, unsigned blocks,
		uint32_t address)
{
	uint8_t cdb[12] = { 0x28 };

	cdb[2] = (uint8_t) (block >> 24);
	cdb[3] = (uint8_t) (block >> 16);
	cdb[4] = (uint8_t) (block >> 8);
	cdb[5] = (uint8_t) block;
	cdb[7] = (uint8_t) (blocks >> 8);
	cdb[8] = (uint8_t) blocks;
	return atapi(d, cdb, blocks * CD_BLOCK, address);
}

static int
sata_command(unsigned p, unsigned op, uint32_t lba, uint32_t count)
{
	return sata_transfer(p, op, lba, count, BUFFER);
}

/* A string of IDENTIFY : two characters by word, the first in the high byte ;
   trailing spaces cut. */
static void
identify_string(char *s, unsigned word, unsigned words)
{
	const volatile uint8_t *b = (const volatile uint8_t *) BUFFER;
	unsigned i;

	for(i = 0; i < 2 * words; i++)
	{
		s[i] = (char) b[2 * word + (i ^ 1)];
	}

	while(i > 0 && (s[i - 1] == ' ' || s[i - 1] == '\0'))
	{
		i--;
	}

	s[i] = '\0';
}

static uint32_t
le32(const volatile uint8_t *b)
{
	return ((uint32_t) b[3] << 24) | ((uint32_t) b[2] << 16) | ((uint32_t) b[1]
			<< 8) | b[0];
}

static void
size_line(const char *name, uint64_t sectors, const char *what)
{
	uint32_t mb = (uint32_t) (sectors >> 11);

	if (mb >= 10240)
	{
		print("%-8s %6u GB  %s\n", name, mb >> 10, what);
	}
	else
	{
		print("%-8s %6u MB  %s\n", name, mb, what);
	}
}

static int
identify(const struct disk *d)
{
	return d->bus == BUS_AHCI ? ahci_identify(d->port, BUFFER)
			: sata_command(d->port, d->optical ? 7 : 2, 0, 0);
}

/* sectors of the whole disk to the DDR4 address */
static int
raw_read(const struct disk *d, uint64_t lba, uint32_t count, uint32_t address)
{
	if (d->bus == BUS_USB)
	{
		return usb_disk_read(d->port, lba, count, address);
	}

	return d->bus == BUS_AHCI ? ahci_read(d->port, lba, count, address)
			: sata_transfer(d->port, 0, lba, count, address);
}

/* CRC-32 of the GPT (reflected, $EDB88320), to be started with $FFFFFFFF
   and inverted at the end */
static uint32_t
crc_add(uint32_t crc, uint8_t c)
{
	unsigned bit;

	crc ^= c;

	for(bit = 0; bit < 8; bit++)
	{
		crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xEDB88320UL : 0);
	}

	return crc;
}

struct gpt
{
	uint64_t lba;			/* first sector of the entries */
	uint32_t count;
	uint32_t bytes;			/* of one entry */
};

/* Is the GPT of the header at the sector at sound : the CRC of the header,
   its own address, its geometry and the CRC of the entries ? 0 : yes, g is
   filled. The entries of a backup table stand before its header. */
static int
gpt_check(const struct disk *d, uint64_t at, struct gpt *g)
{
	const volatile uint8_t *b = (const volatile uint8_t *) BUFFER;
	uint32_t crc = 0xFFFFFFFFUL;
	uint32_t size;
	uint32_t expected;
	uint32_t entries;
	uint32_t sectors;
	uint32_t i;
	uint32_t k;
	uint32_t n;

	if (raw_read(d, at, 1, BUFFER) != 0 ||
			memcmp((const void *) BUFFER, "EFI PART", 8) != 0)
	{
		return -1;
	}

	size = le32(b + 12);

	if (size < 92 || size > 512)
	{
		return -1;
	}

	for(i = 0; i < size; i++)
	{
		crc = crc_add(crc, (i >= 16 && i < 20) ? 0 : b[i]);
	}

	g->lba = le32(b + 72) | ((uint64_t) le32(b + 76) << 32);
	g->count = le32(b + 80);
	g->bytes = le32(b + 84);
	entries = le32(b + 88);

	if (le32(b + 16) != ~crc
			|| (le32(b + 24) | ((uint64_t) le32(b + 28) << 32)) != at
			|| g->bytes < 128 || g->bytes > 512 || (512 % g->bytes) != 0
			|| g->count > 128)
	{
		return -1;
	}

	sectors = (g->count * g->bytes + 511) / 512;

	/* the entries are on the disk ; those of a backup stand before it */
	if (g->lba >= d->sectors || sectors > d->sectors - g->lba
			|| (at != 1 && (g->lba >= at || sectors > at - g->lba)))
	{
		return -1;
	}

	expected = entries;
	crc = 0xFFFFFFFFUL;

	for(i = 0, k = 0; k < sectors; k++)
	{
		if (raw_read(d, g->lba + k, 1, BUFFER) != 0)
		{
			return -1;
		}

		for(n = 0; n < 512 && i < g->count * g->bytes; n++, i++)
		{
			crc = crc_add(crc, b[n]);
		}
	}

	return expected == ~crc ? 0 : -1;
}

/* The partitions of a disk : GPT, else the table of the MBR. The function is
   called for each one (number, first sector, sectors, type of the MBR or 0)
   until it returns non zero. A GPT is used only if its CRCs are right, else
   its backup, at the last sector. -1 : neither can be used. */
typedef int (*partition_fn)(unsigned number, uint64_t from, uint64_t sectors,
		unsigned type, void *context);

static int
partition_scan(const struct disk *d, partition_fn found, void *context)
{
	const volatile uint8_t *b = (const volatile uint8_t *) BUFFER;
	uint32_t first[4];
	uint32_t size[4];
	uint32_t count;
	uint32_t bytes;
	uint64_t lba;
	struct gpt g;
	uint8_t type[4];
	unsigned i;
	unsigned j;

	if (raw_read(d, 0, 1, BUFFER) != 0 || b[510] != 0x55 || b[511] != 0xAA)
	{
		return 0;
	}

	for(i = 0; i < 4; i++)
	{
		type[i] = b[446 + 16 * i + 4];
		first[i] = le32(b + 446 + 16 * i + 8);
		size[i] = le32(b + 446 + 16 * i + 12);
	}

	if (type[0] != 0xEE)
	{
		for(i = 0; i < 4; i++)
		{
			/* a file system on the whole disk also ends by $55 $AA : its
			   "table" is not one */
			if (type[i] != 0 && size[i] != 0 && (b[446 + 16 * i] & 0x7F) == 0 &&
					found(i, first[i], size[i], type[i], context) != 0)
			{
				break;
			}
		}

		return 0;
	}

	if (gpt_check(d, 1, &g) != 0)
	{
		if (d->sectors < 3 || gpt_check(d, d->sectors - 1, &g) != 0)
		{
			return -1;
		}

		print("warning: wrong GPT, its backup is used\n");
	}

	lba = g.lba;
	count = g.count;
	bytes = g.bytes;

	for(i = 0; i < count; lba++)
	{
		if (raw_read(d, lba, 1, BUFFER) != 0)
		{
			return -1;
		}

		for(j = 0; j < 512 / bytes && i < count; j++, i++)
		{
			const volatile uint8_t *e = b + j * bytes;
			unsigned k;
			unsigned used = 0;

			for(k = 0; k < 16; k++)
			{
				used |= e[k];
			}

			if (used != 0)
			{
				uint64_t from = le32(e + 32) | ((uint64_t) le32(e + 36) << 32);
				uint64_t to = le32(e + 40) | ((uint64_t) le32(e + 44) << 32);

				/* a partition is on the disk ; found() may use BUFFER :
				   none does */
				if (from <= to && to < d->sectors && found(i, from, to - from + 1, 0, context) != 0)
				{
					return 0;
				}
			}
		}
	}

	return 0;
}

static int
partition_line(unsigned number, uint64_t from, uint64_t sectors, unsigned type,
		void *context)
{
	char name[10];
	char what[] = "partition, type ??";
	unsigned l = (unsigned) strlen(context);

	(void) from;
	memcpy(name, context, l);
	name[l++] = '.';

	if (number >= 100)
	{
		name[l++] = (char) ('0' + number / 100);
	}

	if (number >= 10)
	{
		name[l++] = (char) ('0' + number / 10 % 10);
	}

	name[l++] = (char) ('0' + number % 10);
	name[l] = '\0';

	if (type == 0)
	{
		what[9] = '\0';
	}
	else
	{
		what[16] = "0123456789ABCDEF"[type >> 4];
		what[17] = "0123456789ABCDEF"[type & 15];
	}

	size_line(name, sectors, what);
	return 0;
}

struct wanted
{
	unsigned number;
	struct disk *disk;
	int found;
};

static int
partition_wanted(unsigned number, uint64_t from, uint64_t sectors,
		unsigned type, void *context)
{
	struct wanted *w = context;

	(void) type;

	if (number != w->number)
	{
		return 0;
	}

	w->disk->start = from;
	w->disk->sectors = sectors;
	w->found = 1;
	return 1;
}

/* "dka0", "dka0.1", "cda2" on the SATA of the companion ; "dkb0", "cdb1" on
   the card under the PCIe ; "dku3" on the USB (port of the hub).  The port,
   the first sector and the size.
   0 : found ; else a message is printed. */
int
disk_open(const char *name, struct disk *d)
{
	const volatile uint8_t *b = (const volatile uint8_t *) BUFFER;
	struct wanted w;
	int optical = strncmp(name, "cd", 2) == 0;
	uint32_t wanted;

	if ((!optical && strncmp(name, "dk", 2) != 0)
			|| (name[2] != 'a' && name[2] != 'b' && name[2] != 'u')
			|| (optical && name[2] == 'u') || name[3] < '0'
			|| name[3] > (name[2] == 'a' ? '3' : name[2] == 'b' ? '7' : '8')
			|| (name[4] != '\0' && (optical || name[4] != '.')))
	{
		print("%s: not a disk (dka0, dka0.1, cda0, dkb0, dku3 ...)\n", name);
		return -1;
	}

	if (link_start() != 0)
	{
		print("no companion: the link does not come up\n");
		return -1;
	}

	d->port = (unsigned) (name[3] - '0');
	d->optical = optical;
	d->bus = name[2] == 'a' ? BUS_SATA : name[2] == 'b' ? BUS_AHCI : BUS_USB;
	d->start = 0;
	wanted = optical ? 0xEB140101UL : 0x101UL;

	if (d->bus == BUS_USB)
	{
		if (usb_disk_open(d->port, &d->sectors) != 0)
		{
			print("%s: no disk\n", name);
			return -1;
		}
	}
	else if (d->bus == BUS_AHCI ? ahci_signature(d->port) != wanted
			: (sata_rd(d->port, 0x00) != 0x63F98001UL
					|| (sata_rd(d->port, 0x02) & 0x08) == 0
					|| sata_rd(d->port, 0x09) != wanted))
	{
		print("%s: no %s\n", name, optical ? "drive" : "disk");
		return -1;
	}

	if (optical)
	{
		if (atapi_ready(d) != 0)
		{
			print("%s: no medium\n", name);
			return -1;
		}

		d->sectors = 0xFFFFFFFFUL;	/* the drive refuses beyond */
		return 0;
	}

	if (d->bus != BUS_USB)
	{
		if (identify(d) != 0)
		{
			print("%s: no disk\n", name);
			return -1;
		}

		d->sectors = le32(b + 200) | ((uint64_t) le32(b + 204) << 32);
	}

	if (name[4] == '.')
	{
		if (parse_dec(name + 5, &w.number) != 0)
		{
			print("%s: not a partition\n", name);
			return -1;
		}

		w.disk = d;
		w.found = 0;

		if (partition_scan(d, partition_wanted, &w) != 0 || !w.found)
		{
			print("%s: no such partition\n", name);
			return -1;
		}
	}

	return 0;
}

/* count sectors from the sector lba of the volume to the DDR4 address */
int
disk_read(const struct disk *d, uint64_t lba, unsigned count, uint32_t address)
{
	if (lba >= d->sectors || count > d->sectors - lba)
	{
		return -1;
	}

	if (d->optical)				/* whole blocks of 2048 bytes */
	{
		if (((unsigned) lba & 3) != 0 || (count & 3) != 0)
		{
			return -1;
		}

		return atapi_read(d, (uint32_t) (lba >> 2), count >> 2, address);
	}

	return raw_read(d, d->start + lba, count, address) != 0 ? -1 : 0;
}

/* One line for the disk or the drive of signature s, and its partitions.
   0 : it is neither. */
static int
show_one(struct disk *d, uint32_t s)
{
	const volatile uint8_t *b = (const volatile uint8_t *) BUFFER;
	char model[41];
	char name[5] = "dka0";

	if (s != 0x00000101UL && s != 0xEB140101UL)
	{
		return 0;
	}

	d->optical = s == 0xEB140101UL;
	d->start = 0;

	if (d->optical)
	{
		name[0] = 'c';
		name[1] = 'd';
	}

	/* the unit is the port : a name does not move when a disk is taken out */
	name[2] = d->bus == BUS_AHCI ? 'b' : 'a';
	name[3] = (char) ('0' + d->port);

	if (identify(d) != 0)
	{
		print("%-8s does not answer\n", name);
		return 1;
	}

	identify_string(model, 27, 20);

	if (d->optical)
	{
		print("%-8s            %s\n", name, model);
		return 1;
	}

	d->sectors = le32(b + 200) | ((uint64_t) le32(b + 204) << 32);
	size_line(name, d->sectors, model);

	if (partition_scan(d, partition_line, name) != 0)
	{
		print("         bad GPT\n");
	}

	return 1;
}

void
show_devices(void)
{
	struct disk d;
	uint32_t signatures[AHCI_PORTS];
	unsigned found = 0;

	if (link_start() != 0)
	{
		print("no companion: the link does not come up\n");
		return;
	}

	d.bus = BUS_SATA;

	for(d.port = 0; d.port < SATA_PORTS; d.port++)
	{
		if (sata_rd(d.port, 0x00) == 0x63F98001UL
				&& (sata_rd(d.port, 0x02) & 0x08) != 0)
		{
			found += (unsigned) show_one(&d, sata_rd(d.port, 0x09));
		}
	}

	d.bus = BUS_AHCI;

	ahci_signatures(signatures, AHCI_PORTS);

	for(d.port = 0; d.port < AHCI_PORTS; d.port++)
	{
		found += (unsigned) show_one(&d, signatures[d.port]);
	}

	usb_rescan();
	d.bus = BUS_USB;
	d.optical = 0;

	for(d.port = 0; d.port < 9; d.port++)
	{
		char model[25];
		char name[5] = "dku0";

		if (usb_disk_name(d.port, model) != 0)
		{
			continue;
		}

		name[3] = (char) ('0' + d.port);
		d.start = 0;
		found++;

		if (usb_disk_open(d.port, &d.sectors) != 0)
		{
			print("%-8s            %s (no medium)\n", name, model);
			continue;
		}

		size_line(name, d.sectors, model);

		if (partition_scan(&d, partition_line, name) != 0)
		{
			print("         bad GPT\n");
		}
	}

	if (found == 0)
	{
		print("no disk\n");
	}
}

void
show_config(void)
{
	unsigned cpus = BAC(29) >> 4;
	unsigned mb;

	print("63F09 SRM console, version " VERSION " (console %c, monitor %u)\n",
			info->console, info->version);
	print("%u x 63F09 at %u MHz, %s FPU\n", cpus != 0 ? cpus : 1, BAC(31),
			(BAC(29) & 0x08) ? "shared" : "dedicated");

	if (link_start() != 0)
	{
		print("no companion\n");
	}
	else
	{
		print("companion: link up\n");
	}

	mb = memory_size();

	if (mb == 0)
	{
		print("DDR4: size unknown (no SPD)\n");
	}
	else
	{
		print("DDR4: %u MB\n", mb);
	}

	(void) show_variable("sys_serial_num");
	(void) show_variable("ethaddr_soc");
	(void) show_variable("ethaddr_cmp");
}
