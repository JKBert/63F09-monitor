/* ods09.c : ODS/09, read only (SPEC_ODS09.md of ~/cvs/gcc/ods09, sections 6 and 13).  Every number is big endian.  The journal is
   not replayed : a volume which was not unmounted may show metadata older than its last transaction.
   Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#include "fs.h"

#define BLOCK           4096
#define SECTORS         8                   /* by block */
#define EXTENTS         30                  /* of a file kept at once : the header and 4 extensions */

struct extent
{
    uint64_t    logical, physical;
    uint32_t    count, flags;
};

struct map
{
    uint64_t        size;
    uint32_t        mode;
    unsigned        flags, extents;
    struct extent   e[EXTENTS];
};

static const struct disk    *disk;
static struct map           index_map;      /* the extents of INDEXF.SYS */
static uint64_t             cached = ~0ULL; /* block of the index in FS_HEADER */

#define CRC_TABLE       ((uint64_t *) FS_TABLE)

static uint16_t be16(const uint8_t *p)
{
    return (uint16_t) ((p[0] << 8) | p[1]);
}

static uint32_t be32(const uint8_t *p)
{
    return ((uint32_t) be16(p) << 16) | be16(p + 2);
}

static uint64_t be64(const uint8_t *p)
{
    return ((uint64_t) be32(p) << 32) | be32(p + 4);
}

/* CRC-64/XZ ; the 8 bytes at skip count as zeros */
static uint64_t crc64(const uint8_t *p, unsigned n, unsigned skip)
{
    uint64_t    c = ~0ULL;
    unsigned    i;

    for(i = 0; i < n; i++)
    {
        uint8_t b = (i >= skip && i < skip + 8) ? 0 : p[i];

        c = CRC_TABLE[(uint8_t) c ^ b] ^ (c >> 8);
    }

    return ~c;
}

static void crc64_table(void)
{
    unsigned    i, k;

    for(i = 0; i < 256; i++)
    {
        uint64_t c = i;

        for(k = 0; k < 8; k++)
        {
            c = (c >> 1) ^ ((c & 1) ? 0xC96C5795D7870F42ULL : 0);
        }

        CRC_TABLE[i] = c;
    }
}

static int read_block(uint64_t block, uint32_t address)
{
    return disk_read(disk, block * SECTORS, SECTORS, address);
}

static int block_good(const uint8_t *b)
{
    return crc64(b, 4088, BLOCK) == be64(b + 4088);
}

/* The extents of a header added to the map ; 0 : done. */
static int add_extents(struct map *m, const uint8_t *h)
{
    unsigned    i, n = be16(h + 72);

    if(n > 6 || m->extents + n > EXTENTS)
    {
        return -1;
    }

    for(i = 0; i < n; i++)
    {
        const uint8_t   *p = h + 104 + 24 * i;
        struct extent   *e = &m->e[m->extents++];

        e->logical = be64(p);
        e->physical = be64(p + 8);
        e->count = be32(p + 16);
        e->flags = be32(p + 20);
    }

    return 0;
}

/* The block of the file at the logical block n : its number on the volume, 0 for a hole or a block not written. */
static uint64_t where(const struct map *m, uint64_t n)
{
    unsigned i;

    for(i = 0; i < m->extents; i++)
    {
        const struct extent *e = &m->e[i];

        if(n >= e->logical && n - e->logical < e->count)
        {
            return (e->flags & 2) ? 0 : e->physical + (n - e->logical);
        }
    }

    return 0;
}

/* The 256 bytes of the header of the place slot of a block of the index, checked ; 0 : not good. */
static const uint8_t *header_at(uint64_t block, unsigned slot, uint64_t fid)
{
    const uint8_t   *h = (const uint8_t *) FS_HEADER + 256 * slot;

    if(block == 0)
    {
        return 0;
    }

    if(block != cached)
    {
        cached = ~0ULL;

        if(read_block(block, FS_HEADER) != 0)
        {
            return 0;
        }

        cached = block;
    }

    return (be64(h) == fid && crc64(h, 256, 96) == be64(h + 96)) ? h : 0;
}

static const uint8_t *header(uint64_t fid)
{
    return header_at(where(&index_map, fid / 16), (unsigned) (fid % 16), fid);
}

/* The whole list of extents of the file fid ; 0 : done. */
static int file_map(uint64_t fid, struct map *m)
{
    const uint8_t   *h = header(fid);
    uint64_t        next;

    if(h == 0 || h[76] != 1 || be32(h + 60) == 0)
    {
        return -1;
    }

    m->size = be64(h + 16);
    m->mode = be32(h + 56);
    m->flags = be16(h + 74);
    m->extents = 0;
    next = be64(h + 80);

    if((m->flags & 2) != 0)                 /* short symbolic link : its target in the header */
    {
        return 0;
    }

    if(add_extents(m, h) != 0)
    {
        return -1;
    }

    while(next != 0)
    {
        h = header(next);

        if(h == 0 || h[76] != 2 || add_extents(m, h) != 0)
        {
            return -1;
        }

        next = be64(h + 80);
    }

    return 0;
}

