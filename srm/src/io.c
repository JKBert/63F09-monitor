/* io.c : serial console of the SRM console. Copyright (C) 2026 Dr. BERTRAND
   Joel, Claude */
#include "srm.h"

#define CTRL_C  3

#define ON_ACIA0        1
#define ON_ACIA1        2
#define ON_SCREEN       4		/* and the PS/2 keyboard */

static int console = ON_ACIA0;	/* one of the three */

/* a system is stopped : the ACIA0 is polled, no interrupt */
static int halted;
static uint8_t link_saved;

/* bit 2 : the ACIA1 to its outside port */
#define LINK_CTRL       REG8(0xFFFE1021)

int
console_halted(void)
{
	return halted;
}

/* A character of the ACIA0, -1 : none : by the monitor, or polled. */
static int
line0_getc(void)
{
	if (halted)
	{
		return acia0_getc();
	}

	return mon_kbhit() ? (unsigned char) mon_getc() : -1;
}

/* The system has called halt : the console takes its devices back. */
void
console_halt(void)
{
	uint16_t w;
	uint16_t h;
	unsigned font;

	halted = 1;
	link_saved = LINK_CTRL & 0x04;
	LINK_CTRL = LINK_CTRL | 0x04;
	acia0_open();
	acia1_open();
	usb_rescan();		/* what the system or the hand has changed */

	if (console == ON_SCREEN)
	{
		board_display(&w, &h, &font);

		if (gfx_open(w, h, font) == 0)
		{
			kbd_open(get_variable("keyboard"));
		}
		else
		{
			console = ON_ACIA0;
		}
	}
}

void
console_continue(void)
{
	usb_close();		/* the USB of the system as it was */
	LINK_CTRL = (uint8_t) ((LINK_CTRL & ~0x04) | link_saved);
	halted = 0;
}

int
console_graphics(void)
{
	return console == ON_SCREEN;
}

int
console_on_acia0(void)
{
	return (console & ON_ACIA0) != 0;
}

/* The screen says its width ; that of a terminal on a serial line is not
   known : 80. */
unsigned
console_width(void)
{
	return (console & ON_SCREEN) != 0 ? gfx_columns() : 80;
}

static void
serial_put(char c)
{
	if ((console & ON_ACIA0) != 0)
	{
		if (halted)
		{
			acia0_putc(c);
		}
		else
		{
			mon_putc(c);
		}
	}

	if ((console & ON_ACIA1) != 0)
	{
		acia1_putc(c);
	}
}

static void
raw_put(char u)
{
	if ((console & ON_SCREEN) != 0)
	{
		gfx_putc(u);
	}

	if (u < 0x80)
	{
		serial_put(u);
	}
	else
	{
		serial_put((char) (0xC0 | (u >> 6)));
		serial_put((char) (0x80 | (u & 0x3F)));
	}
}

/* The character at s (n bytes, 1 at least) : its code, and the bytes it takes.
   A byte which does not start a sequence of UTF-8 is one of Latin-1.  0 : the
   sequence goes on after the n bytes. */
unsigned
utf8_next(const uint8_t *s, unsigned n, uint32_t *code)
{
	uint32_t v = s[0];
	uint32_t least;
	unsigned length;
	unsigned i;

	*code = v;

	if (v < 0xC2 || v > 0xF4)
	{
		return 1;
	}

	length = v >= 0xF0 ? 4 : v >= 0xE0 ? 3 : 2;
	least = length == 4 ? 0x10000 : length == 3 ? 0x800 : 0x80;
	v &= 0x3FU >> (length - 1);

	for(i = 1; i < length; i++)
	{
		if (i == n)
		{
			return 0;
		}

		if ((s[i] & 0xC0) != 0x80)
		{
			return 1;
		}

		v = (v << 6) | (s[i] & 0x3F);
	}

	/* a longer form than needed, or no character : not UTF-8 */
	if (v < least || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF))
	{
		return 1;
	}

	*code = v;
	return length;
}

