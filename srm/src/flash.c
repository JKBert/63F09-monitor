/* flash.c : the console writes the other NOR, from a file of a disk.  The rules of SPEC_MONITEUR.md (4 and 7) : never the chip
   which runs ; the whole file in memory and checked before anything is erased ; the sector of the header erased first and the
   header written last ; a generation above both.  AMD command set, CFI geometry.
   Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#include "srm.h"

#define NOR_A           0x80000000UL
#define NOR_B           0x80080000UL
#define HEADER          64
#define IMAGE_MAX       (0x80000UL - HEADER)
#define FLASH_FILE      0x00300000UL        /* the file, in the DDR4 */
#define WAIT_MAX        0x00400000UL        /* reads of the status */

static volatile uint8_t *nor;               /* the chip which is written */

static uint32_t be32(const volatile uint8_t *p)
{
    return ((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16) | ((uint32_t) p[2] << 8) | p[3];
}

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t) (v >> 24);
    p[1] = (uint8_t) (v >> 16);
    p[2] = (uint8_t) (v >> 8);
    p[3] = (uint8_t) v;
}

static void command(uint8_t c)
{
    nor[0xAAA] = 0xAA;
    nor[0x555] = 0x55;
    nor[0xAAA] = c;
}

static void array_mode(void)
{
    nor[0] = 0xF0;
}

/* the end of the operation at p : DQ6 stops toggling ; 0 : done */
static int wait(volatile uint8_t *p)
{
    uint32_t n;

    for(n = 0; n < WAIT_MAX; n++)
    {
        uint8_t a = *p;

        if(((a ^ *p) & 0x40) == 0)
        {
            return 0;
        }

        if((a & 0x20) != 0 && ((*p ^ *p) & 0x40) != 0)     /* the chip gave up */
        {
            break;
        }
    }

    array_mode();
    return -1;
}

static int program(volatile uint8_t *p, uint8_t v)
{
    if(v != 0xFF)                       /* an erased cell reads $FF already */
    {
        command(0xA0);
        *p = v;

        if(wait(p) != 0)
        {
            return -1;
        }
    }

    return (*p == v) ? 0 : -1;
}

static int erase(uint32_t offset)
{
    command(0x80);
    nor[0xAAA] = 0xAA;
    nor[0x555] = 0x55;
    nor[offset] = 0x30;
    return (wait(nor + offset) != 0 || nor[offset] != 0xFF) ? -1 : 0;
}

/* The sector of the chip which holds offset : its start and its size, from the CFI ; 0 : found. */
static int sector(uint32_t offset, uint32_t *start, uint32_t *size)
{
    uint32_t    at = 0;
    unsigned    region, regions;
    int         r = -1;

    array_mode();
    nor[0xAA] = 0x98;

    if(nor[0x20] == 'Q' && nor[0x22] == 'R' && nor[0x24] == 'Y')
    {
        regions = nor[0x58];

        for(region = 0; region < regions && region < 4 && r != 0; region++)
        {
            const volatile uint8_t  *d = nor + 0x5A + 8 * region;
            uint32_t                n = (uint32_t) (d[0] | (d[2] << 8)) + 1;
            uint32_t                s = (uint32_t) (d[4] | (d[6] << 8)) << 8;

            while(n-- > 0 && s != 0)
            {
                if(offset < at + s)
                {
                    *start = at;
                    *size = s;
                    r = 0;
                    break;
                }

                at += s;
            }
        }
    }

    array_mode();
    return r;
}

/* The header of a console at p : its generation + 1, or 0 if it is not one.  The image is not checked. */
static uint32_t newer(const volatile uint8_t *p)
{
    uint8_t     h[HEADER];
    unsigned    i;

    for(i = 0; i < HEADER; i++)
    {
        h[i] = p[i];
    }

    return (memcmp(h, "63F09CON", 8) == 0 && crc32(h, 60) == be32(h + 60)) ? be32(h + 12) + 1 : 0;
}

void flash_console(int argc, char **argv)
{
    const uint8_t   *file = (const uint8_t *) FLASH_FILE;
    uint32_t        other = (info->chip == NOR_A) ? NOR_B : NOR_A;
    uint32_t        length, image, next, offset, start, size, i;
    uint8_t         header[HEADER];
    char            face = (other == NOR_A) ? 'A' : 'B', answer[8];
    const char      *wrong = 0;

    if(load_file(argc, argv, FLASH_FILE, HEADER + IMAGE_MAX, &length, "flash [from-device] file") != 0)
    {
        return;
    }

    image = (length >= HEADER) ? be32(file + 16) : 0;

    if(length < HEADER || memcmp(file, "63F09CON", 8) != 0 || crc32(file, 60) != be32(file + 60) || be32(file + 8) != 1)
    {
        wrong = "not the file of a console";
    }
    else if(image == 0 || image > IMAGE_MAX || length < HEADER + image)
    {
        wrong = "the file is not complete";
    }
    else if(crc32(file + HEADER, image) != be32(file + 20))
    {
        wrong = "bad CRC of the image";
    }

    if(wrong != 0)
    {
        print("%s ; nothing written\n", wrong);
        return;
    }

    if(be32(file + 24) != 0 && be32(file + 24) != other + HEADER)
    {
        print("this image is for the NOR %c, the one which runs ; nothing written\n", info->console);
        return;
    }

    nor = (volatile uint8_t *) other;

    if(sector(0, &start, &size) != 0)
    {
        print("NOR %c does not answer\n", face);
        return;
    }

    /* above both consoles : the new one boots */
    next = newer((const volatile uint8_t *) NOR_A);
    i = newer((const volatile uint8_t *) NOR_B);
    next = i > next ? i : next;

    memcpy(header, file + 32, 28);
    header[28] = '\0';
    print("new      : %s, %u bytes\n", (char *) header, image);

    if(newer(nor) != 0)
    {
        for(i = 0; i < 28; i++)
        {
            header[i] = nor[32 + i];
        }

        print("NOR %c now : %s, generation %u\n", face, (char *) header, newer(nor) - 1);
    }
    else
    {
        print("NOR %c now : no console\n", face);
    }

    print("Write the NOR %c (y/n) ? ", face);

    if(!get_line(answer, sizeof answer) || answer[0] != 'y')
    {
        print("nothing written\n");
        return;
    }

    print("erasing...\n");

    for(offset = 0; offset < HEADER + image; offset = start + size)      /* the sector of the header first */
    {
        if(sector(offset, &start, &size) != 0 || erase(start) != 0)
        {
            print("NOR %c : erase failed at %x\n", face, offset);
            return;
        }
    }

    print("programming...\n");

    for(i = 0; i < image; i++)
    {
        if(program(nor + HEADER + i, file[HEADER + i]) != 0)
        {
            print("NOR %c : programming failed at %x\n", face, HEADER + i);
            return;
        }
    }

    array_mode();

    if(crc32((const void *) (other + HEADER), image) != be32(file + 20))
    {
        print("NOR %c : bad CRC when read back\n", face);
        return;
    }

    memcpy(header, file, HEADER);
    put_be32(header + 12, next);
    put_be32(header + 60, crc32(header, 60));

    for(i = 0; i < HEADER; i++)                                         /* the header, last */
    {
        if(program(nor + i, header[i]) != 0)
        {
            print("NOR %c : the header cannot be written\n", face);
            return;
        }
    }

    array_mode();
    print("NOR %c written, generation %u : it starts at the next reset.\n", face, next);
    print("Its variables are its own : \"params copy %c %c\" in the monitor keeps those of this console.\n",
          info->console + 32, face + 32);
}
