/* mem.c : examine, deposit, test of the memory.  Addresses are logical (no MMU) : $00000000-$7FFFFFFF is the DDR4 of the
   companion through the alias.  Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#include "srm.h"

/* -b -w -l -q : the width of the accesses ; returns the index of the next argument */
static int width_option(int argc, char **argv, unsigned *width)
{
    *width = 4;

    if(argc > 1 && argv[1][0] == '-' && argv[1][1] != '\0' && argv[1][2] == '\0')
    {
        switch(argv[1][1])
        {
            case 'b': *width = 1; break;
            case 'w': *width = 2; break;
            case 'l': *width = 4; break;
            case 'q': *width = 8; break;
            default:  return 0;
        }

        return 2;
    }

    return 1;
}

static void put_value(uint32_t address, unsigned width)
{
    switch(width)
    {
        case 1: print(" %02x", *(volatile uint8_t *) address); break;
        case 2: print(" %04x", *(volatile uint16_t *) address); break;
        case 4: print(" %08x", *(volatile uint32_t *) address); break;

        default:
        {
            uint64_t v = *(volatile uint64_t *) address;

            print(" %08x%08x", (uint32_t) (v >> 32), (uint32_t) v);
            break;
        }
    }
}

void examine(int argc, char **argv)
{
    unsigned    width, count = 1, i, per;
    uint64_t    a, n;
    uint32_t    address;
    int         k = width_option(argc, argv, &width);

    if(k == 0 || argc <= k || argc > k + 2 || parse_hex(argv[k], &a) != 0 || (a >> 32) != 0
            || (argc == k + 2 && (parse_hex(argv[k + 1], &n) != 0 || n == 0 || n > 0x10000)))
    {
        print("examine [-b|-w|-l|-q] address [count]\n");
        return;
    }

    if(argc == k + 2)
    {
        count = (unsigned) n;
    }

    address = (uint32_t) a;
    per = 16 / width;

    for(i = 0; i < count; i++, address += width)
    {
        if(i % per == 0)
        {
            if(i != 0)
            {
                print("\n");

                if(interrupted())
                {
                    return;
                }
            }

            print("%08x:", address);
        }

        put_value(address, width);
    }

    print("\n");
}

void deposit(int argc, char **argv)
{
    unsigned    width;
    uint64_t    a, v;
    uint32_t    address;
    int         k = width_option(argc, argv, &width);

    if(k == 0 || argc != k + 2 || parse_hex(argv[k], &a) != 0 || (a >> 32) != 0 || parse_hex(argv[k + 1], &v) != 0)
    {
        print("deposit [-b|-w|-l|-q] address value\n");
        return;
    }

    address = (uint32_t) a;

    switch(width)
    {
        case 1:  *(volatile uint8_t *) address = (uint8_t) v; break;
        case 2:  *(volatile uint16_t *) address = (uint16_t) v; break;
        case 4:  *(volatile uint32_t *) address = (uint32_t) v; break;
        default: *(volatile uint64_t *) address = v; break;
    }
}

/* One pass : every step-th word gets its address xor mask, then all are read back.  Returns the errors, -1 : stopped. */
static int pass(uint32_t base, uint32_t words, uint32_t step, uint32_t mask)
{
    volatile uint32_t   *m = (volatile uint32_t *) base;
    uint32_t            i, wrong = 0;

    for(i = 0; i < words; i += step)
    {
        m[i] = (base + 4 * i) ^ mask;

        if((i & 0xFFFF) == 0 && interrupted())
        {
            return -1;
        }
    }

    for(i = 0; i < words; i += step)
    {
        uint32_t    v = m[i], want = (base + 4 * i) ^ mask;

        if(v != want && wrong++ < 8)
        {
            print("\n  %08x: %08x, %08x written", base + 4 * i, v, want);
        }

        if((i & 0xFFFF) == 0 && interrupted())
        {
            return -1;
        }
    }

    return (int) wrong;
}

/* test mem quick|full [address length] : quick, one word in 1024 ; full, every word with three patterns */
void test_memory(int argc, char **argv)
{
    static const uint32_t   patterns[] = { 0, 0xFFFFFFFFUL, 0x55555555UL };

    uint64_t    a = 0, n;
    uint32_t    step, i, passes;
    unsigned    errors = 0;
    int         full;

    if((argc != 3 && argc != 5) || (strcmp(argv[2], "quick") != 0 && strcmp(argv[2], "full") != 0)
            || (argc == 5 && (parse_hex(argv[3], &a) != 0 || parse_hex(argv[4], &n) != 0)))
    {
        print("test mem quick|full [address length]\n");
        return;
    }

    full = (argv[2][0] == 'f');

    if(argc == 3)
    {
        unsigned mb = memory_size();

        if(mb == 0)
        {
            print("size of the memory unknown (no SPD) : give address and length\n");
            return;
        }

        n = (uint64_t) (mb > 2048 ? 2048 : mb) << 20;
    }

    if((a & 3) != 0 || n < 4 || (a >> 32) != 0 || a + n > 0x100000000ULL)
    {
        print("test mem quick|full [address length]\n");
        return;
    }

    if(a < 0x80000000UL && !link_up())
    {
        print("the link to the companion is down\n");
        return;
    }

    print("memory %08x, %u KB, %s (Ctrl-C stops) ", (uint32_t) a, (uint32_t) (n >> 10), argv[2]);
    step = full ? 1 : 1024;
    passes = full ? 3 : 1;

    for(i = 0; i < passes; i++)
    {
        int r = pass((uint32_t) a, (uint32_t) (n >> 2), step, patterns[i]);

        if(r < 0)
        {
            print("\nstopped\n");
            return;
        }

        errors += (unsigned) r;
        print(".");
    }

    if(errors == 0)
    {
        print(" passed\n");
    }
    else
    {
        print("\nFAILED, %u errors\n", errors);
    }
}