/* A byte of a serial line : the character it completes, -1 : none.  What is not
   Latin-1 is dropped. */
static int
serial_byte(uint8_t b)
{
	static uint8_t part[4];
	static unsigned n;
	uint32_t code;
	unsigned used;

	if (b < 0x80)
	{
		n = 0;
		return b;
	}

	if ((b & 0xC0) != 0x80)
	{
		n = 0;
	}

	if (n == 0 && (b < 0xC2 || b > 0xF4))
	{
		return -1;
	}

	part[n++] = b;
	used = utf8_next(part, n, &code);

	if (used == 0)
	{
		return -1;
	}

	n = 0;
	return (used > 1 && code >= 0xA0 && code <= 0xFF) ? (int) code : -1;
}

/* The characters of the console are those of Latin-1 ; the serial lines speak
   UTF-8.  The controls of 0x80 to 0x9F, which a terminal obeys, are not
   written. */
void
put_char(char c)
{
	if (c >= 0x80 && c < 0xA0)
	{
		c = '?';
	}

	if (c == '\n')
	{
		raw_put('\r');
	}

	raw_put(c);
}

/* The console of the variable console. auto : the screen and the keyboard when
   both are there, else the ACIA0, which also serves when the screen cannot be
   had. The ACIA1 only when it is asked for. */
void
console_select(void)
{
	const char *v = get_variable("console");
	int automatic = (strcmp(v, "auto") == 0), graphics =
			(strcmp(v, "graphics") == 0);
	const char *keys = get_variable("keyboard");
	uint16_t w;
	uint16_t h;
	unsigned font;

	if (console == ON_SCREEN && (graphics || automatic))
	{
		kbd_open(keys);		/* the layout may have changed */
		return;
	}

	acia1_open();

	if ((automatic || graphics) && link_start() == 0 && (graphics ||
					(screen_present() && kbd_present())))
	{
		board_display(&w, &h, &font);

		if (gfx_open(w, h, font) == 0)
		{
			kbd_open(keys);
			print("console on the screen (Enter here takes it back)\n");
			console = ON_SCREEN;
			return;
		}
	}

	if (graphics)
	{
		print("no screen: the console stays on the ACIA0\n");
	}

	if (strcmp(v, "acia1") == 0)
	{
		if (console != ON_ACIA1)
		{
			print("console on the ACIA1 (Enter here takes it back)\n");
			console = ON_ACIA1;
		}
	}
	else if (console != ON_ACIA0)
	{
		console = ON_ACIA0;
		print("console on the ACIA0\n");
	}
}

void
console_resume(void)
{
	acia1_open();				/* the cp commands of the monitor use it */
}

/* What comes from the serial lines : the ACIA0, or the ACIA1 when it is the
   console. Enter on the ACIA0 takes the console back from the screen or the
   ACIA1, when nothing answers there. */
static int
serial_getc(void)
{
	int c = line0_getc();

	if (c >= 0)
	{
		if (console == ON_ACIA0)
		{
			return c;
		}

		if (c == '\r')
		{
			console = ON_ACIA0;
			print("\nconsole on the ACIA0 until the next start\n>>> ");
		}
	}

	return (console == ON_ACIA1) ? acia1_getc() : -1;
}

char
console_getc(void)
{
	for(;;)
	{
		int c;

		if (console == ON_SCREEN && (c = kbd_getc()) >= 0)
		{
			return (char) c;
		}

		if ((c = serial_getc()) >= 0 && (c = serial_byte((uint8_t) c)) >= 0)
		{
			return (char) c;
		}
	}
}

static void
put_number(uint32_t v, unsigned base, int width, char fill, int negative)
{
	char digits[12];
	int n = 0;

	do
	{
		digits[n++] = "0123456789ABCDEF"[v % base];
		v /= base;
	}
	while(v != 0);

	if (negative)
	{
		digits[n++] = '-';
	}

	for(; width > n; width--)
	{
		put_char(fill);
	}

	while(n > 0)
	{
		put_char(digits[--n]);
	}
}

