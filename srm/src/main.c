/* main.c : SRM console of the 63F09, commands (SPEC_CONSOLE.md).  Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#include "srm.h"

#define WDG(n)      REG8(0xFFFE9000 + (n))
#define ARGS        8

const struct info *info;

static void help(void)                          /* in the alphabetical order of the commands */
{
    print("boot [device] [-file path] [-flags f] load a kernel (and its modules) and start it\n"
          "cat [device] path                   show a text file\n"
          "clear variable                      back to its preset value\n"
          "continue                            go back to the system which called halt\n"
          "deposit [-b|-w|-l|-q] addr value    write memory\n"
          "examine [-b|-w|-l|-q] addr [count]  read memory (hexadecimal)\n"
          "flash [from-device] file            write the other NOR with a console file\n"
          "help                                this list\n"
          "ls [device] [path]                  list a directory (ODS/09, FAT)\n"
          "monitor                             ROM monitor (cont comes back)\n"
          "restart                             cold restart\n"
          "set console auto|graphics|acia0|acia1\n"
          "set date yyyy-mm-dd hh:mm[:ss]\n"
          "set keyboard us|fr                  layout of the keyboard\n"
          "set variable value                  change a variable\n"
          "show [variable]                     variables\n"
          "show config|device|memory|date      machine, devices, memory, date\n"
          "test link                           link to the companion\n"
          "test mem quick|full [addr length]   memory test\n");
}

/* s is word, or its beginning (3 characters at least) */
static int is(const char *s, const char *word)
{
    size_t l = strlen(s);

    return l >= 3 && strncmp(s, word, l) == 0;
}

static void show(int argc, char **argv)
{
    if(argc == 2 && is(argv[1], "config"))
    {
        show_config();
    }
    else if(argc == 2 && is(argv[1], "device"))
    {
        show_devices();
    }
    else if(argc == 2 && is(argv[1], "memory"))
    {
        unsigned mb = memory_size();

        if(mb == 0)
        {
            print("DDR4: size unknown (no SPD)\n");
        }
        else
        {
            print("DDR4: %u MB\n", mb);
        }
    }
    else if(argc == 2 && is(argv[1], "date"))
    {
        show_date();
    }
    else if(argc > 2 || show_variable(argc == 2 ? argv[1] : 0) != 0)
    {
        print("show config|device|memory|date|variable\n");
    }
}

static void set(int argc, char **argv)
{
    if(argc > 1 && strcmp(argv[1], "date") == 0)
    {
        if(argc != 4 || set_date(argv[2], argv[3]) != 0)
        {
            print("set date yyyy-mm-dd hh:mm[:ss]\n");
        }
        else
        {
            show_date();
        }
    }
    else if(argc != 3)
    {
        print("set variable value\n");
    }
    else if(set_variable(argv[1], argv[2]) == 0
            && (strcmp(argv[1], "console") == 0 || strcmp(argv[1], "keyboard") == 0))
    {
        console_select();
    }
}

static void clear(int argc, char **argv)
{
    if(argc != 2)
    {
        print("clear variable\n");
    }
    else
    {
        (void) set_variable(argv[1], 0);
    }
}

static void test(int argc, char **argv)
{
    if(argc > 1 && strcmp(argv[1], "mem") == 0)
    {
        if(link_start() != 0)
        {
            print("no companion: only the memory of the SoC can be tested\n");
        }

        test_memory(argc, argv);
    }
    else if(argc == 2 && strcmp(argv[1], "link") == 0)
    {
        print("link: %s\n", link_start() == 0 ? "up" : "does not come up (cp link in the monitor)");
    }
    else
    {
        print("test mem quick|full [address length] | test link\n");
    }
}

static void monitor(int argc, char **argv)
{
    (void) argc;
    (void) argv;

    if(info->version < 2)
    {
        print("this monitor cannot be called (version 2 needed)\n");
        return;
    }

    if(!console_on_acia0())
    {
        print("the monitor talks on the ACIA0: cont there to come back\n");
    }

    mon_monitor();
    console_resume();
    print("\nconsole %c\n", info->console);
}

