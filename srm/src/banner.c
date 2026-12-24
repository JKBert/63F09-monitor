/* banner.c : what the console says at its start ; on the screen, the logo at the top left and the text on its right.
   Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#include "srm.h"

#define BAC(n)          REG8(0xFFFEA000 + (n))

static void ethernet(const char *name, unsigned which)
{
    uint8_t m[6];

    board_mac(which, m);

    if((m[0] | m[1] | m[2] | m[3] | m[4] | m[5]) == 0)
    {
        print("%s not set\n", name);
    }
    else
    {
        print("%s %02x:%02x:%02x:%02x:%02x:%02x\n", name, m[0], m[1], m[2], m[3], m[4], m[5]);
    }
}

void banner(void)
{
    unsigned    cpus = BAC(29) >> 4, mb = memory_size(), line;
    int         screen = console_graphics();

    print("\n");

    if(screen)
    {
        gfx_logo();
    }

    for(line = 0; line < 7; line++)
    {
        if(screen)
        {
            gfx_beside_logo();
        }

        switch(line)
        {
            case 0:
                print("63F09 SRM console V" VERSION " (NOR %c)\n", info->console);
                break;

            case 1:
                print("\n");
                break;

            case 2:
                print("%u x 63F09 at %u MHz, %s FPU\n", cpus != 0 ? cpus : 1, BAC(31), (BAC(29) & 0x08) ? "shared" : "dedicated");
                break;

            case 3:
                if(mb == 0)
                {
                    print("Memory size unknown\n");
                }
                else
                {
                    print("%u MB memory installed\n", mb);
                }

                break;

            case 4:
            {
                char s[17];

                board_serial(s);
                print("Serial number %s\n", s[0] != '\0' ? s : "not set");
                break;
            }

            case 5:
                ethernet("Ethernet SoC", 0);
                break;

            default:
                ethernet("Ethernet Cmp", 1);
                break;
        }
    }

    if(screen)
    {
        gfx_below_logo();
    }

    print("\n");
}
