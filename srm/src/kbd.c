/* kbd.c : the PS/2 keyboard of the SoC (63F20), polled ; scan codes of set 2,
   the layout of the variable keyboard, ASCII only.
   Copyright (C) 2026 Dr. BERTRAND Joel, Claude */
#include "srm.h"

/* bit 0 : a byte is there ; write : 3 CLR, 0 EN */
#define KB_STATUS       REG8(0xFFFE2000)
#define KB_DATA         REG8(0xFFFE2001)

/* The printing keys, by rows from the top and from the left : their scan codes,
   then for each layout what they give alone, with Shift and with AltGr (a code
   then its character).  A space : nothing in ASCII, as the accented letters ;
   the dead keys give their character at once. */
#define KEYS    48

static const uint8_t position[KEYS] =
{
	0x0E, 0x16, 0x1E, 0x26, 0x25, 0x2E, 0x36, 0x3D, 0x3E, 0x46, 0x45, 0x4E, 0x55,
	0x15, 0x1D, 0x24, 0x2D, 0x2C, 0x35, 0x3C, 0x43, 0x44, 0x4D, 0x54, 0x5B,
	0x1C, 0x1B, 0x23, 0x2B, 0x34, 0x33, 0x3B, 0x42, 0x4B, 0x4C, 0x52, 0x5D,
	0x61, 0x1A, 0x22, 0x21, 0x2A, 0x32, 0x31, 0x3A, 0x41, 0x49, 0x4A,
};

struct layout
{
	const char *name;
	char normal[KEYS + 1];
	char shifted[KEYS + 1];
	const char *altgr;
};

/* *INDENT-OFF* */
static const struct layout layouts[] =
{
	{
		"us",
		"`1234567890-="
		"qwertyuiop[]"
		"asdfghjkl;'\\"
		"\\zxcvbnm,./",
		"~!@#$%^&*()_+"
		"QWERTYUIOP{}"
		"ASDFGHJKL:\"|"
		"|ZXCVBNM<>?",
		""
	},
	{
		"uk",
		"`1234567890-="
		"qwertyuiop[]"
		"asdfghjkl;'#"
		"\\zxcvbnm,./",
		"\254!\"\243$%^&*()_+"
		"QWERTYUIOP{}"
		"ASDFGHJKL:@~"
		"|ZXCVBNM<>?",
		""
	},
	{
		"fr",
		"\262&\351\"'(-\350_\347\340)="
		"azertyuiop\001$"
		"qsdfghjklm\371*"
		"<wxcvbn,;:!",
		" 1234567890\260+"
		"AZERTYUIOP\002\243"
		"QSDFGHJKLM%\265"
		">WXCVBN?./\247",
		"\x1E" "~" "\x25" "{" "\x26" "#" "\x2E" "[" "\x36" "|"
		"\x3D" "`" "\x3E" "\\" "\x45" "@" "\x46" "^" "\x4E" "]"
		"\x55" "}"
	},
	{
		"be",
		"\262&\351\"'(\247\350!\347\340)-"
		"azertyuiop\001$"
		"qsdfghjklm\371\265"
		"<wxcvbn,;:=",
		"\2631234567890\260_"
		"AZERTYUIOP\002*"
		"QSDFGHJKLM%\243"
		">WXCVBN?./+",
		"\x16" "|" "\x1E" "@" "\x26" "#" "\x36" "^" "\x45" "}"
		"\x46" "{" "\x4A" "~" "\x54" "[" "\x5B" "]" "\x5D" "`"
		"\x61" "\\"
	},
	{
		"de",
		"\0011234567890\337\003"
		"qwertzuiop\374+"
		"asdfghjkl\366\344#"
		"<yxcvbnm,.-",
		"\260!\"\247$%&/()=?\004"
		"QWERTZUIOP\334*"
		"ASDFGHJKL\326\304'"
		">YXCVBNM;:_",
		"\x15" "@" "\x3D" "{" "\x3E" "[" "\x45" "}" "\x46" "]"
		"\x4E" "\\" "\x5B" "~" "\x61" "|"
	},
	{
		"ch",
		"\2471234567890'\001"
		"qwertzuiop\374\002"
		"asdfghjkl\366\344$"
		"<yxcvbnm,.-",
		"\260+\"*\347%&/()=?\004"
		"QWERTZUIOP\350!"
		"ASDFGHJKL\351\340\243"
		">YXCVBNM;:_",
		"\x1E" "@" "\x26" "#" "\x3D" "|" "\x52" "{" "\x54" "["
		"\x55" "~" "\x5B" "]" "\x5D" "}" "\x61" "\\"
	},
	{
		"es",
		"\2721234567890'\241"
		"qwertyuiop\004+"
		"asdfghjkl\361\003\347"
		"<zxcvbnm,.-",
		"\252!\"\267$%&/()=?\277"
		"QWERTYUIOP\001*"
		"ASDFGHJKL\321\002\307"
		">ZXCVBNM;:_",
		"\x0E" "\\" "\x16" "|" "\x1E" "@" "\x25" "~" "\x26" "#"
		"\x52" "{" "\x54" "[" "\x5B" "]" "\x5D" "}"
	},
	{
		"it",
		"\\1234567890'\354"
		"qwertyuiop\350+"
		"asdfghjkl\362\340\371"
		"<zxcvbnm,.-",
		"|!\"\243$%&/()=?^"
		"QWERTYUIOP\351*"
		"ASDFGHJKL\347\260\247"
		">ZXCVBNM;:_",
		"\x4C" "@" "\x52" "#" "\x54" "[" "\x5B" "]"
	},
};
/* *INDENT-ON* */

