/* main.c : SRM console of the 63F09, commands (SPEC_CONSOLE.md). Copyright (C)
   2026 Dr. BERTRAND Joel, Claude */
#include "net.h"

#define WDG(n)      REG8(0xFFFE9000 + (n))
#define ARGS        8

const struct info *info;

#define HELP_TEXT   39		/* the column of the descriptions, from 0 */

/* text from column HELP_TEXT, cut between words at the width of the console ;
   the last column stays free, the screen would go to the next line by itself */
static void
help_text(const char *text)
{
	unsigned width = console_width() - 1;
	unsigned column = HELP_TEXT;
	const char *p;

	while(*text != '\0')
	{
		for(p = text; *p != '\0' && *p != ' '; p++)
		{
		}

		if (column > HELP_TEXT && column + 1 + (unsigned) (p - text) > width)
		{
			print("\n%-39s", "");
			column = HELP_TEXT;
		}
		else if (column > HELP_TEXT)
		{
			print(" ");
			column++;
		}

		for(; text < p; text++)
		{
			put_char(*text);
			column++;
		}

		while(*text == ' ')
		{
			text++;
		}
	}

	print("\n");
}

static void
help(void)
{
	/* in the alphabetical order of the commands */
	static const char *const lines[][2] =
	{
		{ "boot [device] [-file path] [-flags f]",
				"load a kernel (and its modules) and start it" },
		{ "boot ewa0|ewb0 [-file name]", "load from the network (DHCP, TFTP)" },
		{ "cat [device] path", "show a text file" },
		{ "clear variable", "back to its preset value" },
		{ "continue", "go back to the system which called halt" },
		{ "deposit [-b|-w|-l|-q] addr value", "write memory" },
		{ "examine [-b|-w|-l|-q] addr [count]", "read memory (hexadecimal)" },
		{ "flash [from-device] file",
				"write the other NOR with a console file" },
		{ "help", "this list" },
		{ "ls [device] [path]", "list a directory (ODS/09, FAT)" },
		{ "monitor", "ROM monitor (cont comes back)" },
		{ "restart", "cold restart" },
		{ "set console auto|graphics|acia0|acia1", "where the console is" },
		{ "set date yyyy-mm-dd hh:mm[:ss]", "set the clock" },
		{ "set keyboard us|uk|fr|be|de|ch|es|it", "layout of the keyboard" },
		{ "set variable value", "change a variable" },
		{ "show [variable]", "variables" },
		{ "show config|device|memory|date", "machine, devices, memory, date" },
		{ "test link", "link to the companion" },
		{ "test mem quick|full [addr length]", "memory test" }
	};
	unsigned i;

	for(i = 0; i < sizeof lines / sizeof lines[0]; i++)
	{
		print("%-39s", lines[i][0]);
		help_text(lines[i][1]);
	}
}

/* s is word, or its beginning (3 characters at least) */
static int
is(const char *s, const char *word)
{
	size_t l = strlen(s);

	return l >= 3 && strncmp(s, word, l) == 0;
}

static void
show(int argc, char **argv)
{
	if (argc == 2 && is(argv[1], "config"))
	{
		show_config();
	}
	else if (argc == 2 && is(argv[1], "device"))
	{
		show_devices();
		show_network();
	}
	else if (argc == 2 && is(argv[1], "memory"))
	{
		unsigned mb = memory_size();

		if (mb == 0)
		{
			print("DDR4: size unknown (no SPD)\n");
		}
		else
		{
			print("DDR4: %u MB\n", mb);
		}
	}
	else if (argc == 2 && is(argv[1], "date"))
	{
		show_date();
	}
	else if (argc > 2 || show_variable(argc == 2 ? argv[1] : 0) != 0)
	{
		print("show config|device|memory|date|variable\n");
	}
}

static void
set(int argc, char **argv)
{
	if (argc > 1 && strcmp(argv[1], "date") == 0)
	{
		if (argc != 4 || set_date(argv[2], argv[3]) != 0)
		{
			print("set date yyyy-mm-dd hh:mm[:ss]\n");
		}
		else
		{
			show_date();
		}
	}
	else if (argc != 3)
	{
		print("set variable value\n");
	}
	else if (set_variable(argv[1], argv[2]) == 0
			&& (strcmp(argv[1], "console") == 0 ||
					strcmp(argv[1], "keyboard") == 0))
	{
		console_select();
	}
}

static void
clear(int argc, char **argv)
{
	if (argc != 2)
	{
		print("clear variable\n");
	}
	else
	{
		(void) set_variable(argv[1], 0);
	}
}

static void
test(int argc, char **argv)
{
	if (argc > 1 && strcmp(argv[1], "mem") == 0)
	{
		if (link_start() != 0)
		{
			print("no companion: only the memory of the SoC can be tested\n");
		}

		test_memory(argc, argv);
	}
	else if (argc == 2 && strcmp(argv[1], "link") == 0)
	{
		print("link: %s\n",
				link_start() ==
				0 ? "up" : "does not come up (cp link in the monitor)");
	}
	else
	{
		print("test mem quick|full [address length] | test link\n");
	}
}

static void
monitor(int argc, char **argv)
{
	(void) argc;
	(void) argv;

	if (info->version < 2)
	{
		print("this monitor cannot be called (version 2 needed)\n");
		return;
	}

	if (!console_on_acia0())
	{
		print("the monitor talks on the ACIA0: cont there to come back\n");
	}

	usb_close();				/* no DMA while the monitor works */
	mon_monitor();
	console_resume();
	print("\nconsole %c\n", info->console);
}