static int home_good(const uint8_t *h)
{
    return memcmp(h, "ODS09HOM", 8) == 0 && block_good(h);
}

static int mount(const struct disk *d)
{
    const uint8_t   *h = (const uint8_t *) FS_SUPER;
    const uint8_t   *x;
    uint64_t        first, blocks;

    disk = d;
    cached = ~0ULL;
    crc64_table();

    if(read_block(0, FS_SUPER) != 0)
    {
        return 1;
    }

    if(!home_good(h))
    {
        /* the copy, in the last block */
        blocks = d->sectors / SECTORS;

        if(blocks < 2 || read_block(blocks - 1, FS_SUPER) != 0 || !home_good(h))
        {
            return 1;
        }

        print("ODS/09: home block taken from its copy\n");
    }

    if(be32(h + 8) != 1 || be32(h + 12) != BLOCK || be32(h + 196) != 0)
    {
        print("ODS/09: a format or a feature which the console does not know\n");
        return -1;
    }

    /* the header of INDEXF.SYS is the first of its first extent */
    first = be64(h + 128);
    index_map.extents = 0;
    x = header_at(first, 0, 0);

    if(x == 0 || add_extents(&index_map, x) != 0)
    {
        print("ODS/09: the index cannot be read\n");
        return -1;
    }

    if(be64(x + 80) != 0)
    {
        uint64_t next = be64(x + 80);

        /* the extensions of the index are in its first extent */
        while(next != 0 && next < 16)
        {
            x = header_at(first, (unsigned) next, next);

            if(x == 0 || add_extents(&index_map, x) != 0)
            {
                print("ODS/09: the index cannot be read\n");
                return -1;
            }

            next = be64(x + 80);
        }
    }

    return 0;
}

static uint64_t root(void)
{
    return 1;
}

static int status(uint64_t fid, struct node *n)
{
    struct map  m;

    if(file_map(fid, &m) != 0)
    {
        return -1;
    }

    n->id = fid;
    n->size = m.size;
    n->type = ((m.mode & 0170000) == 0040000) ? FS_DIR : ((m.mode & 0170000) == 0120000) ? FS_LINK : FS_FILE;
    return 0;
}

/* The content of a file, block by block ; 1 : stopped by f. */
static int contents(const struct node *n, data_fn f, void *context)
{
    struct map  m;
    uint64_t    block = 0, left;

    if(file_map(n->id, &m) != 0)
    {
        return -1;
    }

    if((m.flags & 2) != 0)
    {
        const uint8_t *h = header(n->id);

        return (h == 0 || m.size > 144) ? -1 : f(h + 104, (unsigned) m.size, context);
    }

    for(left = m.size; left > 0; block++)
    {
        unsigned    part = (left < BLOCK) ? (unsigned) left : BLOCK;
        uint64_t    at = where(&m, block);

        if(at == 0)
        {
            memset((void *) FS_DATA, 0, BLOCK);
        }
        else if(read_block(at, FS_DATA) != 0)
        {
            return -1;
        }

        if(f((const uint8_t *) FS_DATA, part, context) != 0)
        {
            return 1;
        }

        left -= part;
    }

    return 0;
}

static int directory(uint64_t fid, entry_fn f, void *context)
{
    static char     name[NAME_MAX + 1];
    const uint8_t   *b = (const uint8_t *) FS_DIRECTORY;
    struct map      m;
    uint64_t        block;

    if(file_map(fid, &m) != 0 || (m.mode & 0170000) != 0040000)
    {
        return -1;
    }

    for(block = 0; block < m.size / BLOCK; block++)
    {
        unsigned    at = 0;

        if(read_block(where(&m, block), FS_DIRECTORY) != 0 || !block_good(b))
        {
            return -1;
        }

        /* the nodes of an indexed directory look like a free entry : the leaves are read one after the other */
        while(at + 12 <= 4088)
        {
            unsigned    length = be16(b + at + 8), l = b[at + 10];

            if(length < 8 || at + length > 4088 || 12 + l > length)
            {
                return -1;
            }

            if(l != 0)
            {
                memcpy(name, b + at + 12, l);
                name[l] = '\0';

                if(f(name, be64(b + at), context) != 0)
                {
                    return 0;
                }
            }

            at += length;
        }
    }

    return 0;
}

const struct filesystem ods09_fs = { "ODS/09", mount, root, status, directory, contents, 0 };
