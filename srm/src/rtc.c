/* rtc.c : the date, from the RX4111CE on the SPI (SS2).  Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#include "srm.h"

#define SPI_DATA        REG8(0xFFFEC000)
#define SPI_CTRL        REG8(0xFFFEC001)
#define SPI_SS          (*(volatile uint16_t *) 0xFFFEC002)
#define SPI_DIV_RTC     49                      /* 4 MHz */
#define RTC_SS          0xFFFB

#define FLAGS           0x0E                    /* bit 1 : VLF, the time was lost */
#define CONTROL         0x0F                    /* bit 0 : STOP */

static uint8_t spi_x(uint8_t v)
{
    SPI_DATA = v;

    while((SPI_CTRL & 0x80) == 0)
    {
    }

    return SPI_DATA;
}

/* n registers of the bank 1 from the address a ; mode : $90 read, $10 write */
static void rtc_access(uint8_t mode, uint8_t a, uint8_t *p, unsigned n)
{
    SPI_CTRL = 0x01;
    SPI_DATA = 0;
    SPI_CTRL = SPI_DIV_RTC;
    (void) SPI_DATA;
    SPI_SS = RTC_SS;
    spi_x(mode | a);

    for(; n > 0; n--, p++)
    {
        if(mode == 0x90)
        {
            *p = spi_x(0);
        }
        else
        {
            spi_x(*p);
        }
    }

    SPI_SS = 0xFFFF;
}

static const char *const days[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };

uint8_t rtc_seconds(void)
{
    uint8_t s;

    rtc_access(0x90, 0, &s, 1);
    return s;
}

void show_date(void)
{
    uint8_t     r[7], flags;
    unsigned    d;

    rtc_access(0x90, FLAGS, &flags, 1);
    rtc_access(0x90, 0, r, 7);

    if((flags & 0x02) != 0)
    {
        print("date not set (set date yyyy-mm-dd hh:mm)\n");
        return;
    }

    for(d = 0; d < 6 && (r[3] & (1U << d)) == 0; d++)
    {
    }

    /* the registers are in BCD */
    print("20%02x-%02x-%02x %02x:%02x:%02x %s\n", r[6], r[5], r[4], r[2], r[1], r[0], days[d]);
}

/* two digits in lo..hi ; -1 : wrong */
static int two(const char *s, int lo, int hi)
{
    int v;

    if(s[0] < '0' || s[0] > '9' || s[1] < '0' || s[1] > '9')
    {
        return -1;
    }

    v = 10 * (s[0] - '0') + (s[1] - '0');
    return (v >= lo && v <= hi) ? v : -1;
}

static uint8_t bcd(int v)
{
    return (uint8_t) (((v / 10) << 4) | (v % 10));
}

int set_date(const char *day, const char *time)
{
    static const uint8_t    length[12] = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    static const uint8_t    shift[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };

    int         y, mo, d, h, mi, s = 0, year, w;
    uint8_t     r[7], control, flags;

    if(strlen(day) != 10 || day[0] != '2' || day[1] != '0' || day[4] != '-' || day[7] != '-'
            || (y = two(day + 2, 0, 99)) < 0 || (mo = two(day + 5, 1, 12)) < 0 || (d = two(day + 8, 1, length[mo - 1])) < 0
            || (mo == 2 && d == 29 && (y % 4) != 0))
    {
        return -1;
    }

    if((strlen(time) != 5 && strlen(time) != 8) || time[2] != ':' || (h = two(time, 0, 23)) < 0
            || (mi = two(time + 3, 0, 59)) < 0 || (time[5] != '\0' && (time[5] != ':' || (s = two(time + 6, 0, 59)) < 0)))
    {
        return -1;
    }

    year = 2000 + y - (mo < 3);
    w = (year + year / 4 - year / 100 + year / 400 + shift[mo - 1] + d) % 7;    /* 0 : Sunday */

    r[0] = bcd(s);
    r[1] = bcd(mi);
    r[2] = bcd(h);
    r[3] = (uint8_t) (1U << w);
    r[4] = bcd(d);
    r[5] = bcd(mo);
    r[6] = bcd(y);

    rtc_access(0x90, CONTROL, &control, 1);
    control |= 0x01;                            /* stopped while it is written */
    rtc_access(0x10, CONTROL, &control, 1);
    rtc_access(0x10, 0, r, 7);
    rtc_access(0x90, FLAGS, &flags, 1);
    flags &= (uint8_t) ~0x02;
    rtc_access(0x10, FLAGS, &flags, 1);
    control &= (uint8_t) ~0x01;
    rtc_access(0x10, CONTROL, &control, 1);
    return 0;
}
