/* dev.c : link to the companion, size of its DDR4, disks and optical drives, configuration.
   Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#include "srm.h"

#define LINK_STATUS     REG8(0xFFFE1020)        /* bit 0 ready, bit 1 link up */
#define LINK_CTRL       REG8(0xFFFE1021)        /* bit 0 LINK_EN, bit 1 RST_n */
#define BAC(n)          REG8(0xFFFEA000 + (n))

#define TWI_DATA        REG8(0xFFFEB000)
#define TWI_CMD         REG8(0xFFFEB001)
#define TWI_STATUS      REG8(0xFFFEB002)
#define TWI_DIV_HI      REG8(0xFFFEB004)
#define TWI_DIV_LO      REG8(0xFFFEB005)
#define TWI_ADDR_HI     REG8(0xFFFEB006)
#define TWI_ADDR_LO     REG8(0xFFFEB007)

#define SATA_PORTS      4
#define SATA_REG(p, r)  REG32(0xE0000000UL + 0x8000UL * ((p) == 0 ? 0 : (p) + 3) + 8 * (r))   /* slots 0, 4, 5, 6 */

/* Buffer of the transfers, in the DDR4 : the same address for the console (alias) and for the devices.  An operating system
   that waits for "continue" must leave it alone. */
#define BUFFER          (work_area() + WORK_SATA)

#define TIMEOUT         0x00400000UL

static uint32_t swap(uint32_t v)
{
    return (v << 24) | ((v & 0xFF00) << 8) | ((v >> 8) & 0xFF00) | (v >> 24);
}

int link_up(void)
{
    return (LINK_STATUS & 0x03) == 0x03 && (LINK_CTRL & 0x01) != 0;
}

static int link_wait(uint8_t mask)
{
    uint32_t n;

    for(n = 0; n < TIMEOUT / 4; n++)
    {
        if((LINK_STATUS & mask) == mask)
        {
            return 0;
        }
    }

    return -1;
}

int link_start(void)
{
    if(link_up())
    {
        return 0;
    }

    LINK_CTRL = LINK_CTRL | 0x02;

    if(link_wait(0x01) != 0 || link_wait(0x03) != 0)
    {
        return -1;
    }

    LINK_CTRL = LINK_CTRL | 0x01;
    return 0;
}

/* ------------------------------------------------------------------ SPD of the DDR4 modules */
static int twi_done(void)
{
    uint32_t n;

    for(n = 0; n < TIMEOUT / 4; n++)
    {
        if((TWI_STATUS & 0x02) == 0)
        {
            return (TWI_STATUS & 0x04) != 0;
        }
    }

    return -1;
}

static int twi_get(uint8_t command)
{
    uint32_t n;

    TWI_CMD = command;

    for(n = 0; n < TIMEOUT / 4; n++)
    {
        uint8_t st = TWI_STATUS;

        if((st & 0x80) != 0)
        {
            return TWI_DATA;
        }

        if((st & 0x04) != 0)
        {
            break;
        }
    }

    return -1;
}

static void twi_device(uint8_t device)
{
    TWI_CMD = 0x10;                             /* reset */
    TWI_DIV_HI = 1599 >> 8;                     /* 62.5 kHz */
    TWI_DIV_LO = 1599 & 0xFF;
    TWI_ADDR_HI = 0;
    TWI_ADDR_LO = device;
}

/* The capacity in MB of the module whose SPD is at the address device ; 0 : none. */
static unsigned spd_size(uint8_t device)
{
    static const uint16_t   die[10] = { 32, 64, 128, 256, 512, 1024, 2048, 4096, 1536, 3072 };     /* MB */

    uint8_t     spd[14];
    unsigned    i, size, ranks;
    int         c;

    twi_device(device);
    TWI_DATA = 0;
    TWI_CMD = 0x01;

    if(twi_done() != 0)
    {
        return 0;
    }

    for(i = 0; i < sizeof spd; i++)
    {
        if((c = twi_get(i + 1 < sizeof spd ? 0x07 : 0x0B)) < 0)
        {
            return 0;
        }

        spd[i] = (uint8_t) c;
    }

    if(spd[2] != 0x0C || (spd[4] & 0x0F) > 9 || 1 + (spd[13] & 7) < (spd[12] & 7))
    {
        return 0;
    }

    size = (unsigned) die[spd[4] & 0x0F] << (1 + (spd[13] & 7) - (spd[12] & 7));
    ranks = 1 + ((spd[12] >> 3) & 7);

    if((spd[6] & 3) == 2)                       /* 3DS stack */
    {
        ranks *= 1 + ((spd[6] >> 4) & 7);
    }

    return size * ranks;
}

