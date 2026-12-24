/* fs.h : the file systems of the console, read only.  Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#ifndef FS_H
#define FS_H

#include "srm.h"

/* The buffers of the file systems, in the DDR4 of the companion (the internal RAM is too small) */
#define FS_DIRECTORY    0x00210000UL        /* 4 KiB : block or sector of a directory */
#define FS_HEADER       0x00211000UL        /* 4 KiB : block of the index */
#define FS_DATA         0x00212000UL        /* 4 KiB : data of a file */
#define FS_SUPER        0x00213000UL        /* 4 KiB : home block, boot sector */
#define FS_TABLE        0x00214000UL        /* 4 KiB : sector of the FAT, table of the CRC */
#define FS_NAMES        0x00220000UL        /* the entries collected by ls */

#define NAME_MAX        255

enum { FS_FILE, FS_DIR, FS_LINK };

struct node
{
    uint64_t    id;                         /* what the file system needs to find the file again */
    uint64_t    size;
    unsigned    type;                       /* FS_FILE, FS_DIR, FS_LINK */
};

typedef int (*entry_fn)(const char *name, uint64_t id, void *context);          /* non zero : stop */
typedef int (*data_fn)(const uint8_t *data, unsigned n, void *context);         /* non zero : stop */

struct filesystem
{
    const char  *name;
    int         (*mount)(const struct disk *d);                     /* 0 : it is this file system ; 1 : not it ; -1 : broken */
    uint64_t    (*root)(void);
    int         (*stat)(uint64_t id, struct node *n);
    int         (*directory)(uint64_t id, entry_fn f, void *context);
    int         (*read)(const struct node *n, data_fn f, void *context);
    int         fold;                                               /* names compared without case */
};

extern const struct filesystem ods09_fs, fat_fs;

#endif
