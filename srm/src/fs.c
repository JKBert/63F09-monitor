/* fs.c : ls and cat over the file systems of a disk : names, paths, symbolic links.
   Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#include "fs.h"

#define PATH_MAX        512
#define DEPTH           32
#define LINKS           8
#define ENTRIES         4096

static const struct filesystem *const filesystems[] = { &ods09_fs, &fat_fs };

struct search
{
    const char  *name;
    unsigned    length;
    int         fold, found;
    uint64_t    id;
};

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char) (c + 32) : c;
}

static int match(const char *name, uint64_t id, void *context)
{
    struct search   *s = context;
    unsigned        i;

    for(i = 0; i < s->length; i++)
    {
        if(s->fold ? lower(name[i]) != lower(s->name[i]) : name[i] != s->name[i])
        {
            return 0;
        }
    }

    if(name[i] != '\0')
    {
        return 0;
    }

    s->id = id;
    s->found = 1;
    return 1;
}

struct gather
{
    char        *p;
    unsigned    n, size;
};

static int gather_bytes(const uint8_t *data, unsigned n, void *context)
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
static int link_target(const struct filesystem *fs, const struct node *n, char *target)
{
    struct gather g = { target, 0, PATH_MAX };

    target[0] = '\0';
    return (n->size >= PATH_MAX || fs->read(n, gather_bytes, &g) != 0) ? -1 : 0;
}

/* The node of a path, links followed.  0 : found. */
static int lookup(const struct filesystem *fs, const char *path, struct node *n)
{
    static char     left[PATH_MAX], target[PATH_MAX];
    uint64_t        stack[DEPTH];
    unsigned        depth = 0, links = 0;
    char            *p = left;

    if(strlen(path) >= PATH_MAX)
    {
        return -1;
    }

    strcpy(left, path);
    stack[0] = fs->root();

    for(;;)
    {
        struct search   s;

        while(*p == '/')
        {
            p++;
        }

        if(*p == '\0')
        {
            return fs->stat(stack[depth], n);
        }

        s.name = p;

        for(s.length = 0; p[s.length] != '\0' && p[s.length] != '/'; s.length++)
        {
        }

        p += s.length;

        if(s.length == 1 && s.name[0] == '.')
        {
            continue;
        }

        if(s.length == 2 && s.name[0] == '.' && s.name[1] == '.')
        {
            depth -= (depth > 0);
            continue;
        }

        s.fold = fs->fold;
        s.found = 0;

        if(fs->directory(stack[depth], match, &s) != 0 || !s.found || fs->stat(s.id, n) != 0)
        {
            return -1;
        }

        if(n->type == FS_LINK)
        {
            size_t l, rest = strlen(p);

            if(++links > LINKS || link_target(fs, n, target) != 0 || (l = strlen(target)) + rest >= PATH_MAX)
            {
                return -1;
            }

            memmove(left + l, p, rest + 1);
            memcpy(left, target, l);
            p = left;

            if(left[0] == '/')
            {
                depth = 0;
            }

            continue;
        }

        if(*p == '\0')
        {
            return 0;
        }

        if(n->type != FS_DIR || depth + 1 >= DEPTH)
        {
            return -1;
        }

        stack[++depth] = s.id;
    }
}

/* [device] [path] ; without device, the variable bootdef_dev.  The disk is opened and its file system mounted. */
static const struct filesystem *open_volume(int argc, char **argv, const char **path, const char *usage)
{
    const char          *device = 0;
    unsigned            i;

    *path = 0;

    for(i = 1; i < (unsigned) argc; i++)
    {
        if(argv[i][0] == '/' && *path == 0)
        {
            *path = argv[i];
        }
        else if(device == 0 && *path == 0)
        {
            device = argv[i];
        }
        else
        {
            print("%s\n", usage);
            return 0;
        }
    }

    if(device == 0)
    {
        device = get_variable("bootdef_dev");

        if(device[0] == '\0')
        {
            print("no device: give one (show device), or set bootdef_dev\n");
            return 0;
        }
    }

    return fs_open(device);
}

const struct filesystem *fs_open(const char *device)
{
    static struct disk  d;
    unsigned            i;

    if(disk_open(device, &d) != 0)
    {
        return 0;
    }

    for(i = 0; i < sizeof filesystems / sizeof filesystems[0]; i++)
    {
        int r = filesystems[i]->mount(&d);

        if(r == 0)
        {
            return filesystems[i];
        }

        if(r < 0)
        {
            return 0;
        }
    }

    print("no file system known there (ODS/09, FAT16, FAT32)\n");
    return 0;
}

int fs_find(const struct filesystem *fs, const char *path, struct node *n)
{
    return lookup(fs, path, n);
}

/* ------------------------------------------------------------------ ls */
struct entry
{
    uint64_t    id;
    char        name[NAME_MAX + 1];
};

struct list
{
    struct entry    *e;
    uint16_t        *order;
    unsigned        n;
};

