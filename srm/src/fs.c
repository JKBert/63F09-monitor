/* fs.c : ls and cat over the file systems of a disk : names, paths, symbolic
   links.
   Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#include "net.h"

#define PATH_MAX        512
#define DEPTH           32
#define LINKS           8
#define ENTRIES         4096

static const struct filesystem *const filesystems[] =
		{ &ods09_fs, &fat_fs, &iso_fs };

struct search
{
	const char *name;
	unsigned length;
	int fold;
	int found;
	int versions;				/* the whole directory has to be read */
	uint32_t version;			/* the highest one seen */
	uint64_t id;
};

static uint32_t
lower(uint32_t c)
{
	return ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7))
			? c + 32 : c;
}

static int
match(const char *name, uint64_t id, uint32_t version, void *context)
{
	struct search *s = context;
	const uint8_t *a = (const uint8_t *) name;
	const uint8_t *b = (const uint8_t *) s->name;
	unsigned left = (unsigned) strlen(name);
	unsigned i = 0;

	/* by characters : a path typed is in Latin-1, a name of a disk in UTF-8
	   or in Latin-1 */
	while(i < s->length && left != 0)
	{
		uint32_t x;
		uint32_t y;
		unsigned used = utf8_next(a, left, &x);
		unsigned typed = utf8_next(b + i, s->length - i, &y);

		if (used == 0)
		{
			used = 1;
		}

		if (typed == 0)
		{
			typed = 1;
		}

		if (s->fold ? lower(x) != lower(y) : x != y)
		{
			return 0;
		}

		a += used;
		left -= used;
		i += typed;
	}

	if (i < s->length || left != 0)
	{
		return 0;
	}

	if (!s->found || version > s->version)
	{
		s->id = id;
		s->version = version;
		s->found = 1;
	}

	return !s->versions;
}

struct gather
{
	char *p;
	unsigned n;
	unsigned size;
};

static int
gather_bytes(const uint8_t *data, unsigned n, void *context)
{
	struct gather *g = context;

	while(n-- > 0 && g->n < g->size - 1)
	{
		g->p[g->n++] = (char) *data++;
	}

	g->p[g->n] = '\0';
	return 0;
}

/* The target of a link into target (PATH_MAX bytes) ; 0 : read. */
static int
link_target(const struct filesystem *fs, const struct node *n, char *target)
{
	struct gather g = { target, 0, PATH_MAX };

	target[0] = '\0';
	return (n->size >= PATH_MAX || fs->read(n, gather_bytes, &g) != 0) ? -1 : 0;
}

/* The node of a path, links followed.  0 : found. */
static int
lookup(const struct filesystem *fs, const char *path, struct node *n)
{
	static char left[PATH_MAX];
	static char target[PATH_MAX];
	uint64_t stack[DEPTH];
	unsigned depth = 0;
	unsigned links = 0;
	char *p = left;

	if (fs == &tftp_fs)			/* the server finds the file */
	{
		return net_find(path, n);
	}

	if (strlen(path) >= PATH_MAX)
	{
		return -1;
	}

	strcpy(left, path);
	stack[0] = fs->root();

	for(;;)
	{
		struct search s;

		while(*p == '/')
		{
			p++;
		}

		if (*p == '\0')
		{
			return fs->stat(stack[depth], n);
		}

		s.name = p;

		for(s.length = 0; p[s.length] != '\0' && p[s.length] != '/'; s.length++)
		{
		}

		p += s.length;

		if (s.length == 1 && s.name[0] == '.')
		{
			continue;
		}

		if (s.length == 2 && s.name[0] == '.' && s.name[1] == '.')
		{
			depth -= (depth > 0);
			continue;
		}

		s.fold = fs->fold;
		s.found = 0;
		s.version = 0;
		s.versions = (fs == &ods09_fs);

		if (fs->directory(stack[depth], match, &s) != 0 || !s.found ||
				fs->stat(s.id, n) != 0)
		{
			return -1;
		}

		if (n->type == FS_LINK)
		{
			size_t l;
			size_t rest = strlen(p);

			if (++links > LINKS || link_target(fs, n, target) != 0 ||
					(l = strlen(target)) + rest >= PATH_MAX)
			{
				return -1;
			}

			memmove(left + l, p, rest + 1);
			memcpy(left, target, l);
			p = left;

			if (left[0] == '/')
			{
				depth = 0;
			}

			continue;
		}

		if (*p == '\0')
		{
			return 0;
		}

		if (n->type != FS_DIR || depth + 1 >= DEPTH)
		{
			return -1;
		}

		stack[++depth] = s.id;
	}
}

/* [device] [path] ; without device, the variable bootdef_dev. The disk is
   opened and its file system mounted. */
