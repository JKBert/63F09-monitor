/* nvram.c : the MRAM (MR25H256A on the SPI) and the variables of the console.
   Board records, shared with the monitor : MON1 ($0000, baud divisor, flags), MAC1 ($0100), VID1 ($0140), FNT1 ($0180), SER1
   ($01C0, serial number of the machine, 16 characters) ; each one
   is followed by the CRC-32 of what precedes (SPEC_MONITEUR.md, 5.2).  Variables of the console, one place for
   the two consoles A and B ($0200) : a name never changes its meaning or its syntax, a new need takes a new name.  A console
   keeps the names it does not know : "CNS1", length
   (2 bytes), "name=value" strings each ended by 0, then the CRC-32.
   Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#include "srm.h"

#define SPI_DATA        REG8(0xFFFEC000)
#define SPI_CTRL        REG8(0xFFFEC001)
#define SPI_SS          (*(volatile uint16_t *) 0xFFFEC002)
#define SPI_DIV_MRAM    9                       /* 20 MHz */

#define MON_AT          0x0000
#define MAC_AT          0x0100
#define VID_AT          0x0140
#define FNT_AT          0x0180
#define SER_AT          0x01C0
#define SERIAL_MAX      16

#define ENV_AT          0x0200          /* to $03FF */
#define ENV_MAX         512

uint32_t crc32(const void *p, size_t n)
{
    const uint8_t   *b = p;
    uint32_t        c = 0xFFFFFFFFUL;
    unsigned        i;

    while(n-- > 0)
    {
        c ^= *b++;

        for(i = 0; i < 8; i++)
        {
            c = (c >> 1) ^ ((c & 1) ? 0xEDB88320UL : 0);
        }
    }

    return ~c;
}

static uint8_t spi_x(uint8_t v)
{
    SPI_DATA = v;

    while((SPI_CTRL & 0x80) == 0)
    {
    }

    return SPI_DATA;
}

static void mram_select(void)
{
    SPI_CTRL = 0x01;                            /* divisor */
    SPI_DATA = 0;
    SPI_CTRL = SPI_DIV_MRAM;
    (void) SPI_DATA;
    SPI_SS = (uint16_t) ~(1U << info->mram_select);
}

static void deselect(void)
{
    SPI_SS = 0xFFFF;
}

static void mram_command(uint8_t c)
{
    mram_select();
    spi_x(c);
    deselect();
}

/* at least 400 us : tPU, tRDP */
static void mram_wake(void)
{
    volatile unsigned n;

    for(n = 0; n < 8000; n++)
    {
    }

    mram_command(0xAB);

    for(n = 0; n < 8000; n++)
    {
    }
}

static void mram_access(uint8_t command, unsigned address, uint8_t *p, size_t n)
{
    mram_wake();

    if(command == 0x02)
    {
        mram_command(0x06);                     /* write enable */
    }

    mram_select();
    spi_x(command);
    spi_x((uint8_t) (address >> 8));
    spi_x((uint8_t) address);

    for(; n > 0; n--, p++)
    {
        if(command == 0x02)
        {
            spi_x(*p);
        }
        else
        {
            *p = spi_x(0);
        }
    }

    deselect();
    mram_command(0xB9);                         /* sleep */
}

/* A board record : magic, n bytes of data, CRC.  0 : read ; else data is filled with zeros. */
static int record_read(unsigned at, const char *magic, void *data, size_t n)
{
    uint8_t     r[32];
    uint32_t    c;

    mram_access(0x03, at, r, n + 8);
    memcpy(&c, r + 4 + n, 4);

    if(memcmp(r, magic, 4) != 0 || crc32(r, n + 4) != c)
    {
        memset(data, 0, n);
        return -1;
    }

    memcpy(data, r + 4, n);
    return 0;
}

static void record_write(unsigned at, const char *magic, const void *data, size_t n)
{
    uint8_t     r[32];
    uint32_t    c;

    memcpy(r, magic, 4);
    memcpy(r + 4, data, n);
    c = crc32(r, n + 4);
    memcpy(r + 4 + n, &c, 4);
    mram_access(0x02, at, r, n + 8);
}