static void restart(int argc, char **argv)
{
    volatile uint32_t   n;

    (void) argc;
    (void) argv;
    print("restarting\n");

    for(n = 0; n < 200000; n++)                 /* the line empties */
    {
    }

    REG32(0xFFFE9000) = 0x100;                  /* the watchdog */
    WDG(4) = 1;

    for(;;)
    {
        (void) WDG(4);                          /* not a branch to itself, which stops the simulator */
    }
}

static const struct
{
    const char  *name;
    void        (*run)(int, char **);
}
commands[] =
{
    { "show",    show },
    { "ls",      list_files },
    { "boot",    boot_command },
    { "b",       boot_command },
    { "cat",     type_file },
    { "flash",   flash_console },
    { "set",     set },
    { "clear",   clear },
    { "examine", examine },
    { "e",       examine },
    { "deposit", deposit },
    { "d",       deposit },
    { "test",    test },
    { "monitor", monitor },
    { "restart", restart },
};

#define AUTO_DELAY      5                       /* seconds */

/* set auto_action boot : the console boots by itself, unless Ctrl-C is typed in time */
static void auto_boot(void)
{
    static char     name[] = "boot";
    static char     *argv[] = { name };
    unsigned        left = AUTO_DELAY;
    uint32_t        n;
    uint8_t         last, now;

    if(strcmp(get_variable("auto_action"), "boot") != 0)
    {
        return;
    }

    print("boot in %u s (Ctrl-C to stop)\n", AUTO_DELAY);
    last = rtc_seconds();

    for(n = 0; left > 0 && n < 0x100000UL; n++)         /* a clock which stands still does not hold the console */
    {
        if(interrupted())
        {
            print("stopped\n");
            return;
        }

        now = rtc_seconds();

        if(now != last)
        {
            last = now;
            left--;
            n = 0;
        }
    }

    boot_command(1, argv);
}

static void command_loop(void)
{
    static char     line[128];
    char            *argv[ARGS];
    unsigned        i;

    for(;;)
    {
        char    *p = line;
        int     argc = 0;

        print(">>> ");

        if(!get_line(line, sizeof line))
        {
            continue;
        }

        while(argc < ARGS)
        {
            while(*p == ' ')
            {
                *p++ = '\0';
            }

            if(*p == '\0')
            {
                break;
            }

            argv[argc++] = p;

            {
                char    *to = p;                /* "..." : the spaces inside are kept */
                int     quoted = 0;

                while((*p != ' ' || quoted) && *p != '\0')
                {
                    if(*p == '"')
                    {
                        quoted = !quoted;
                        p++;
                    }
                    else
                    {
                        *to++ = *p++;
                    }
                }

                if(*p == ' ')
                {
                    p++;
                }

                *to = '\0';
            }
        }

        if(argc == 0)
        {
            continue;
        }

        if(strcmp(argv[0], "continue") == 0 || strcmp(argv[0], "c") == 0)
        {
            if(console_halted())
            {
                return;
            }

            print("continue: no system is halted\n");
            continue;
        }

        if(console_halted() && (strcmp(argv[0], "boot") == 0 || strcmp(argv[0], "b") == 0 || strcmp(argv[0], "test") == 0
                                || strcmp(argv[0], "monitor") == 0))
        {
            print("%s: a system is halted (continue, or restart)\n", argv[0]);
            continue;
        }

        if(strcmp(argv[0], "help") == 0 || strcmp(argv[0], "?") == 0)
        {
            help();
            continue;
        }

        for(i = 0; i < sizeof commands / sizeof commands[0] && strcmp(argv[0], commands[i].name) != 0; i++)
        {
        }

        if(i < sizeof commands / sizeof commands[0])
        {
            commands[i].run(argc, argv);
        }
        else
        {
            print("unknown command: %s (help)\n", argv[0]);
        }
    }
}

/* called by halt_entry (crt0.s), on the stack of the console */
void halted_console(void)
{
    console_halt();
    print("\nhalted by the system (continue)\n");
    command_loop();
    print("continuing\n");
    console_continue();
}

int main(const struct info *block)
{
    info = block;
    console_select();
    banner();
    auto_boot();

    command_loop();                             /* it returns only for a halted system */

    for(;;)
    {
    }
}
