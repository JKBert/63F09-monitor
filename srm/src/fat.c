/* fat.c : FAT16 and FAT32, read only, with the long names.  Every number is little endian.
   An identifier : size << 32 | 1 << 31 for a directory | first cluster (0 : the root of a FAT16).
   Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#include "fs.h"

#define DIRECTORY       0x80000000UL

static const struct disk    *disk;
static int                  wide;                       /* FAT32 */
static unsigned             per_cluster;                /* sectors */
static uint32_t             fat_at, root_at, root_sectors, data_at, clusters, root_cluster;
static uint32_t             cached = 0xFFFFFFFFUL;      /* sector of the FAT in FS_TABLE */

static unsigned le16(const uint8_t *p)
{
    return (unsigned) (p[0] | (p[1] << 8));
}

static uint32_t le32(const uint8_t *p)
{
    return le16(p) | ((uint32_t) le16(p + 2) << 16);
}

static int mount(const struct disk *d)
{
    const uint8_t   *b = (const uint8_t *) FS_SUPER;
    uint32_t        total, fat_size;
    unsigned        reserved, fats, entries;

    disk = d;
    cached = 0xFFFFFFFFUL;

    if(disk_read(d, 0, 1, FS_SUPER) != 0 || b[510] != 0x55 || b[511] != 0xAA || le16(b + 11) != 512
            || (b[0] != 0xEB && b[0] != 0xE9))
    {
        return 1;
    }

    per_cluster = b[13];
    reserved = le16(b + 14);
    fats = b[16];
    entries = le16(b + 17);
    total = le16(b + 19) != 0 ? le16(b + 19) : le32(b + 32);
    fat_size = le16(b + 22) != 0 ? le16(b + 22) : le32(b + 36);

    if(per_cluster == 0 || (per_cluster & (per_cluster - 1)) != 0 || reserved == 0 || fats == 0 || fat_size == 0 || total == 0)
    {
        return 1;
    }

    fat_at = reserved;
    root_sectors = (entries * 32 + 511) / 512;
    root_at = reserved + fats * fat_size;
    data_at = root_at + root_sectors;

    if(total <= data_at)
    {
        return 1;
    }

    clusters = (total - data_at) / per_cluster;
    wide = (le16(b + 22) == 0);
    root_cluster = wide ? le32(b + 44) : 0;

    if(!wide && clusters < 4085)
    {
        print("FAT12 is not read\n");
        return -1;
    }

    return 0;
}

/* The cluster after c ; 0 : none, or not good. */
static uint32_t next(uint32_t c)
{
    const uint8_t   *t = (const uint8_t *) FS_TABLE;
    uint32_t        at = c * (wide ? 4 : 2), sector = fat_at + at / 512, v;

    if(sector != cached)
    {
        cached = 0xFFFFFFFFUL;

        if(disk_read(disk, sector, 1, FS_TABLE) != 0)
        {
            return 0;
        }

        cached = sector;
    }

    v = wide ? le32(t + at % 512) & 0x0FFFFFFFUL : le16(t + at % 512);
    return (v >= 2 && v < clusters + 2) ? v : 0;
}

static uint32_t sector_of(uint32_t cluster)
{
    return data_at + (cluster - 2) * per_cluster;
}

static uint64_t root(void)
{
    return DIRECTORY | root_cluster;
}

static int status(uint64_t id, struct node *n)
{
    n->id = id;
    n->size = id >> 32;
    n->type = ((uint32_t) id & DIRECTORY) ? FS_DIR : FS_FILE;
    return 0;
}

/* The long name being gathered : up to 20 entries of 13 characters, the last one first */
static uint16_t     wide_name[261];
static unsigned     wide_next, wide_sum;                /* number of the entry expected ; checksum */

static void long_entry(const uint8_t *e)
{
    static const uint8_t    at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
    unsigned                i, n = e[0] & 0x1F;

    if((e[0] & 0x40) != 0 && n >= 1 && n <= 20)         /* the last part of the name comes first */
    {
        memset(wide_name, 0, sizeof wide_name);
        wide_sum = e[13];
    }
    else if(n != wide_next || e[13] != wide_sum || n == 0)
    {
        wide_next = 0;
        return;
    }

    for(i = 0; i < 13; i++)
    {
        uint16_t c = (uint16_t) le16(e + at[i]);

        wide_name[(n - 1) * 13 + i] = (c == 0xFFFF) ? 0 : c;
    }

    wide_next = n - 1;

    if(wide_next == 0)
    {
        wide_next = 0x100;                              /* complete */
    }
}