unsigned memory_size(void)
{
    static unsigned size, known;

    uint8_t device;

    if(!known)
    {
        twi_device(0x36);                       /* page 0 of the EEPROMs */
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

uint32_t work_area(void)
{
    static uint32_t at;

    if(at == 0)
    {
        unsigned mb = memory_size();

        at = (mb < 16) ? 0x00200000UL : ((mb >= 2048) ? 0x80000000UL : (uint32_t) mb << 20) - WORK_SIZE;
    }

    return at;
}

/* ------------------------------------------------------------------ SATA (63F98), by its registers */
static uint32_t sata_rd(unsigned p, unsigned r)
{
    return swap(SATA_REG(p, r));
}

static void sata_wr(unsigned p, unsigned r, uint32_t v)
{
    SATA_REG(p, r) = swap(v);
}

/* A command with its data at the DDR4 address ; 0 : done without error. */
static int sata_transfer(unsigned p, unsigned op, uint64_t lba, uint32_t count, uint32_t address)
{
    uint32_t    n, irq = 0;

    if((sata_rd(p, 0x02) & 0x05) != 0)          /* busy or waiting : the engine starts again */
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

    if(irq == 0 || (irq & 0x0C) != 0)
    {
        sata_wr(p, 0x01, 0xC1);
        sata_wr(p, 0x01, 0xC0);
        return -1;
    }

    return (op <= 1 || (sata_rd(p, 0x08) & 0x01) == 0) ? 0 : -1;
}

static int sata_command(unsigned p, unsigned op, uint32_t lba, uint32_t count)
{
    return sata_transfer(p, op, lba, count, BUFFER);
}

/* A string of IDENTIFY : two characters by word, the first in the high byte ; trailing spaces cut. */
static void identify_string(char *s, unsigned word, unsigned words)
{
    const volatile uint8_t  *b = (const volatile uint8_t *) BUFFER;
    unsigned                i;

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

static uint32_t le32(const volatile uint8_t *b)
{
    return ((uint32_t) b[3] << 24) | ((uint32_t) b[2] << 16) | ((uint32_t) b[1] << 8) | b[0];
}

static void size_line(const char *name, uint64_t sectors, const char *what)
{
    uint32_t mb = (uint32_t) (sectors >> 11);

    if(mb >= 10240)
    {
        print("%-8s %6u GB  %s\n", name, mb >> 10, what);
    }
    else
    {
        print("%-8s %6u MB  %s\n", name, mb, what);
    }
}

/* The partitions of a disk : GPT, else the table of the MBR.  The function is called for each one (number, first sector, sectors,
   type of the MBR or 0) until it returns non zero.  -1 : a GPT which cannot be read. */
typedef int (*partition_fn)(unsigned number, uint64_t from, uint64_t sectors, unsigned type, void *context);

static int partition_scan(unsigned p, partition_fn found, void *context)
{
    const volatile uint8_t  *b = (const volatile uint8_t *) BUFFER;
    uint32_t                first[4], size[4], count, bytes, lba;
    uint8_t                 type[4];
    unsigned                i, j;

    if(sata_command(p, 0, 0, 1) != 0 || b[510] != 0x55 || b[511] != 0xAA)
    {
        return 0;
    }

    for(i = 0; i < 4; i++)
    {
        type[i] = b[446 + 16 * i + 4];
        first[i] = le32(b + 446 + 16 * i + 8);
        size[i] = le32(b + 446 + 16 * i + 12);
    }

    if(type[0] != 0xEE)
    {
        for(i = 0; i < 4; i++)
        {
            /* a file system on the whole disk also ends by $55 $AA : its "table" is not one */
            if(type[i] != 0 && size[i] != 0 && (b[446 + 16 * i] & 0x7F) == 0 && found(i, first[i], size[i], type[i], context) != 0)
            {
                break;
            }
        }

        return 0;
    }

    if(sata_command(p, 0, 1, 1) != 0 || memcmp((const void *) BUFFER, "EFI PART", 8) != 0)
    {
        return -1;
    }

    lba = le32(b + 72);
    count = le32(b + 80);
    bytes = le32(b + 84);

    if(bytes < 128 || bytes > 512 || (512 % bytes) != 0 || le32(b + 76) != 0 || count > 128)
    {
        return -1;
    }

    for(i = 0; i < count; lba++)
    {
        if(sata_command(p, 0, lba, 1) != 0)
        {
            return -1;
        }

        for(j = 0; j < 512 / bytes && i < count; j++, i++)
        {
            const volatile uint8_t  *e = b + j * bytes;
            unsigned                k, used = 0;

            for(k = 0; k < 16; k++)
            {
                used |= e[k];
            }

            if(used != 0)
            {
                uint64_t    from = le32(e + 32) | ((uint64_t) le32(e + 36) << 32);
                uint64_t    to = le32(e + 40) | ((uint64_t) le32(e + 44) << 32);

                /* found() may use BUFFER : none does */
                if(found(i, from, to - from + 1, 0, context) != 0)
                {
                    return 0;
                }
            }
        }
    }

    return 0;
}

static int partition_line(unsigned number, uint64_t from, uint64_t sectors, unsigned type, void *context)
{
    char        name[10], what[] = "partition, type ??";
    unsigned    l = (unsigned) strlen(context);

    (void) from;
    memcpy(name, context, l);
    name[l++] = '.';

    if(number >= 100)
    {
        name[l++] = (char) ('0' + number / 100);
    }

    if(number >= 10)
    {
        name[l++] = (char) ('0' + number / 10 % 10);
    }

    name[l++] = (char) ('0' + number % 10);
    name[l] = '\0';

    if(type == 0)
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
    unsigned        number;
    struct disk     *disk;
    int             found;
};

static int partition_wanted(unsigned number, uint64_t from, uint64_t sectors, unsigned type, void *context)
{
    struct wanted   *w = context;

    (void) type;

    if(number != w->number)
    {
        return 0;
    }

    w->disk->start = from;
    w->disk->sectors = sectors;
    w->found = 1;
    return 1;
}

/* "dka0" or "dka0.1" : the port, the first sector and the size.  0 : found ; else a message is printed. */
int disk_open(const char *name, struct disk *d)
{
    const volatile uint8_t  *b = (const volatile uint8_t *) BUFFER;
    struct wanted           w;

    if(strncmp(name, "dka", 3) != 0 || name[3] < '0' || name[3] > '3' || (name[4] != '\0' && name[4] != '.'))
    {
        print("%s: not a disk (dka0, dka0.1 ...)\n", name);
        return -1;
    }

    if(link_start() != 0)
    {
        print("no companion: the link does not come up\n");
        return -1;
    }

    d->port = (unsigned) (name[3] - '0');

    if(sata_rd(d->port, 0x00) != 0x63F98001UL || (sata_rd(d->port, 0x02) & 0x08) == 0 || sata_rd(d->port, 0x09) != 0x00000101UL
            || sata_command(d->port, 2, 0, 0) != 0)
    {
        print("%s: no disk\n", name);
        return -1;
    }

    d->start = 0;
    d->sectors = le32(b + 200) | ((uint64_t) le32(b + 204) << 32);

    if(name[4] == '.')
    {
        if(parse_dec(name + 5, &w.number) != 0)
        {
            print("%s: not a partition\n", name);
            return -1;
        }

        w.disk = d;
        w.found = 0;

        if(partition_scan(d->port, partition_wanted, &w) != 0 || !w.found)
        {
            print("%s: no such partition\n", name);
            return -1;
        }
    }

    return 0;
}

/* count sectors from the sector lba of the volume to the DDR4 address */
int disk_read(const struct disk *d, uint64_t lba, unsigned count, uint32_t address)
{
    if(lba + count > d->sectors || sata_transfer(d->port, 0, d->start + lba, count, address) != 0)
    {
        return -1;
    }

    return 0;
}

void show_devices(void)
{
    const volatile uint8_t  *b = (const volatile uint8_t *) BUFFER;
    unsigned                p, disks = 0, drives = 0;
    char                    model[41], name[5] = "dka0";

    if(link_start() != 0)
    {
        print("no companion: the link does not come up\n");
        return;
    }

    for(p = 0; p < SATA_PORTS; p++)
    {
        uint32_t    signature;

        if(sata_rd(p, 0x00) != 0x63F98001UL || (sata_rd(p, 0x02) & 0x08) == 0)
        {
            continue;
        }

        signature = sata_rd(p, 0x09);

        if(signature == 0x00000101UL)
        {
            uint64_t sectors;

            /* the unit number is the port : a name does not move when another disk is taken out */
            name[0] = 'd';
            name[1] = 'k';
            name[2] = 'a';
            name[3] = (char) ('0' + p);
            disks++;

            if(sata_command(p, 2, 0, 0) != 0)
            {
                print("%-8s does not answer\n", name);
                continue;
            }

            identify_string(model, 27, 20);
            sectors = le32(b + 200) | ((uint64_t) le32(b + 204) << 32);
            size_line(name, sectors, model);
            if(partition_scan(p, partition_line, name) != 0)
            {
                print("         bad GPT\n");
            }
        }
        else if(signature == 0xEB140101UL)
        {
            name[0] = 'c';
            name[1] = 'd';
            name[2] = 'a';
            name[3] = (char) ('0' + p);
            drives++;

            if(sata_command(p, 7, 0, 0) != 0)
            {
                print("%-8s does not answer\n", name);
                continue;
            }

            identify_string(model, 27, 20);
            print("%-8s            %s\n", name, model);
        }
    }

    if(disks + drives == 0)
    {
        print("no SATA device\n");
    }
}

void show_config(void)
{
    unsigned    cpus = BAC(29) >> 4, mb;

    print("63F09 SRM console, version " VERSION " (console %c, monitor %u)\n", info->console, info->version);
    print("%u x 63F09 at %u MHz, %s FPU\n", cpus != 0 ? cpus : 1, BAC(31), (BAC(29) & 0x08) ? "shared" : "dedicated");

    if(link_start() != 0)
    {
        print("no companion\n");
    }
    else
    {
        print("companion: link up\n");
    }

    mb = memory_size();

    if(mb == 0)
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