/* ------------------------------------------------------------------ variables of the console, shared by A and B */
static uint8_t  env[ENV_MAX];                   /* "CNS1", length, strings, CRC */

static unsigned env_load(void)
{
    unsigned    n;
    uint32_t    c;

    mram_access(0x03, ENV_AT, env, sizeof env);
    n = ((unsigned) env[4] << 8) | env[5];

    if(memcmp(env, "CNS1", 4) != 0 || n > ENV_MAX - 10)
    {
        return 0;
    }

    memcpy(&c, env + 6 + n, 4);
    return (crc32(env, n + 6) == c) ? n : 0;
}

static void env_save(unsigned n)
{
    uint32_t c;

    memcpy(env, "CNS1", 4);
    env[4] = (uint8_t) (n >> 8);
    env[5] = (uint8_t) n;
    c = crc32(env, n + 6);
    memcpy(env + 6 + n, &c, 4);
    mram_access(0x02, ENV_AT, env, n + 10);
}

struct variable
{
    const char  *name;
    const char  *values;                        /* "a|b" : the values allowed ; NULL : any */
    const char  *preset;
};

static const struct variable variables[] =
{
    { "auto_action",  "wait|boot",       "wait" },
    { "boot_file",    0,                 "" },
    { "boot_osflags", 0,                 "" },
    { "bootdef_dev",  0,                 "" },
    { "console",      "auto|graphics|acia0|acia1", "auto" },
    { "keyboard",     "us|fr",           "us" },
};

#define NVARIABLES  (sizeof variables / sizeof variables[0])

/* The string "name=value" of the variable in env (loaded, n bytes) ; NULL : not there. */
static char *env_find(const char *name, unsigned n)
{
    size_t  l = strlen(name);
    char    *p = (char *) env + 6, *end = p + n;

    for(; p < end; p += strlen(p) + 1)
    {
        if(strncmp(p, name, l) == 0 && p[l] == '=')
        {
            return p;
        }
    }

    return 0;
}

static int allowed(const char *values, const char *v)
{
    size_t      l = strlen(v);
    const char  *p = values;

    while(l > 0 && p != 0)
    {
        if(strncmp(p, v, l) == 0 && (p[l] == '|' || p[l] == '\0'))
        {
            return 1;
        }

        p = strchr(p, '|');

        if(p != 0)
        {
            p++;
        }
    }

    return 0;
}

static int set_own(const struct variable *d, const char *value)
{
    unsigned    n = env_load();
    char        *p = env_find(d->name, n);

    if(value != 0 && d->values != 0 && !allowed(d->values, value))
    {
        print("%s: %s\n", d->name, d->values);
        return -1;
    }

    if(p != 0)
    {
        size_t l = strlen(p) + 1;

        memmove(p, p + l, (size_t) ((char *) env + 6 + n - (p + l)));
        n -= (unsigned) l;
    }

    if(value != 0)
    {
        size_t l = strlen(d->name) + strlen(value) + 2;

        if(n + l > ENV_MAX - 10)
        {
            print("no room left in the MRAM for the variables\n");
            return -1;
        }

        p = (char *) env + 6 + n;
        strcpy(p, d->name);
        strcat(p, "=");
        strcat(p, value);
        n += (unsigned) l;
    }

    env_save(n);
    return 0;
}

/* ------------------------------------------------------------------ variables of the board */
static const struct { const char *name; uint16_t div; } bauds[] =
{
    { "9600", 155 }, { "19200", 77 }, { "38400", 38 }, { "57600", 25 }, { "115200", 12 }, { "250000", 5 },
    { "500000", 2 }, { "750000", 1 }, { "1500000", 0 },
};

static const uint16_t modes[][2] =
{
    { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1280, 720 }, { 1280, 1024 }, { 1600, 1200 }, { 1920, 1080 }, { 1920, 1200 },
};

#define COUNT(t)    (sizeof (t) / sizeof (t)[0])

static const char *const board_names[] = { "baud", "flow", "video", "font_size", "ethaddr_soc", "ethaddr_cmp", "sys_serial_num" };

