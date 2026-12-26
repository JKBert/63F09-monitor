/* iso.c : ISO9660, read only, with the names of Rock Ridge (NM) ; Joliet is
   not read.  A disc is hostile data : every length is checked against the
   record which holds it, every loop is bounded.
   An identifier : size << 32 | 1 << 31 for a directory | first block.
   Copyright (C) 2026 Dr. BERTRAND Joël, Claude */
#include "fs.h"

#define BLOCK			2048U
#define SECTORS			4U		/* of 512 bytes by block */
#define DIRECTORY		0x80000000UL
#define RECORD_MIN		34U		/* a record with a name of one byte */
/* bytes of the largest directory read */
#define DIRECTORY_MAX	0x01000000UL

static const struct disk *disk;
static uint32_t root_block;
static uint32_t root_size;

static uint32_t
both32(const uint8_t *p)
{
	/* both byte orders are recorded : the big endian one is read */
	return ((uint32_t) p[4] << 24) | ((uint32_t) p[5] << 16)
			| ((uint32_t) p[6] << 8) | p[7];
}

static int
read_block(uint32_t block, uint32_t address)
{
	return disk_read(disk, (uint64_t) block * SECTORS, SECTORS, address);
}

static int
mount(const struct disk *d)
{
	const uint8_t *b = (const uint8_t *) FS_SUPER;

	disk = d;

	if (read_block(16, FS_SUPER) != 0 || b[0] != 1
			|| memcmp(b + 1, "CD001", 5) != 0)
	{
		return 1;
	}

	if (b[128] != 0 || b[129] != 8 || b[156] < RECORD_MIN)
	{
		print("ISO9660: only blocks of 2048 bytes are read\n");
		return -1;
	}

	root_block = both32(b + 156 + 2);
	root_size = both32(b + 156 + 10);
	return 0;
}

static uint64_t
root(void)
{
	return ((uint64_t) root_size << 32) | DIRECTORY | root_block;
}

static int
status(uint64_t id, struct node *n)
{
	n->id = id;
	n->size = id >> 32;
	n->type = ((uint32_t) id & DIRECTORY) ? FS_DIR : FS_FILE;
	return 0;
}

/* The name of Rock Ridge of the record r of length bytes, added to name.
   1 : there is one. */
static int
rock_name(const uint8_t *r, unsigned length, unsigned at, char *name)
{
	unsigned n = 0;
	int found = 0;

	/* the entries : signature (2), length, version */
	while(at + 4 <= length)
	{
		unsigned l = r[at + 2];

		if (l < 4 || at + l > length)
		{
			break;
		}

		if (r[at] == 'N' && r[at + 1] == 'M' && l >= 5 && (r[at + 4] & 6) == 0)
		{
			unsigned i;

			for(i = 5; i < l && n < NAME_MAX; i++)
			{
				name[n++] = (char) r[at + i];
			}

			found = 1;
		}

		at += l;
	}

	name[n] = '\0';
	return found && n > 0;
}

/* The name of ISO9660 : without the version ";1" nor a final point */
static void
plain_name(const uint8_t *p, unsigned l, char *name)
{
	unsigned n;

	for(n = 0; n < l && n < NAME_MAX && p[n] != ';'; n++)
	{
		name[n] = (char) p[n];
	}

	if (n > 0 && name[n - 1] == '.')
	{
		n--;
	}

	name[n] = '\0';
}

static int
directory(uint64_t id, entry_fn f, void *context)
{
	static char name[NAME_MAX + 1];
	const uint8_t *b = (const uint8_t *) FS_DIRECTORY;
	uint32_t block = (uint32_t) id & ~DIRECTORY;
	uint32_t size = (uint32_t) (id >> 32);
	uint32_t done;

	if (size > DIRECTORY_MAX)
	{
		return -1;
	}

	for(done = 0; done < size; done += BLOCK, block++)
	{
		unsigned at = 0;

		if (interrupted() || read_block(block, FS_DIRECTORY) != 0)
		{
			return -1;
		}

		/* a record never crosses a block ; a zero ends the block */
		while(at + RECORD_MIN <= BLOCK && b[at] != 0)
		{
			const uint8_t *r = b + at;
			unsigned length = r[0];
			unsigned l = r[32];
			unsigned system;
			uint32_t first;
			uint32_t bytes;
			uint64_t child;

			if (length < RECORD_MIN || at + length > BLOCK || 33 + l > length)
			{
				return -1;
			}

			at += length;

			/* "." and ".." are the names 0 and 1 */
			if (l == 1 && r[33] < 2)
			{
				continue;
			}

			system = 33 + l + ((l & 1) == 0);

			if (!rock_name(r, length, system, name))
			{
				plain_name(r + 33, l, name);
			}

			first = both32(r + 2);
			bytes = both32(r + 10);
			child = ((uint64_t) bytes << 32) | first;

			if ((r[25] & 2) != 0)
			{
				child |= DIRECTORY;
			}

			if (name[0] != '\0' && f(name, child, 1, context) != 0)
			{
				return 0;
			}
		}
	}

	return 0;
}

static int
contents(const struct node *n, data_fn f, void *context)
{
	uint32_t block = (uint32_t) n->id & ~DIRECTORY;
	uint32_t left = (uint32_t) n->size;

	while(left > 0)
	{
		unsigned part = (left < BLOCK) ? (unsigned) left : BLOCK;

		if (read_block(block++, FS_DATA) != 0)
		{
			return -1;
		}

		if (f((const uint8_t *) FS_DATA, part, context) != 0)
		{
			return 1;
		}

		left -= part;
	}

	return 0;
}

/* the names are compared without case : those of ISO9660 are in capitals */
const struct filesystem iso_fs = {
	"ISO9660", mount, root, status, directory, contents, 1
};