#define AHEAD   64				/* characters typed ahead */

static char ring[AHEAD];
static unsigned head;
static unsigned tail;
static const struct layout *layout = layouts;
static uint8_t breaking;
static uint8_t extended;
static uint8_t shift;
static uint8_t control;
static uint8_t altgr;
static uint8_t caps;
static uint8_t dead;			/* 1 to 4 : an accent waits for its letter */

#define DEAD    0x100			/* from character() : DEAD + an accent */

/* the accents alone, and what they make of the letters */
static const char accents[] = "^\250\264`";
static const char letters[] = "aeiouyAEIOUY";
static const uint8_t composed[4][12] =
{
	{0xE2, 0xEA, 0xEE, 0xF4, 0xFB, 0, 0xC2, 0xCA, 0xCE, 0xD4, 0xDB, 0},
	{0xE4, 0xEB, 0xEF, 0xF6, 0xFC, 0xFF, 0xC4, 0xCB, 0xCF, 0xD6, 0xDC, 0},
	{0xE1, 0xE9, 0xED, 0xF3, 0xFA, 0xFD, 0xC1, 0xC9, 0xCD, 0xD3, 0xDA, 0xDD},
	{0xE0, 0xE8, 0xEC, 0xF2, 0xF9, 0, 0xC0, 0xC8, 0xCC, 0xD2, 0xD9, 0}
};

/* name : a value of the variable keyboard ; the first one when unknown */
void
kbd_open(const char *name)
{
	unsigned i;

	layout = layouts;

	for(i = 0; i < sizeof layouts / sizeof layouts[0]; i++)
	{
		if (strcmp(name, layouts[i].name) == 0)
		{
			layout = &layouts[i];
		}
	}

	head = tail = 0;
	breaking = extended = shift = control = altgr = caps = dead = 0;
	KB_STATUS = 0x09;			/* errors cleared, enabled, no interrupt */
	(void) usb_start();			/* a USB keyboard too */
}

static int character(uint8_t code, int shift, int control, int altgr);

static int
decode(uint8_t code)
{
	int up;
	int ext;

	if (code == 0xF0)
	{
		breaking = 1;
		return -1;
	}

	if (code == 0xE0)
	{
		extended = 1;
		return -1;
	}

	up = breaking;
	ext = extended;
	breaking = extended = 0;

	if (code == 0x12 || code == 0x59)
	{
		if (!ext)				/* E0 12 comes with some keys : not a shift */
		{
			shift = !up;
		}

		return -1;
	}

	if (code == 0x14)
	{
		control = !up;
		return -1;
	}

	if (code == 0x11)
	{
		if (ext)
		{
			altgr = !up;
		}

		return -1;
	}

	if (up)
	{
		return -1;
	}

	switch (code)
	{
		case 0x58:
			caps = !caps;
			return -1;
		case 0x5A:
			return '\r';
		case 0x66:
			return 8;
		case 0x76:
			return 27;
	}

	if (ext)
	{
		/* the / of the keypad ; arrows and the others : nothing */
		return (code == 0x4A) ? '/' : -1;
	}

	return character(code, shift, control, altgr);
}

/* The character of the scan code of a printing key ; -1 : none */
static int
character(uint8_t code, int shift, int control, int altgr)
{
	const char *a;
	unsigned i;
	int letter;
	char c;

	if (code == 0x0D)
	{
		return '\t';
	}

	if (code == 0x29)
	{
		return ' ';
	}

	for(i = 0; i < KEYS && position[i] != code; i++)
	{
	}

	if (i == KEYS)
	{
		return -1;
	}

	c = layout->normal[i];
	/* the letters of Caps Lock : the accented ones which have a capital */
	letter = (c >= 'a' && c <= 'z')
			|| (c >= 0xE0 && layout->shifted[i] == c - 0x20);

	if (control && c >= 'a' && c <= 'z')
	{
		return c & 0x1F;
	}

	if (altgr)
	{
		for(a = layout->altgr; a[0] != '\0' && (uint8_t) a[0] != code; a += 2)
		{
		}

		if (a[0] == '\0')
		{
			return -1;
		}

		/* AltGr and Shift on [ and ] : { and } */
		return (shift && (a[1] == '[' || a[1] == ']')) ? a[1] + 0x20 : a[1];
	}

	if (shift ^ (caps && letter))
	{
		c = layout->shifted[i];
	}

	if (c >= 1 && c <= 4)
	{
		return DEAD + c;
	}

	return c != ' ' ? c : -1;
}