static const struct filesystem *
open_volume(int argc, char **argv, const char **path, const char *usage)
{
	const char *device = 0;
	unsigned i;

	*path = 0;

	for(i = 1; i < (unsigned) argc; i++)
	{
		/* on the network a name need not begin by a / */
		if (*path == 0 && (argv[i][0] == '/' || (device != 0 &&
								net_device(device))))
		{
			*path = argv[i];
		}
		else if (device == 0 && *path == 0)
		{
			device = argv[i];
		}
		else
		{
			print("%s\n", usage);
			return 0;
		}
	}

	if (device == 0)
	{
		device = get_variable("bootdef_dev");

		if (device[0] == '\0')
		{
			print("no device: give one (show device), or set bootdef_dev\n");
			return 0;
		}
	}

	return fs_open(device);
}

const struct filesystem *
fs_open(const char *device)
{
	static struct disk d;
	unsigned i;

	if (net_device(device))
	{
		return net_open(device) == 0 ? &tftp_fs : 0;
	}

	if (disk_open(device, &d) != 0)
	{
		return 0;
	}

	for(i = 0; i < sizeof filesystems / sizeof filesystems[0]; i++)
	{
		int r = filesystems[i]->mount(&d);

		if (r == 0)
		{
			return filesystems[i];
		}

		if (r < 0)
		{
			return 0;
		}
	}

	print("no file system known there (ODS/09, FAT16, FAT32, ISO9660)\n");
	return 0;
}

int
fs_find(const struct filesystem *fs, const char *path, struct node *n)
{
	return lookup(fs, path, n);
}

/* ------------------------------------------------------------------ ls */
struct entry
{
	uint64_t id;
	uint32_t version;
	char name[NAME_MAX + 1];
};

struct list
{
	struct entry *e;
	uint16_t *order;
	unsigned n;
};

static int
collect(const char *name, uint64_t id, uint32_t version, void *context)
{
	struct list *l = context;

	if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
	{
		return 0;
	}

	/* one line by name : the versions of a file mostly follow each other */
	if (l->n != 0 && strcmp(l->e[l->n - 1].name, name) == 0)
	{
		if (version > l->e[l->n - 1].version)
		{
			l->e[l->n - 1].id = id;
			l->e[l->n - 1].version = version;
		}

		return 0;
	}

	l->e[l->n].id = id;
	l->e[l->n].version = version;
	strcpy(l->e[l->n].name, name);
	l->order[l->n] = (uint16_t) l->n;
	return ++l->n == ENTRIES;
}

/* a name of a disk on the screen : no control character */
static void
print_name(const char *name)
{
	const uint8_t *p = (const uint8_t *) name;
	unsigned left = (unsigned) strlen(name);

	while(left != 0)
	{
		uint32_t c;
		unsigned used = utf8_next(p, left, &c);

		if (used == 0)
		{
			used = 1;				/* cut : read as Latin-1 */
		}

		put_char((c < ' ' || (c >= 127 && c < 0xA0) || c > 0xFF)
				? '?' : (char) c);
		p += used;
		left -= used;
	}
}

static void
show_entry(const struct filesystem *fs, const char *name, const struct node *n)
{
	static char target[PATH_MAX];
	char type = (n->type == FS_DIR) ? 'd' : (n->type == FS_LINK) ? 'l' : '-';

	if ((n->size >> 32) != 0)
	{
		print("%c %9u MB  ", type, (uint32_t) (n->size >> 20));
	}
	else
	{
		print("%c %12u  ", type, (uint32_t) n->size);
	}

	print_name(name);

	if (n->type == FS_LINK && link_target(fs, n, target) == 0)
	{
		print(" -> ");
		print_name(target);
	}

	print("\n");
}