static void
restart(int argc, char **argv)
{
	volatile uint32_t n;

	(void) argc;
	(void) argv;
	print("restarting\n");
	usb_close();

	for(n = 0; n < 200000; n++)	/* the line empties */
	{
	}

	REG32(0xFFFE9000) = 0x100;	/* the watchdog */
	WDG(4) = 1;

	for(;;)
	{
		/* not a branch to itself, which stops the simulator */
		(void) WDG(4);
	}
}

static const struct
{
	const char *name;
	void (*run)(int, char **);
}
commands[] = {
	{"show", show},
	{"ls", list_files},
	{"boot", boot_command},
	{"b", boot_command},
	{"cat", type_file},
	{"flash", flash_console},
	{"set", set},
	{"clear", clear},
	{"examine", examine},
	{"e", examine},
	{"deposit", deposit},
	{"d", deposit},
	{"test", test},
	{"monitor", monitor},
	{"restart", restart},
};

#define AUTO_DELAY      5		/* seconds, if boot_delay cannot be read */

/* set auto_action boot : the console boots by itself after boot_delay seconds,
   the time the disks need to start, unless Ctrl-C is typed before */
static void
auto_boot(void)
{
	static char name[] = "boot";
	static char *argv[] = { name };
	int delay;
	unsigned left;
	uint32_t n;
	uint8_t last;
	uint8_t now;

	if (strcmp(get_variable("auto_action"), "boot") != 0)
	{
		return;
	}

	delay = parse_seconds(get_variable("boot_delay"));
	left = delay < 0 ? AUTO_DELAY : (unsigned) delay;
	print("boot in %u s (Ctrl-C to stop)\n", left);
	last = rtc_seconds();

	/* a clock which stands still does not hold the console */
	for(n = 0; left > 0 && n < 0x100000UL; n++)
	{
		if (interrupted())
		{
			print("stopped\n");
			return;
		}

		now = rtc_seconds();

		if (now != last)
		{
			last = now;
			left--;
			n = 0;
		}
	}

	/* with no delay too */
	if (interrupted())
	{
		print("stopped\n");
		return;
	}

	boot_command(1, argv);
}

static void
command_loop(void)
{
	static char line[128];
	char *argv[ARGS];
	unsigned i;

	for(;;)
	{
		char *p = line;
		int argc = 0;

		print(">>> ");

		if (!get_line(line, sizeof line))
		{
			continue;
		}

		while(argc < ARGS)
		{
			while(*p == ' ')
			{
				*p++ = '\0';
			}

			if (*p == '\0')
			{
				break;
			}

			argv[argc++] = p;

			{
				char *to = p;	/* "..." : the spaces inside are kept */
				int quoted = 0;

				while((*p != ' ' || quoted) && *p != '\0')
				{
					if (*p == '"')
					{
						quoted = !quoted;
						p++;
					}
					else
					{
						*to++ = *p++;
					}
				}

				if (*p == ' ')
				{
					p++;
				}

				*to = '\0';
			}
		}

		if (argc == 0)
		{
			continue;
		}

		if (strcmp(argv[0], "continue") == 0 || strcmp(argv[0], "c") == 0)
		{
			if (console_halted())
			{
				return;
			}

			print("continue: no system is halted\n");
			continue;
		}

		if (console_halted() && (strcmp(argv[0], "boot") == 0 ||
						strcmp(argv[0], "b") == 0 ||
						strcmp(argv[0], "test") == 0 ||
						strcmp(argv[0], "monitor") == 0))
		{
			print("%s: a system is halted (continue, or restart)\n", argv[0]);
			continue;
		}

		if (strcmp(argv[0], "help") == 0 || strcmp(argv[0], "?") == 0)
		{
			help();
			continue;
		}

		for(i = 0;
				i < sizeof commands / sizeof commands[0] &&
				strcmp(argv[0], commands[i].name) != 0; i++)
		{
		}

		if (i < sizeof commands / sizeof commands[0])
		{
			commands[i].run(argc, argv);
			net_close();
		}
		else
		{
			print("unknown command: %s (help)\n", argv[0]);
		}
	}
}

/* called by halt_entry (crt0.s), on the stack of the console */
void
halted_console(void)
{
	console_halt();
	print("\nhalted by the system (continue)\n");
	command_loop();
	print("continuing\n");
	console_continue();
}

/* called by reboot_entry (crt0.s), on the stack of the console : what was booted is noted, the SoC is reset, and the
   console which starts again boots it */
void
rebooted_console(void)
{
	console_halt();
	print("\nreboot asked by the system\n");
	boot_save_request();
	restart(0, 0);
}

/* the start after a reboot.  The variable is cleared first : a boot which fails does not come back for ever */
static int
reboot_pending(void)
{
	static char value[200];
	const char *v = get_variable("reboot_request");
	size_t l = strlen(v);

	if (l == 0)
	{
		return 0;
	}

	if (l >= sizeof value)
	{
		l = 0;
	}

	memcpy(value, v, l);
	value[l] = '\0';
	(void) set_variable("reboot_request", 0);

	if (interrupted())
	{
		print("stopped\n");
		return 1;
	}

	boot_again(value);
	return 1;
}

int
main(const struct info *block)
{
	info = block;
	console_select();
	banner();

	if (!reboot_pending())
	{
		auto_boot();
	}

	command_loop();				/* it returns only for a halted system */

	for(;;)
	{
	}
}
