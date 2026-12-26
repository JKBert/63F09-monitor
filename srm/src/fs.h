/* fs.h : the file systems of the console, read only. Copyright (C) 2026 Dr.
   BERTRAND Joel, Claude */
#ifndef FS_H
#define FS_H

#include "srm.h"

/* The buffers of the file systems, in the DDR4 of the companion (the internal
   RAM is too small) */
/* 4 KiB : block or sector of a directory */
#define FS_DIRECTORY    (work_area() + WORK_FS + 0x0000)
/* 4 KiB : block of the index */
#define FS_HEADER       (work_area() + WORK_FS + 0x1000)
/* 4 KiB : data of a file */
#define FS_DATA         (work_area() + WORK_FS + 0x2000)
/* 4 KiB : home block, boot sector */
#define FS_SUPER        (work_area() + WORK_FS + 0x3000)
/* 4 KiB : sector of the FAT, table of the CRC */
#define FS_TABLE        (work_area() + WORK_FS + 0x4000)
/* the entries collected by ls */
#define FS_NAMES        (work_area() + WORK_FS + 0x10000)

#define NAME_MAX        255

enum
{ FS_FILE, FS_DIR, FS_LINK };

struct node
{
	/* what the file system needs to find the file again */
	uint64_t id;
	uint64_t size;
	unsigned type;				/* FS_FILE, FS_DIR, FS_LINK */
};

/* version : of the file, the highest one is the file the name means ; 1 where
   there is none.  non zero : stop */
typedef int (*entry_fn)(const char *name, uint64_t id, uint32_t version,
		void *context);
/* non zero : stop */
typedef int (*data_fn)(const uint8_t *data, unsigned n, void *context);

struct filesystem
{
	const char *name;
	/* 0 : it is this file system ; 1 : not it ; -1 : broken */
	int (*mount)(const struct disk * d);
	uint64_t (*root)(void);
	int (*stat)(uint64_t id, struct node * n);
	int (*directory)(uint64_t id, entry_fn f, void *context);
	int (*read)(const struct node * n, data_fn f, void *context);
	int fold;					/* names compared without case */
};

extern const struct filesystem ods09_fs;
extern const struct filesystem fat_fs;
extern const struct filesystem iso_fs;

/* 0 : a message is printed */
const struct filesystem *fs_open(const char *device);
/* links followed ; 0 : found */
int fs_find(const struct filesystem *fs, const char *path, struct node *n);

#endif