void
print(const char *format, ...)
{
	va_list a;

	va_start(a, format);

	for(; *format != '\0'; format++)
	{
		int width = 0;
		int left = 0;
		char fill = ' ';

		if (*format != '%')
		{
			put_char(*format);
			continue;
		}

		format++;

		if (*format == '-')
		{
			left = 1;
			format++;
		}

		if (*format == '0')
		{
			fill = '0';
			format++;
		}

		while(*format >= '0' && *format <= '9')
		{
			width = 10 * width + (*format++ - '0');
		}

		switch (*format)
		{
			case 's':
			{
				const char *s = va_arg(a, const char *);
				int n = (int) strlen(s);

				while(!left && width-- > n)
				{
					put_char(' ');
				}

				while(*s != '\0')
				{
					put_char(*s++);
				}

				while(left && width-- > n)
				{
					put_char(' ');
				}

				break;
			}

			case 'c':
				put_char((char) va_arg(a, int));
				break;

			case 'd':
			{
				int v = va_arg(a, int);

				put_number(v < 0 ? (uint32_t) -v : (uint32_t) v, 10, width,
						fill, v < 0);
				break;
			}

			case 'u':
				put_number(va_arg(a, uint32_t), 10, width, fill, 0);
				break;

			case 'x':
				put_number(va_arg(a, uint32_t), 16, width, fill, 0);
				break;

			default:
				put_char(*format);
				break;
		}
	}

	va_end(a);
}

int
interrupted(void)
{
	int c;

	if (console == ON_SCREEN)
	{
		return kbd_ctrlc();
	}

	while((console & ON_ACIA0) != 0 && (c = line0_getc()) >= 0)
	{
		if (c == CTRL_C)
		{
			return 1;
		}
	}

	while((console & ON_ACIA1) != 0 && (c = acia1_getc()) >= 0)
	{
		if (c == CTRL_C)
		{
			return 1;
		}
	}

	return 0;
}

int
get_line(char *line, int size)
{
	int n = 0;

	for(;;)
	{
		char c = console_getc();

		if (c == '\r')
		{
			break;
		}

		if (c == CTRL_C)
		{
			print("^C\n");
			return 0;
		}

		if (c == 8 || c == 127)
		{
			if (n > 0)
			{
				n--;
				print("\b \b");
			}
		}
		else if (c == 21)		/* Ctrl-U */
		{
			for(; n > 0; n--)
			{
				print("\b \b");
			}
		}
		else if (c >= ' ' && (c < 0x80 || c >= 0xA0) && n < size - 1)
		{
			line[n++] = c;
			put_char(c);
		}
	}

	line[n] = '\0';
	print("\n");
	return 1;
}

int
parse_hex(const char *s, uint64_t *v)
{
	int n = 0;

	*v = 0;

	if (*s == '$')
	{
		s++;
	}

	for(; *s != '\0'; s++, n++)
	{
		unsigned d;

		if (*s >= '0' && *s <= '9')
		{
			d = *s - '0';
		}
		else if ((*s | 0x20) >= 'a' && (*s | 0x20) <= 'f')
		{
			d = (*s | 0x20) - 'a' + 10;
		}
		else
		{
			return -1;
		}

		*v = (*v << 4) | d;
	}

	return (n > 0 && n <= 16) ? 0 : -1;
}

int
parse_dec(const char *s, unsigned *v)
{
	*v = 0;

	if (*s == '\0')
	{
		return -1;
	}

	for(; *s != '\0'; s++)
	{
		if (*s < '0' || *s > '9' || *v > 100000000U)
		{
			return -1;
		}

		*v = 10 * *v + (unsigned) (*s - '0');
	}

	return 0;
}