void
list_files(int argc, char **argv)
{
	const struct filesystem *fs;
	const char *path;
	struct node n;
	struct list l;
	unsigned i;
	unsigned j;
	unsigned gap;

	fs = open_volume(argc, argv, &path, "ls [device] [path]");

	if (fs == 0)
	{
		return;
	}

	if (fs == &tftp_fs)
	{
		print("ls: a server cannot be listed\n");
		return;
	}

	if (path == 0)
	{
		path = "/";
	}

	if (lookup(fs, path, &n) != 0)
	{
		print("%s: not found\n", path);
		return;
	}

	if (n.type != FS_DIR)
	{
		show_entry(fs, path, &n);
		return;
	}

	l.e = (struct entry *) FS_NAMES;
	l.order = (uint16_t *) (FS_NAMES + ENTRIES * sizeof(struct entry));
	l.n = 0;

	if (fs->directory(n.id, collect, &l) != 0)
	{
		print("%s: cannot be read\n", path);
		return;
	}

	for(gap = l.n / 2; gap > 0; gap /= 2)	/* in the order of the names */
	{
		for(i = gap; i < l.n; i++)
		{
			uint16_t k = l.order[i];

			for(j = i;
					j >= gap &&
					strcmp(l.e[l.order[j - gap]].name, l.e[k].name) > 0;
					j -= gap)
			{
				l.order[j] = l.order[j - gap];
			}

			l.order[j] = k;
		}
	}

	for(i = 0; i < l.n && !interrupted(); i++)
	{
		const struct entry *e = &l.e[l.order[i]];

		/* versions apart, in two blocks : the sort brought them together */
		while(i + 1 < l.n && strcmp(l.e[l.order[i + 1]].name, e->name) == 0)
		{
			i++;

			if (l.e[l.order[i]].version > e->version)
			{
				e = &l.e[l.order[i]];
			}
		}

		if (fs->stat(e->id, &n) != 0)
		{
			print("?               ");
			print_name(e->name);
			print("\n");
			continue;
		}

		show_entry(fs, e->name, &n);
	}

	if (l.n == ENTRIES)
	{
		print("(only the first %u entries)\n", ENTRIES);
	}
}

/* ------------------------------------------------------------------ cat */
/* A file on the console : UTF-8, or Latin-1.  A sequence may be cut between two
   calls. */
struct typed
{
	uint8_t part[4];
	unsigned n;
	char last;
};

static void
type_code(struct typed *t, uint32_t c)
{
	if (c == '\r')
	{
		return;
	}

	if (c < ' ' && c != '\n' && c != '\t')
	{
		c = '.';
	}

	t->last = (char) (c > 0xFF ? '?' : c);
	put_char(t->last);
}

/* end : no more byte will come */
static void
type_pending(struct typed *t, int end)
{
	while(t->n != 0)
	{
		uint32_t c;
		unsigned used = utf8_next(t->part, t->n, &c);
		unsigned i;

		if (used == 0)
		{
			if (!end)
			{
				return;
			}

			used = 1;
		}

		type_code(t, c);
		t->n -= used;

		for(i = 0; i < t->n; i++)
		{
			t->part[i] = t->part[i + used];
		}
	}
}

static int
to_console(const uint8_t *data, unsigned n, void *context)
{
	struct typed *t = context;

	while(n-- > 0)
	{
		t->part[t->n++] = *data++;
		type_pending(t, 0);
	}

	return interrupted();
}

void
type_file(int argc, char **argv)
{
	const struct filesystem *fs;
	const char *path;
	struct node n;
	struct typed typed = {{0}, 0, '\n'};

	fs = open_volume(argc, argv, &path, "cat [device] path");

	if (fs == 0)
	{
		return;
	}

	if (path == 0)
	{
		print("cat [device] path\n");
	}
	else if (lookup(fs, path, &n) != 0)
	{
		print("%s: not found\n", path);
	}
	else if (n.type != FS_FILE)
	{
		print("%s: not a file\n", path);
	}
	else
	{
		if (fs->read(&n, to_console, &typed) < 0)
		{
			type_pending(&typed, 1);
			print("\n%s: cannot be read", path);
			typed.last = 0;
		}

		type_pending(&typed, 1);

		if (typed.last != '\n')
		{
			print("\n");
		}
	}
}

/* ------------------------------------------------------------------ a whole
   file in memory */
struct load
{
	uint8_t *to;
	uint32_t n;
	uint32_t max;
};

static int
to_memory(const uint8_t *data, unsigned n, void *context)
{
	struct load *l = context;

	if (n > l->max - l->n)
	{
		return 1;
	}

	memcpy(l->to + l->n, data, n);
	l->n += n;
	return 0;
}

/* [device] path, of at most max bytes, to address ; 0 : done, else a message is
   printed. */
int
load_file(int argc, char **argv, uint32_t address, uint32_t max,
		uint32_t *length, const char *usage)
{
	const struct filesystem *fs;
	const char *path;
	struct load l = { (uint8_t *) address, 0, max };
	struct node n;
	int r;

	fs = open_volume(argc, argv, &path, usage);

	if (fs == 0)
	{
		return -1;
	}

	if (path == 0)
	{
		print("%s\n", usage);
	}
	else if (lookup(fs, path, &n) != 0)
	{
		print("%s: not found\n", path);
	}
	else if (n.type != FS_FILE || n.size > max)
	{
		print("%s: not a file, or too big\n", path);
	}
	else if ((r = fs->read(&n, to_memory, &l)) != 0 || l.n != n.size)
	{
		print("%s: cannot be read\n", path);
	}
	else
	{
		*length = l.n;
		return 0;
	}

	return -1;
}