static int collect(const char *name, uint64_t id, void *context)
{
    struct list *l = context;

    if(strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
    {
        return 0;
    }

    l->e[l->n].id = id;
    strcpy(l->e[l->n].name, name);
    l->order[l->n] = (uint16_t) l->n;
    return ++l->n == ENTRIES;
}

static void show_entry(const struct filesystem *fs, const char *name, const struct node *n)
{
    static char target[PATH_MAX];
    char        type = (n->type == FS_DIR) ? 'd' : (n->type == FS_LINK) ? 'l' : '-';

    if((n->size >> 32) != 0)
    {
        print("%c %9u MB  %s", type, (uint32_t) (n->size >> 20), name);
    }
    else
    {
        print("%c %12u  %s", type, (uint32_t) n->size, name);
    }

    if(n->type == FS_LINK && link_target(fs, n, target) == 0)
    {
        print(" -> %s", target);
    }

    print("\n");
}

void list_files(int argc, char **argv)
{
    const struct filesystem *fs;
    const char              *path;
    struct node             n;
    struct list             l;
    unsigned                i, j, gap;

    fs = open_volume(argc, argv, &path, "ls [device] [path]");

    if(fs == 0)
    {
        return;
    }

    if(path == 0)
    {
        path = "/";
    }

    if(lookup(fs, path, &n) != 0)
    {
        print("%s: not found\n", path);
        return;
    }

    if(n.type != FS_DIR)
    {
        show_entry(fs, path, &n);
        return;
    }

    l.e = (struct entry *) FS_NAMES;
    l.order = (uint16_t *) (FS_NAMES + ENTRIES * sizeof (struct entry));
    l.n = 0;

    if(fs->directory(n.id, collect, &l) != 0)
    {
        print("%s: cannot be read\n", path);
        return;
    }

    for(gap = l.n / 2; gap > 0; gap /= 2)       /* in the order of the names */
    {
        for(i = gap; i < l.n; i++)
        {
            uint16_t k = l.order[i];

            for(j = i; j >= gap && strcmp(l.e[l.order[j - gap]].name, l.e[k].name) > 0; j -= gap)
            {
                l.order[j] = l.order[j - gap];
            }

            l.order[j] = k;
        }
    }

    for(i = 0; i < l.n && !interrupted(); i++)
    {
        const struct entry *e = &l.e[l.order[i]];

        if(fs->stat(e->id, &n) != 0)
        {
            print("?               %s\n", e->name);
            continue;
        }

        show_entry(fs, e->name, &n);
    }

    if(l.n == ENTRIES)
    {
        print("(only the first %u entries)\n", ENTRIES);
    }
}

/* ------------------------------------------------------------------ cat */
static int to_console(const uint8_t *data, unsigned n, void *context)
{
    char    *last = context;

    while(n-- > 0)
    {
        char c = (char) *data++;

        if(c == '\r')
        {
            continue;
        }

        if((uint8_t) c < ' ' && c != '\n' && c != '\t')
        {
            c = '.';
        }

        put_char(c);
        *last = c;
    }

    return interrupted();
}

void type_file(int argc, char **argv)
{
    const struct filesystem *fs;
    const char              *path;
    struct node             n;
    char                    last = '\n';

    fs = open_volume(argc, argv, &path, "cat [device] path");

    if(fs == 0)
    {
        return;
    }

    if(path == 0)
    {
        print("cat [device] path\n");
    }
    else if(lookup(fs, path, &n) != 0)
    {
        print("%s: not found\n", path);
    }
    else if(n.type != FS_FILE)
    {
        print("%s: not a file\n", path);
    }
    else
    {
        if(fs->read(&n, to_console, &last) < 0)
        {
            print("\n%s: cannot be read", path);
            last = 0;
        }

        if(last != '\n')
        {
            print("\n");
        }
    }
}

/* ------------------------------------------------------------------ a whole file in memory */
struct load
{
    uint8_t     *to;
    uint32_t    n, max;
};

static int to_memory(const uint8_t *data, unsigned n, void *context)
{
    struct load *l = context;

    if(n > l->max - l->n)
    {
        return 1;
    }

    memcpy(l->to + l->n, data, n);
    l->n += n;
    return 0;
}

/* [device] path, of at most max bytes, to address ; 0 : done, else a message is printed. */
int load_file(int argc, char **argv, uint32_t address, uint32_t max, uint32_t *length, const char *usage)
{
    const struct filesystem *fs;
    const char              *path;
    struct load             l = { (uint8_t *) address, 0, max };
    struct node             n;
    int                     r;

    fs = open_volume(argc, argv, &path, usage);

    if(fs == 0)
    {
        return -1;
    }

    if(path == 0)
    {
        print("%s\n", usage);
    }
    else if(lookup(fs, path, &n) != 0)
    {
        print("%s: not found\n", path);
    }
    else if(n.type != FS_FILE || n.size > max)
    {
        print("%s: not a file, or too big\n", path);
    }
    else if((r = fs->read(&n, to_memory, &l)) != 0 || l.n != n.size)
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