/* The name of the short entry e : the long one if it belongs to it */
static void name_of(const uint8_t *e, char *name)
{
    unsigned    i, n = 0;
    uint8_t     sum = 0;

    for(i = 0; i < 11; i++)
    {
        sum = (uint8_t) (((sum & 1) << 7) + (sum >> 1) + e[i]);
    }

    if(wide_next == 0x100 && sum == wide_sum)
    {
        /* UCS-2 to UTF-8 */
        for(i = 0; i < 260 && wide_name[i] != 0 && n + 3 <= NAME_MAX; i++)
        {
            unsigned c = wide_name[i];

            if(c < 0x80)
            {
                name[n++] = (char) c;
            }
            else if(c < 0x800)
            {
                name[n++] = (char) (0xC0 | (c >> 6));
                name[n++] = (char) (0x80 | (c & 0x3F));
            }
            else
            {
                name[n++] = (char) (0xE0 | (c >> 12));
                name[n++] = (char) (0x80 | ((c >> 6) & 0x3F));
                name[n++] = (char) (0x80 | (c & 0x3F));
            }
        }
    }
    else
    {
        /* 8.3 ; byte 12 : base (bit 3) or extension (bit 4) in small letters */
        for(i = 0; i < 11; i++)
        {
            char c = (char) e[i];

            if(c == ' ')
            {
                continue;
            }

            if(i == 8)
            {
                name[n++] = '.';
            }

            if(i == 0 && (uint8_t) c == 0x05)
            {
                c = (char) 0xE5;
            }

            if(c >= 'A' && c <= 'Z' && (e[12] & (i < 8 ? 0x08 : 0x10)) != 0)
            {
                c = (char) (c + 32);
            }

            name[n++] = c;
        }
    }

    name[n] = '\0';
}

static int directory(uint64_t id, entry_fn f, void *context)
{
    static char     name[NAME_MAX + 1];
    const uint8_t   *b = (const uint8_t *) FS_DIRECTORY;
    uint32_t        cluster = (uint32_t) id & 0x0FFFFFFFUL, sector, count, total = 0;
    unsigned        i;

    wide_next = 0;

    if(cluster == 0)                                    /* the root of a FAT16 */
    {
        sector = root_at;
        count = root_sectors;
    }
    else
    {
        sector = sector_of(cluster);
        count = per_cluster;
    }

    for(;;)
    {
        uint32_t s;

        for(s = 0; s < count; s++)
        {
            if(disk_read(disk, sector + s, 1, FS_DIRECTORY) != 0)
            {
                return -1;
            }

            for(i = 0; i < 512; i += 32)
            {
                const uint8_t   *e = b + i;
                uint32_t        first;
                uint64_t        child;

                if(e[0] == 0)
                {
                    return 0;
                }

                if(e[0] == 0xE5)
                {
                    wide_next = 0;
                    continue;
                }

                if((e[11] & 0x3F) == 0x0F)
                {
                    long_entry(e);
                    continue;
                }

                if((e[11] & 0x08) != 0)                 /* the label of the volume */
                {
                    wide_next = 0;
                    continue;
                }

                name_of(e, name);
                wide_next = 0;
                first = le16(e + 26) | (wide ? (uint32_t) le16(e + 20) << 16 : 0);
                child = first;

                if((e[11] & 0x10) != 0)
                {
                    child |= DIRECTORY;
                }
                else
                {
                    child |= (uint64_t) le32(e + 28) << 32;
                }

                if(f(name, child, context) != 0)
                {
                    return 0;
                }
            }
        }

        if(cluster == 0)
        {
            return 0;
        }

        cluster = next(cluster);

        if(cluster == 0 || ++total > clusters)          /* the end of the chain, or a loop */
        {
            return 0;
        }

        sector = sector_of(cluster);
    }
}

static int contents(const struct node *n, data_fn f, void *context)
{
    uint32_t    cluster = (uint32_t) n->id & 0x0FFFFFFFUL, left = (uint32_t) n->size;

    while(left > 0)
    {
        unsigned s;

        if(cluster < 2 || cluster >= clusters + 2)
        {
            return -1;
        }

        for(s = 0; s < per_cluster && left > 0; s++)
        {
            unsigned part = (left < 512) ? left : 512;

            if(disk_read(disk, sector_of(cluster) + s, 1, FS_DATA) != 0)
            {
                return -1;
            }

            if(f((const uint8_t *) FS_DATA, part, context) != 0)
            {
                return 1;
            }

            left -= part;
        }

        cluster = next(cluster);
    }

    return 0;
}

const struct filesystem fat_fs = { "FAT", mount, root, status, directory, contents, 1 };