static void
push(int c)
{
	if (c >= 0 && head - tail < AHEAD)
	{
		ring[head++ % AHEAD] = (char) c;
	}
}

/* A key : a dead one waits for the next, which takes its accent. */
static void
keep(int c)
{
	unsigned i;
	unsigned accent = dead;

	if (c < 0)
	{
		return;
	}

	dead = 0;

	if (c > DEAD)
	{
		if (accent != 0)
		{
			push(accents[accent - 1]);
		}

		/* the same twice : the accent alone, once */
		dead = (accent == (unsigned) (c - DEAD)) ? 0 : (uint8_t) (c - DEAD);
		return;
	}

	if (accent != 0)
	{
		if (c == 8)
		{
			return;					/* the accent given up */
		}

		for(i = 0; letters[i] != '\0' && letters[i] != c; i++)
		{
		}

		if (letters[i] != '\0' && composed[accent - 1][i] != 0)
		{
			c = composed[accent - 1][i];
		}
		else
		{
			push(accents[accent - 1]);

			if (c == ' ')
			{
				return;
			}
		}
	}

	push(c);
}

/* A key of a USB keyboard (usage of HID) with its modifiers : the same
   layouts as PS/2, by the scan code of the key at the same place. */
void
kbd_usage(uint8_t usage, uint8_t modifiers)
{
	/* usages $04 (A) to $38 (/) */
	static const uint8_t code[0x39 - 0x04] = {
		0x1C, 0x32, 0x21, 0x23, 0x24, 0x2B, 0x34, 0x33, 0x43, 0x3B, 0x42,
		0x4B, 0x3A, 0x31, 0x44, 0x4D, 0x15, 0x2D, 0x1B, 0x2C, 0x3C, 0x2A,
		0x1D, 0x22, 0x35, 0x1A,
		0x16, 0x1E, 0x26, 0x25, 0x2E, 0x36, 0x3D, 0x3E, 0x46, 0x45,
		0, 0, 0, 0, 0x29,		/* enter, escape, backspace, tab */
		0x4E, 0x55, 0x54, 0x5B, 0x5D, 0x5D, 0x4C, 0x52, 0x0E, 0x41, 0x49,
		0x4A,
	};
	static const char keypad[] = "/*-+\r1234567890.";

	int shifted = (modifiers & 0x22) != 0;
	int ctrl = (modifiers & 0x11) != 0;
	int gr = (modifiers & 0x40) != 0;

	switch (usage)
	{
		case 0x28:
			keep('\r');
			return;
		case 0x29:
			keep(27);
			return;
		case 0x2A:
			keep(8);
			return;
		case 0x2B:
			keep('\t');
			return;
		case 0x39:
			caps = !caps;
			return;
	}

	if (usage >= 0x54 && usage <= 0x63)
	{
		keep(keypad[usage - 0x54]);
	}
	else if (usage == 0x64)		/* left of Z (ISO) */
	{
		keep(character(0x61, shifted, ctrl, gr));
	}
	else if (usage >= 0x04 && usage <= 0x38 && code[usage - 0x04] != 0)
	{
		keep(character(code[usage - 0x04], shifted, ctrl, gr));
	}
}

/* A keyboard answers the echo command ($EE) with $EE. */
static int
ps2_present(void)
{
	uint32_t n;

	KB_STATUS = 0x09;

	for(n = 0; n < 16 && (KB_STATUS & 0x01) != 0; n++)
	{
		(void) KB_DATA;
	}

	KB_DATA = 0xEE;

	for(n = 0; n < 400000UL; n++)
	{
		uint8_t st = KB_STATUS;

		if ((st & 0x01) != 0 && KB_DATA == 0xEE)
		{
			return 1;
		}

		if ((st & 0x10) != 0)	/* nobody took the byte */
		{
			break;
		}
	}

	return 0;
}

int
kbd_present(void)
{
	return ps2_present() || usb_keyboard();
}

/* The keyboard holds 16 bytes only : they are taken as soon as possible. */
void
kbd_poll(void)
{
	while((KB_STATUS & 0x01) != 0)
	{
		keep(decode(KB_DATA));
	}

	usb_keyboard_poll();
}

int
kbd_getc(void)
{
	kbd_poll();
	return (head != tail) ? ring[tail++ % AHEAD] : -1;
}

/* 1 : Ctrl-C was typed ; it takes with it everything typed before and after */
int
kbd_ctrlc(void)
{
	unsigned i;

	kbd_poll();

	for(i = tail; i != head; i++)
	{
		if (ring[i % AHEAD] == 3)
		{
			tail = head;
			return 1;
		}
	}

	return 0;
}