static int hex_digit(char c)
{
    if(c >= '0' && c <= '9')
    {
        return c - '0';
    }

    c |= 0x20;
    return (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
}

static int parse_mac(const char *s, uint8_t *m)
{
    unsigned i;

    for(i = 0; i < 6; i++)
    {
        int h = hex_digit(s[0]), l = (h < 0) ? -1 : hex_digit(s[1]);

        if(l < 0 || (i < 5 ? (s[2] != ':' && s[2] != '-') : s[2] != '\0'))
        {
            return -1;
        }

        m[i] = (uint8_t) (16 * h + l);
        s += 3;
    }

    return (m[0] & 1) ? -1 : 0;                 /* not a group address */
}

static int set_board(unsigned which, const char *value)
{
    uint8_t     d[12];
    unsigned    i;

    switch(which)
    {
        case 0:                                 /* baud */
        case 1:                                 /* flow */
            if(record_read(MON_AT, "MON1", d, 4) != 0)
            {
                d[1] = 12;
                d[2] = 1;
            }

            if(which == 0)
            {
                for(i = 0; i < COUNT(bauds) && value != 0 && strcmp(value, bauds[i].name) != 0; i++)
                {
                }

                if(value == 0 || i == COUNT(bauds))
                {
                    print("baud: 9600 ... 1500000\n");
                    return -1;
                }

                d[0] = (uint8_t) (bauds[i].div >> 8);
                d[1] = (uint8_t) bauds[i].div;
            }
            else if(value != 0 && allowed("rtscts|none", value))
            {
                d[2] = (value[0] == 'r');
            }
            else
            {
                print("flow: rtscts|none\n");
                return -1;
            }

            record_write(MON_AT, "MON1", d, 4);
            print("used from the next start\n");
            return 0;

        case 2:                                 /* video */
        {
            uint16_t    s[2] = { 0, 0 };

            if(value != 0 && strcmp(value, "auto") != 0)
            {
                const char  *x = strchr(value, 'x');
                unsigned    w = 0, h = 0;
                char        first[8];

                if(x != 0 && x - value < (int) sizeof first)
                {
                    memcpy(first, value, (size_t) (x - value));
                    first[x - value] = '\0';
                    (void) parse_dec(first, &w);
                    (void) parse_dec(x + 1, &h);
                }

                for(i = 0; i < COUNT(modes) && (modes[i][0] != w || modes[i][1] != h); i++)
                {
                }

                if(i == COUNT(modes))
                {
                    print("video: auto, 640x480, 800x600, 1024x768, 1280x720, 1280x1024, 1600x1200, 1920x1080, 1920x1200\n");
                    return -1;
                }

                s[0] = modes[i][0];
                s[1] = modes[i][1];
            }

            record_write(VID_AT, "VID1", s, 4);
            return 0;
        }

        case 3:                                 /* font_size */
            memset(d, 0, 4);

            if(value != 0 && !allowed("1|2|auto", value))
            {
                print("font_size: 1|2|auto\n");
                return -1;
            }

            d[0] = (value == 0 || value[0] == 'a') ? 0 : (uint8_t) (value[0] - '0');
            record_write(FNT_AT, "FNT1", d, 4);
            return 0;

        case 6:                                 /* sys_serial_num */
        {
            char s[SERIAL_MAX];

            if(value != 0 && strlen(value) > SERIAL_MAX)
            {
                print("sys_serial_num: %u characters at most\n", SERIAL_MAX);
                return -1;
            }

            memset(s, 0, sizeof s);

            if(value != 0)
            {
                memcpy(s, value, strlen(value));
            }

            record_write(SER_AT, "SER1", s, SERIAL_MAX);
            return 0;
        }

        default:                                /* ethaddr_soc, ethaddr_cmp */
        {
            uint8_t     m[6] = { 0, 0, 0, 0, 0, 0 };

            if(value != 0 && parse_mac(value, m) != 0)
            {
                print("a MAC address is hh:hh:hh:hh:hh:hh, not a group address\n");
                return -1;
            }

            (void) record_read(MAC_AT, "MAC1", d, 12);
            memcpy(d + 6 * (which - 4), m, 6);
            record_write(MAC_AT, "MAC1", d, 12);
            return 0;
        }
    }
}

static void show_board(unsigned which)
{
    uint8_t     d[12];
    unsigned    i;

    print("%-16s", board_names[which]);

    switch(which)
    {
        case 0:
        case 1:
            if(record_read(MON_AT, "MON1", d, 4) != 0)
            {
                d[0] = 0;
                d[1] = 12;
                d[2] = 1;
            }

            if(which == 1)
            {
                print("%s\n", (d[2] & 1) ? "rtscts" : "none");
                break;
            }

            for(i = 0; i < COUNT(bauds) && bauds[i].div != (((unsigned) d[0] << 8) | d[1]); i++)
            {
            }

            print("%s\n", i < COUNT(bauds) ? bauds[i].name : "?");
            break;

        case 2:
        {
            uint16_t s[2];

            (void) record_read(VID_AT, "VID1", s, 4);

            if(s[0] == 0)
            {
                print("auto\n");
            }
            else
            {
                print("%ux%u\n", s[0], s[1]);
            }

            break;
        }

        case 3:
            (void) record_read(FNT_AT, "FNT1", d, 4);
            print("%s\n", d[0] == 1 ? "1" : d[0] == 2 ? "2" : "auto");
            break;

        case 6:
        {
            char s[SERIAL_MAX + 1];

            board_serial(s);
            print("%s\n", s[0] != '\0' ? s : "not set");
            break;
        }

        default:
        {
            const uint8_t *m = d + 6 * (which - 4);

            (void) record_read(MAC_AT, "MAC1", d, 12);

            if((m[0] | m[1] | m[2] | m[3] | m[4] | m[5]) == 0)
            {
                print("not set\n");
            }
            else
            {
                print("%02x:%02x:%02x:%02x:%02x:%02x\n", m[0], m[1], m[2], m[3], m[4], m[5]);
            }

            break;
        }
    }
}

int set_variable(const char *name, const char *value)
{
    unsigned i;

    for(i = 0; i < NVARIABLES; i++)
    {
        if(strcmp(name, variables[i].name) == 0)
        {
            return set_own(&variables[i], value);
        }
    }

    for(i = 0; i < COUNT(board_names); i++)
    {
        if(strcmp(name, board_names[i]) == 0)
        {
            if(value == 0 && (i == 0 || i == 1))
            {
                value = (i == 0) ? "115200" : "rtscts";
            }

            return set_board(i, value);
        }
    }

    print("unknown variable: %s\n", name);
    return -1;
}

const char *get_variable(const char *name)
{
    unsigned    i, n = env_load();

    for(i = 0; i < NVARIABLES; i++)
    {
        if(strcmp(name, variables[i].name) == 0)
        {
            const char *p = env_find(name, n);

            return p != 0 ? strchr(p, '=') + 1 : variables[i].preset;
        }
    }

    return "";
}

void board_serial(char *s)
{
    (void) record_read(SER_AT, "SER1", s, SERIAL_MAX);
    s[SERIAL_MAX] = '\0';
}

void board_mac(unsigned which, uint8_t *mac)
{
    uint8_t d[12];

    (void) record_read(MAC_AT, "MAC1", d, 12);
    memcpy(mac, d + 6 * which, 6);
}

void board_display(uint16_t *width, uint16_t *height, unsigned *font)
{
    uint16_t    s[2];
    uint8_t     f[4];

    (void) record_read(VID_AT, "VID1", s, 4);
    (void) record_read(FNT_AT, "FNT1", f, 4);
    *width = s[0];
    *height = s[1];
    *font = f[0];
}

int show_variable(const char *name)
{
    unsigned    i, n = env_load();
    int         found = -1;

    for(i = 0; i < NVARIABLES; i++)
    {
        if(name == 0 || strcmp(name, variables[i].name) == 0)
        {
            const char *p = env_find(variables[i].name, n);

            print("%-16s%s\n", variables[i].name, p != 0 ? strchr(p, '=') + 1 : variables[i].preset);
            found = 0;
        }
    }

    for(i = 0; i < COUNT(board_names); i++)
    {
        if(name == 0 || strcmp(name, board_names[i]) == 0)
        {
            show_board(i);
            found = 0;
        }
    }

    return found;
}
