/* usb.c : the USB of the companion (63F60, compatible EHCI), polled : the hub
   of the board, a boot keyboard and mass storages (bulk only).

   The lists and the buffers of the controller are in the work area, their
   words big endian (X_CTRL.DESC_BE).  The controller writes the memory by
   itself : usb_close() stops it before anything else uses the memory.

   While a system is halted, the controller is its own : the console borrows it
   without any reset (borrow()), the schedules of the system stopped, and
   release() puts everything back before the system continues.  The keyboard is
   read with control transfers alone, which change no data toggle.  A disk which
   is read gets new toggles (recover()) : the system has to do the same after
   continue (boot.h).

   A device is not trusted : every length which it gives is bounded, every wait
   ends.
   Copyright (C) 2026 Dr. BERTRAND Joël, Claude */
#include "srm.h"

#define USB(r)			REG32(0xE0040000UL + (r))	/* slot 8 */
#define ID				0x0C
#define USBCMD			0x10
#define USBSTS			0x14
#define USBINTR			0x18
#define FRINDEX			0x1C
#define CTRLDSSEGMENT	0x20
#define PERIODICBASE	0x24
#define ASYNCADDR		0x28
#define PORTSC			0x54
#define X_CTRL			0x60

#define ID_63F60		0x63F60001UL
#define RUN				0x00080001UL	/* RS, threshold 8 micro-frames */
#define PSE				0x10UL
#define ASE				0x20UL
#define HCRESET			0x02UL
#define IAAD			0x40UL

/* in the work area */
#define FRAMES			(work_area() + WORK_USB)	/* 4 KiB */
#define ASYNC_QH		(FRAMES + 0x1000)
#define KBD_QH			(FRAMES + 0x1080)
#define QTD(n)			(FRAMES + 0x1100 + 64 * (n))
#define KBD_QTD			QTD(3)
#define SETUP			(FRAMES + 0x1400)
#define DATA			(FRAMES + 0x1500)	/* 256 bytes */
#define COMMAND			(FRAMES + 0x1800)	/* CBW, then CSW */
#define STATUS			(FRAMES + 0x1840)
#define REPORT			(FRAMES + 0x1900)

#define PID_OUT			0
#define PID_IN			1
#define PID_SETUP		2
#define FULL			0
#define LOW				1
#define HIGH			2

#define DISKS			9		/* by port of the hub, 0 : root */
#define PIECE			0x4000UL	/* bytes of one transfer */

struct device
{
	uint8_t address;
	uint8_t speed;
	uint8_t hub;
	uint8_t port;
	uint8_t mps0;
};

struct disk_device
{
	struct device dev;
	/* bulk endpoints, 0 : no disk */
	uint8_t in;
	uint8_t out;
	uint16_t mps_in;
	uint16_t mps_out;
	uint8_t toggle_in;
	uint8_t toggle_out;
	uint8_t interface;
	uint8_t recovered;			/* borrowed : it has had its new toggles */
};

static struct disk_device disks[DISKS];
static struct device keyboard;
static uint8_t keyboard_ep;
static uint8_t held[6];
static int started;
static int has_keyboard;
static int absent;
static uint8_t addresses;
static uint32_t tag;

/* the controller of a halted system, and what it had */
static int borrowed;
static struct
{
	uint32_t cmd;
	uint32_t status;
	uint32_t intr;
	uint32_t segment;
	uint32_t periodic;
	uint32_t async;
	uint32_t ctrl;
	struct iom_window window;
	struct iom_window data;
} saved;
static uint8_t keyboard_interface;
static uint8_t keyboard_protocol;	/* before SET_PROTOCOL */
static uint32_t polled;				/* FRINDEX at the last GET_REPORT */
static unsigned failures;

static void release(void);

static volatile uint32_t *
word(uint32_t address)
{
	return (volatile uint32_t *) address;
}

/* FRINDEX counts the micro-frames of 125 us while the controller runs */
static uint32_t
now(void)
{
	return USB(FRINDEX) & 0x3FFF;
}

/* 0 : the bits of mask at address are value within ms milliseconds */
static int
await(uint32_t address, uint32_t mask, uint32_t value, unsigned ms)
{
	uint32_t last = now();
	uint32_t passed = 0;
	uint32_t spins;

	for(spins = 0; spins < 0x00400000UL; spins++)
	{
		uint32_t t;

		if ((*word(address) & mask) == value)
		{
			return 0;
		}

		t = now();
		passed += (t - last) & 0x3FFF;
		last = t;

		if (passed >= 8UL * ms)
		{
			break;
		}
	}

	return -1;
}

static void
delay(unsigned ms)
{
	(void) await(FRINDEX + 0xE0040000UL, 0, 1, ms);
}

void
usb_close(void)
{
	unsigned i;

	if (!started)
	{
		return;
	}

	if (borrowed)
	{
		release();
		return;
	}

	USB(USBCMD) = 0;
	(void) await(0xE0040000UL + USBSTS, 0x1000, 0x1000, 100);	/* halted */
	USB(X_CTRL) = 0x101;		/* no more DMA */
	iommu_close(IOM_USB, IOM_DATA, 0);
	iommu_close(IOM_USB, IOM_STATIC, 0);
	started = 0;
	has_keyboard = 0;

	for(i = 0; i < DISKS; i++)
	{
		disks[i].in = 0;
	}
}

/* Everything is looked for again at the next use : what was plugged since */
void
usb_rescan(void)
{
	usb_close();
	absent = 0;
}

/* ------------------------------------------------------------- transfers */

static void
qtd(uint32_t at, uint32_t next, uint32_t alternate, unsigned pid,
		unsigned toggle, uint32_t bytes, uint32_t buffer)
{
	unsigned i;

	*word(at) = next;
	*word(at + 4) = alternate;
	*word(at + 12) = buffer;

	for(i = 1; i < 5; i++)
	{
		*word(at + 12 + 4 * i) = (buffer & ~0xFFFUL) + 0x1000 * i;
	}

	for(i = 0; i < 5; i++)
	{
		*word(at + 32 + 4 * i) = 0;
	}

	/* three errors allowed ; active */
	*word(at + 8) = ((uint32_t) toggle << 31) | (bytes << 16) | (3UL << 10)
			| ((uint32_t) pid << 8) | 0x80;
}

static void
queue_head(uint32_t at, uint32_t link, const struct device *d, unsigned ep,
		unsigned mps, uint32_t flags, uint32_t masks)
{
	unsigned i;

	for(i = 0; i < 17; i++)
	{
		*word(at + 4 * i) = 0;
	}

	*word(at) = link;
	*word(at + 4) = d->address | ((uint32_t) ep << 8)
			| ((uint32_t) d->speed << 12) | ((uint32_t) mps << 16) | flags;
	*word(at + 8) = masks | ((uint32_t) d->hub << 16)
			| ((uint32_t) d->port << 23) | (1UL << 30);
	*word(at + 16) = 1;			/* next qTD : none */
	*word(at + 20) = 1;
}

/* The qTDs from first on the asynchronous list, until the last one is done.
   0 : done without error. */
static int
run(uint32_t first, unsigned count, unsigned ms)
{
	uint32_t last = QTD(count - 1);
	uint32_t start = now();
	uint32_t passed = 0;
	uint32_t spins;
	int status = -1;
	/* the periodic list of a halted system stays stopped */
	uint32_t periodic = (has_keyboard && !borrowed) ? PSE : 0;

	*word(ASYNC_QH + 16) = first;
	USB(ASYNCADDR) = ASYNC_QH;
	USB(USBCMD) = RUN | ASE | periodic;

	for(spins = 0; spins < 0x00400000UL && passed < 8UL * ms; spins++)
	{
		uint32_t t;
		unsigned i;
		unsigned halted = 0;

		for(i = 0; i < count; i++)
		{
			halted |= *word(QTD(i) + 8) & 0x40;
		}

		if (halted != 0)
		{
			break;
		}

		if ((*word(last + 8) & 0x80) == 0)
		{
			status = 0;
			break;
		}

		t = now();
		passed += (t - start) & 0x3FFF;
		start = t;
	}

	USB(USBCMD) = RUN | periodic;

	if (await(0xE0040000UL + USBSTS, 0x8000, 0, 100) != 0)
	{
		status = -1;
	}

	return status;
}

/* A control transfer : n bytes of data at DATA (n <= 256).  The bytes moved,
   -1 : failed. */
static int
control(const struct device *d, uint8_t type, uint8_t request, uint16_t value,
		uint16_t index, uint16_t n)
{
	volatile uint8_t *s = (volatile uint8_t *) SETUP;
	unsigned in = (type & 0x80) != 0;
	unsigned status;
	unsigned count;
	uint32_t flags;

	s[0] = type;
	s[1] = request;
	s[2] = (uint8_t) value;
	s[3] = (uint8_t) (value >> 8);
	s[4] = (uint8_t) index;
	s[5] = (uint8_t) (index >> 8);
	s[6] = (uint8_t) n;
	s[7] = (uint8_t) (n >> 8);

	if (in)
	{
		memset((void *) DATA, 0, 256);
	}

	count = n != 0 ? 3 : 2;
	status = count - 1;
	qtd(QTD(0), QTD(1), 1, PID_SETUP, 0, 8, SETUP);

	if (n != 0)
	{
		qtd(QTD(1), QTD(2), QTD(2), in ? PID_IN : PID_OUT, 1, n, DATA);
	}

	qtd(QTD(status), 1, 1, (n != 0 && in) ? PID_OUT : PID_IN, 1, 0, SETUP);

	/* reclamation head ; toggles from the qTDs ; the flag of control for a
	   device which is not high speed */
	flags = 0xC000 | (d->speed != HIGH ? 0x08000000UL : 0);
	queue_head(ASYNC_QH, ASYNC_QH | 2, d, 0, d->mps0, flags, 0);

	if (run(QTD(0), count, 1000) != 0)
	{
		return -1;
	}

	if (n == 0)
	{
		return 0;
	}

	return (int) n - (int) ((*word(QTD(1) + 8) >> 16) & 0x7FFF);
}

/* n bytes on a bulk endpoint ; 0 : all of them moved */
static int
bulk(struct disk_device *k, int in, uint32_t address, uint32_t n)
{
	uint8_t *toggle = in ? &k->toggle_in : &k->toggle_out;

	qtd(QTD(0), 1, 1, in ? PID_IN : PID_OUT, *toggle, n, address);
	queue_head(ASYNC_QH, ASYNC_QH | 2, &k->dev, in ? k->in : k->out,
			in ? k->mps_in : k->mps_out, 0xC000, 0);

	if (run(QTD(0), 1, 5000) != 0 || ((*word(QTD(0) + 8) >> 16) & 0x7FFF) != 0)
	{
		return -1;
	}

	*toggle = (uint8_t) (*word(ASYNC_QH + 24) >> 31);
	return 0;
}

/* --------------------------------------------------------- mass storage */

/* The reset recovery of the bulk only transport : both toggles start again at
   0, in the device and here.  0 : done. */
static int
recover(struct disk_device *k)
{
	k->toggle_in = k->toggle_out = 0;

	if (control(&k->dev, 0x21, 255, 0, k->interface, 0) != 0
			|| control(&k->dev, 0x02, 1, 0, (uint16_t) (0x80 | k->in), 0) != 0
			|| control(&k->dev, 0x02, 1, 0, k->out, 0) != 0)
	{
		return -1;
	}

	return 0;
}

/* The transport of k has failed : everything starts again next time */
static void
broken(struct disk_device *k)
{
	if (borrowed)
	{
		k->recovered = 0;
	}
	else
	{
		usb_close();
	}
}

/* A SCSI command of cdb_length bytes, n bytes of data from the device.
   0 : done, 1 : the device says no, -1 : the transport failed. */
static int
scsi(struct disk_device *k, const uint8_t *cdb, unsigned cdb_length,
		uint32_t address, uint32_t n)
{
	volatile uint8_t *c = (volatile uint8_t *) COMMAND;
	volatile uint8_t *s = (volatile uint8_t *) STATUS;
	unsigned i;

	/* the toggles of a halted system are not known */
	if (borrowed && !k->recovered)
	{
		if (recover(k) != 0)
		{
			return -1;
		}

		k->recovered = 1;
	}

	tag++;
	memset((void *) COMMAND, 0, 31);
	memset((void *) STATUS, 0, 13);
	c[0] = 'U';
	c[1] = 'S';
	c[2] = 'B';
	c[3] = 'C';

	for(i = 0; i < 4; i++)
	{
		c[4 + i] = (uint8_t) (tag >> (8 * i));
		c[8 + i] = (uint8_t) (n >> (8 * i));
	}

	c[12] = 0x80;
	c[14] = (uint8_t) cdb_length;

	for(i = 0; i < cdb_length; i++)
	{
		c[15 + i] = cdb[i];
	}

	/* the data in may be in the lists (DATA) : they are already open */
	iommu_open(IOM_USB, IOM_DATA, address, n, IOM_WRITE, 0);

	if (bulk(k, 0, COMMAND, 31) != 0
			|| (n != 0 && bulk(k, 1, address, n) != 0)
			|| bulk(k, 1, STATUS, 13) != 0)
	{
		iommu_close(IOM_USB, IOM_DATA, 0);
		return -1;
	}

	iommu_close(IOM_USB, IOM_DATA, 0);

	if (s[0] != 'U' || s[1] != 'S' || s[2] != 'B' || s[3] != 'S'
			|| s[4] != (uint8_t) tag || s[5] != (uint8_t) (tag >> 8))
	{
		return -1;
	}

	/* done, and no byte is missing */
	return (s[12] == 0 && (s[8] | s[9] | s[10] | s[11]) == 0) ? 0 : 1;
}

/* the n bytes at p, the high one first */
static uint64_t
be(const volatile uint8_t *p, unsigned n)
{
	uint64_t v = 0;
	unsigned i;

	for(i = 0; i < n; i++)
	{
		v = (v << 8) | p[i];
	}

	return v;
}

/* The disk of the port ; 0 : ready, *sectors of 512 bytes */
int
usb_disk_open(unsigned port, uint64_t *sectors)
{
	static const uint8_t ready[6] = { 0 };
	static const uint8_t capacity[10] = { 0x25 };
	/* SERVICE ACTION IN (16), READ CAPACITY, 32 bytes */
	static const uint8_t capacity16[16] =
	{
		0x9E, 0x10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 32, 0, 0
	};
	const volatile uint8_t *p = (const volatile uint8_t *) DATA;
	struct disk_device *k;
	unsigned tries;
	uint64_t last;
	uint32_t size;
	int r = 1;

	if (usb_start() != 0 || port >= DISKS || disks[port].in == 0)
	{
		return -1;
	}

	k = &disks[port];

	/* the medium may say first that it has changed */
	for(tries = 0; tries < 8 && r > 0; tries++)
	{
		r = scsi(k, ready, 6, DATA, 0);

		if (r > 0)
		{
			delay(100);
		}
	}

	if (r != 0 || (r = scsi(k, capacity, 10, DATA, 8)) != 0)
	{
		if (r < 0)
		{
			broken(k);
		}

		return -1;
	}

	last = be(p, 4);
	size = (uint32_t) be(p + 4, 4);

	/* too large for READ CAPACITY (10) : READ CAPACITY (16) says it */
	if (last == 0xFFFFFFFFUL)
	{
		if ((r = scsi(k, capacity16, 16, DATA, 32)) != 0)
		{
			if (r < 0)
			{
				broken(k);
			}

			return -1;
		}

		last = be(p, 8);
		size = (uint32_t) be(p + 8, 4);
	}

	if (size != 512)
	{
		print("USB disk: only blocks of 512 bytes are read\n");
		return -1;
	}

	/* so that no size nor address in bytes overflows */
	if (last >= (uint64_t) 1 << 48)
	{
		return -1;
	}

	*sectors = last + 1;
	return 0;
}

/* INQUIRY : vendor and product, 24 characters.  0 : done */
int
usb_disk_name(unsigned port, char *name)
{
	static const uint8_t inquiry[6] = { 0x12, 0, 0, 0, 36, 0 };
	const volatile uint8_t *p = (const volatile uint8_t *) DATA;
	unsigned i;

	if (usb_start() != 0 || port >= DISKS || disks[port].in == 0
			|| scsi(&disks[port], inquiry, 6, DATA, 36) != 0)
	{
		return -1;
	}

	for(i = 0; i < 24; i++)
	{
		name[i] = (p[8 + i] >= ' ' && p[8 + i] < 127) ? (char) p[8 + i] : ' ';
	}

	while(i > 0 && name[i - 1] == ' ')
	{
		i--;
	}

	name[i] = '\0';
	return 0;
}

/* READ (10), which every disk knows, else READ (16) beyond its 32 bits ;
   0 : done */
int
usb_disk_read(unsigned port, uint64_t lba, uint32_t count, uint32_t address)
{
	if (usb_start() != 0 || port >= DISKS || disks[port].in == 0)
	{
		return -1;
	}

	while(count > 0)
	{
		uint32_t n = (count > PIECE / 512) ? PIECE / 512 : count;
		uint8_t cdb[16] = { 0 };
		unsigned length;
		unsigned i;
		int r;

		if (((lba + n - 1) >> 32) == 0)
		{
			cdb[0] = 0x28;
			length = 10;

			for(i = 0; i < 4; i++)
			{
				cdb[2 + i] = (uint8_t) (lba >> (24 - 8 * i));
			}

			cdb[8] = (uint8_t) n;
		}
		else
		{
			cdb[0] = 0x88;
			length = 16;

			for(i = 0; i < 8; i++)
			{
				cdb[2 + i] = (uint8_t) (lba >> (56 - 8 * i));
			}

			cdb[13] = (uint8_t) n;
		}

		r = scsi(&disks[port], cdb, length, address, n * 512);

		if (r != 0)
		{
			if (r < 0)
			{
				broken(&disks[port]);
			}

			return -1;
		}

		lba += n;
		count -= n;
		address += n * 512;
	}

	return 0;
}

/* ------------------------------------------------------------- keyboard */

static void
keyboard_arm(void)
{
	qtd(KBD_QTD, 1, 1, PID_IN, 0, 8, REPORT);
	*word(KBD_QH + 16) = KBD_QTD;
}

static void
keyboard_start(void)
{
	unsigned i;
	/* start in the first micro-frame, complete in the frames 2 to 4 */
	uint32_t masks = keyboard.speed == HIGH ? 0x01 : 0x1C01;

	/* toggle kept by the queue head */
	queue_head(KBD_QH, 1, &keyboard, keyboard_ep, 8, 0, masks);

	for(i = 0; i < 1024; i++)
	{
		*word(FRAMES + 4 * i) = KBD_QH | 2;
	}

	memset(held, 0, sizeof(held));
	keyboard_arm();
	has_keyboard = 1;
	USB(PERIODICBASE) = FRAMES;
	USB(USBCMD) = RUN | PSE;
}

/* A report of the boot protocol : the keys which were not held */
static void
report(const volatile uint8_t *r)
{
	uint8_t keys[6];
	unsigned i;
	unsigned j;

	for(i = 0; i < 6; i++)
	{
		keys[i] = r[2 + i];
	}

	for(i = 0; i < 6; i++)
	{
		for(j = 0; j < 6 && held[j] != keys[i]; j++)
		{
		}

		if (j == 6 && keys[i] > 3)	/* 0 to 3 : errors */
		{
			kbd_usage(keys[i], r[0]);
		}
	}

	memcpy(held, keys, sizeof(held));
}

/* Borrowed controller : the report is asked for (GET_REPORT) every 10 ms */
static void
ask_report(void)
{
	if (((now() - polled) & 0x3FFF) < 80)
	{
		return;
	}

	polled = now();

	if (control(&keyboard, 0xA1, 1, 0x0100, keyboard_interface, 8) == 8)
	{
		failures = 0;
		report((const volatile uint8_t *) DATA);
	}
	else if (++failures >= 8)
	{
		has_keyboard = 0;		/* it is gone */
	}
}

/* The report which has arrived, if any */
void
usb_keyboard_poll(void)
{
	uint32_t token;

	if (!has_keyboard)
	{
		return;
	}

	if (borrowed)
	{
		ask_report();
		return;
	}

	token = *word(KBD_QTD + 8);

	if ((token & 0x80) != 0)
	{
		return;
	}

	if ((token & 0x40) != 0)	/* halted : it is gone */
	{
		has_keyboard = 0;
		return;
	}

	if (8 - ((token >> 16) & 0x7FFF) == 8)
	{
		report((const volatile uint8_t *) REPORT);
	}

	keyboard_arm();
}

int
usb_keyboard(void)
{
	return usb_start() == 0 && has_keyboard;
}

/* ---------------------------------------------------------- enumeration */

/* The address, the configuration, and what the device is.  Returns its class
   (9 : hub), -1 : failed. */
static int
enumerate(struct device *d, unsigned unit)
{
	const volatile uint8_t *p = (const volatile uint8_t *) DATA;
	uint8_t config[256];
	uint8_t value;
	uint8_t class = 0;
	uint8_t sub = 0;
	uint8_t proto = 0;
	uint8_t interface = 0;
	uint8_t key_ep = 0;
	uint8_t in = 0;
	uint8_t out = 0;
	uint16_t mps_in = 0;
	uint16_t mps_out = 0;
	unsigned at;
	unsigned total;
	unsigned device_class;

	d->address = 0;
	d->mps0 = d->speed == HIGH ? 64 : 8;

	if (control(d, 0x80, 6, 0x0100, 0, 8) != 8)
	{
		return -1;
	}

	device_class = p[4];
	d->mps0 = p[7];

	if ((d->mps0 != 8 && d->mps0 != 16 && d->mps0 != 32 && d->mps0 != 64)
			|| addresses >= 127
			|| control(d, 0x00, 5, addresses + 1, 0, 0) != 0)
	{
		return -1;
	}

	d->address = ++addresses;
	delay(2);

	if (control(d, 0x80, 6, 0x0200, 0, 9) != 9 || p[1] != 2)
	{
		return -1;
	}

	total = p[2] | ((unsigned) p[3] << 8);
	total = total > sizeof(config) ? sizeof(config) : total;

	if (total < 9 || control(d, 0x80, 6, 0x0200, 0, total) != (int) total)
	{
		return -1;
	}

	for(at = 0; at < total; at++)
	{
		config[at] = p[at];
	}

	value = config[5];

	/* the first interface which is known, and its endpoints */
	for(at = 0; at + 2 <= total && config[at] >= 2
			&& at + config[at] <= total; at += config[at])
	{
		const uint8_t *e = config + at;

		if (e[1] == 4 && e[0] >= 9)
		{
			if ((class == 3 && key_ep != 0) || (class == 8 && in && out))
			{
				break;
			}

			interface = e[2];
			class = e[5];
			sub = e[6];
			proto = e[7];
			key_ep = in = out = 0;
		}
		else if (e[1] == 5 && e[0] >= 7)
		{
			unsigned mps = (e[4] | ((unsigned) e[5] << 8)) & 0x7FF;

			if (mps == 0 || mps > 512 || (e[2] & 0x0F) == 0)
			{
				continue;
			}

			if ((e[3] & 3) == 3 && (e[2] & 0x80) != 0)
			{
				key_ep = e[2] & 0x0F;
			}
			else if ((e[3] & 3) == 2 && (e[2] & 0x80) != 0)
			{
				in = e[2] & 0x0F;
				mps_in = (uint16_t) mps;
			}
			else if ((e[3] & 3) == 2)
			{
				out = e[2] & 0x0F;
				mps_out = (uint16_t) mps;
			}
		}
	}

	if (control(d, 0x00, 9, value, 0, 0) != 0)
	{
		return -1;
	}

	if (class == 3 && sub == 1 && proto == 1 && key_ep != 0 && keyboard_ep == 0)
	{
		/* boot protocol, reports on a change only */
		(void) control(d, 0x21, 11, 0, interface, 0);
		(void) control(d, 0x21, 10, 0, interface, 0);
		keyboard = *d;
		keyboard_ep = key_ep;
	}
	else if (class == 8 && sub == 6 && proto == 0x50 && in != 0 && out != 0
			&& unit < DISKS)
	{
		struct disk_device *k = &disks[unit];

		k->dev = *d;
		k->in = in;
		k->out = out;
		k->mps_in = mps_in;
		k->mps_out = mps_out;
		k->toggle_in = k->toggle_out = 0;
		k->interface = interface;
	}

	return (int) device_class;
}

/* The ports of the hub h */
static void
hub(const struct device *h)
{
	const volatile uint8_t *p = (const volatile uint8_t *) DATA;
	unsigned ports;
	unsigned port;
	unsigned wait;
	unsigned tries;

	if (control(h, 0xA0, 6, 0x2900, 0, 9) < 7 || p[1] != 0x29)
	{
		return;
	}

	ports = p[2] > 8 ? 8 : p[2];
	wait = 2 * p[5];

	for(port = 1; port <= ports; port++)
	{
		(void) control(h, 0x23, 3, 8, port, 0);	/* power */
	}

	delay(wait + 100);

	for(port = 1; port <= ports; port++)
	{
		struct device d;
		uint32_t status = 0;

		/* reset */
		if (control(h, 0xA3, 0, 0, port, 4) != 4 || (p[0] & 1) == 0
				|| control(h, 0x23, 3, 4, port, 0) != 0)
		{
			continue;
		}

		for(tries = 0; tries < 50; tries++)
		{
			delay(10);

			if (control(h, 0xA3, 0, 0, port, 4) != 4)
			{
				break;
			}

			status = p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16);

			if ((status & 0x100000UL) != 0)	/* reset done */
			{
				break;
			}
		}

		(void) control(h, 0x23, 1, 20, port, 0);
		(void) control(h, 0x23, 1, 16, port, 0);

		if ((status & 0x100000UL) == 0 || (status & 2) == 0)
		{
			continue;
		}

		delay(10);
		d.speed = (status & 0x200) ? LOW : (status & 0x400) ? HIGH : FULL;
		/* a slow device is reached through the translator of the hub */
		d.hub = d.speed == HIGH ? 0 : h->address;
		d.port = d.speed == HIGH ? 0 : (uint8_t) port;
		(void) enumerate(&d, port);
	}
}

/* ------------------------------------------- the controller of a halted system */

/* The interface of the boot keyboard in the n bytes of a configuration at
   DATA, -1 : none */
static int
boot_interface(unsigned n)
{
	const volatile uint8_t *p = (const volatile uint8_t *) DATA;
	unsigned at;

	for(at = 0; at + 9 <= n && p[at] >= 2; at += p[at])
	{
		if (p[at + 1] == 4 && p[at] >= 9 && p[at + 5] == 3 && p[at + 6] == 1
				&& p[at + 7] == 1)
		{
			return p[at + 2];
		}
	}

	return -1;
}

/* The bulk only mass storage in the n bytes of a configuration at DATA : its
   interface and endpoints in k.  0 : there is one. */
static int
storage_interface(struct disk_device *k, unsigned n)
{
	const volatile uint8_t *p = (const volatile uint8_t *) DATA;
	unsigned at;
	int inside = 0;

	k->in = k->out = 0;

	for(at = 0; at + 2 <= n && p[at] >= 2 && at + p[at] <= n; at += p[at])
	{
		if (p[at + 1] == 4 && p[at] >= 9)
		{
			if (inside && k->in != 0 && k->out != 0)
			{
				break;
			}

			inside = p[at + 5] == 8 && p[at + 6] == 6 && p[at + 7] == 0x50;
			k->interface = p[at + 2];
			k->in = k->out = 0;
		}
		else if (inside && p[at + 1] == 5 && p[at] >= 7 && (p[at + 3] & 3) == 2)
		{
			unsigned mps = (p[at + 4] | ((unsigned) p[at + 5] << 8)) & 0x7FF;

			if (mps == 0 || mps > 512 || (p[at + 2] & 0x0F) == 0)
			{
				continue;
			}

			if ((p[at + 2] & 0x80) != 0)
			{
				k->in = p[at + 2] & 0x0F;
				k->mps_in = (uint16_t) mps;
			}
			else
			{
				k->out = p[at + 2] & 0x0F;
				k->mps_out = (uint16_t) mps;
			}
		}
	}

	return (k->in != 0 && k->out != 0) ? 0 : -1;
}

/* d answers, its class is not a hub.  The keyboard, when none is known, is put
   in the boot protocol.  2 : a disk which the system has configured, in k. */
static int
take(const struct device *d, struct disk_device *k)
{
	const volatile uint8_t *p = (const volatile uint8_t *) DATA;
	unsigned total;
	int interface;

	if (control(d, 0x80, 6, 0x0200, 0, 9) != 9 || p[1] != 2)
	{
		return 0;
	}

	total = p[2] | ((unsigned) p[3] << 8);
	total = total > 256 ? 256 : total;

	if (total < 9 || control(d, 0x80, 6, 0x0200, 0, total) != (int) total)
	{
		return 0;
	}

	interface = boot_interface(total);

	if (interface >= 0 && !has_keyboard)
	{
		/* 1 : report, the one after a reset, when the device does not say */
		keyboard_protocol = 1;

		if (control(d, 0xA1, 3, 0, (uint16_t) interface, 1) == 1 && p[0] == 0)
		{
			keyboard_protocol = 0;
		}

		if (control(d, 0x21, 11, 0, (uint16_t) interface, 0) != 0)
		{
			return 0;
		}

		keyboard = *d;
		keyboard_interface = (uint8_t) interface;
		has_keyboard = 1;
		return 1;
	}

	if (storage_interface(k, total) != 0
			|| control(d, 0x80, 8, 0, 0, 1) != 1 || p[0] == 0)
	{
		return 0;
	}

	k->dev = *d;
	k->recovered = 0;
	return 2;
}

/* The device at the address of d, if any : its class and the size of its
   endpoint 0 in d, -1 : nothing answers */
static int
probe(struct device *d)
{
	const volatile uint8_t *p = (const volatile uint8_t *) DATA;

	d->mps0 = d->speed == HIGH ? 64 : 8;

	if (control(d, 0x80, 6, 0x0100, 0, 8) != 8 || p[1] != 1
			|| (p[7] != 8 && p[7] != 16 && p[7] != 32 && p[7] != 64))
	{
		return -1;
	}

	d->mps0 = p[7];
	return p[4];
}

/* The port of the hub h is suspended for a moment : a device which does not
   answer any more is behind it.  Returns a bit for each of the n devices. */
static unsigned
behind(const struct device *h, unsigned port, const struct device *const *d,
		unsigned n)
{
	unsigned found = 0;
	unsigned i;

	if (control(h, 0x23, 3, 2, (uint16_t) port, 0) != 0)	/* PORT_SUSPEND */
	{
		return 0;
	}

	delay(20);

	for(i = 0; i < n; i++)
	{
		struct device copy = *d[i];

		if (probe(&copy) < 0)
		{
			found |= 1U << i;
		}
	}

	(void) control(h, 0x23, 1, 2, (uint16_t) port, 0);		/* resume */
	delay(50);
	(void) control(h, 0x23, 1, 18, (uint16_t) port, 0);		/* its change */
	return found;
}

/* The number of ports of a hub, 8 at most */
static unsigned
hub_ports(const struct device *h)
{
	const volatile uint8_t *p = (const volatile uint8_t *) DATA;

	if (control(h, 0xA0, 6, 0x2900, 0, 9) < 7 || p[1] != 0x29)
	{
		return 0;
	}

	return p[2] > 8 ? 8 : p[2];
}

/* The status of a port : connected and enabled */
static int
port_status(const struct device *h, unsigned port, uint8_t *speed)
{
	const volatile uint8_t *p = (const volatile uint8_t *) DATA;

	if (control(h, 0xA3, 0, 0, (uint16_t) port, 4) != 4 || (p[0] & 3) != 3)
	{
		return -1;
	}

	*speed = (p[1] & 4) != 0 ? HIGH : (p[1] & 2) != 0 ? LOW : FULL;
	return 0;
}

/* The hub of the board among those found : the one which no port of another
   hides.  The disks are numbered by its ports. */
static unsigned
board_hub(const struct device *hubs, unsigned count)
{
	unsigned h;
	unsigned other;
	unsigned port;

	for(h = 0; count > 1 && h < count; h++)
	{
		const struct device *one = &hubs[h];
		int nested = 0;

		for(other = 0; other < count && !nested; other++)
		{
			unsigned ports = other != h ? hub_ports(&hubs[other]) : 0;

			for(port = 1; port <= ports && !nested; port++)
			{
				uint8_t speed;

				nested = port_status(&hubs[other], port, &speed) == 0
						&& behind(&hubs[other], port, &one, 1) != 0;
			}
		}

		if (!nested)
		{
			return h;
		}
	}

	return 0;
}

/* The addresses are those which the system gave : they are all tried, first
   at high speed (which finds the hubs), then behind the slow ports of the
   hubs.  A fast disk does not say its port : each port of the board hub is
   suspended in turn.  1 : a keyboard or a disk is found. */
static int
scan_bus(void)
{
	struct device hubs[4];
	struct disk_device fast[DISKS];
	struct disk_device k;
	struct device d;
	unsigned count = 0;
	unsigned nfast = 0;
	unsigned address;
	unsigned board;
	unsigned h;
	unsigned i;
	unsigned port;
	unsigned ports;
	int found = 0;

	for(address = 1; address <= 127; address++)
	{
		int class;

		d.address = (uint8_t) address;
		d.speed = HIGH;
		d.hub = d.port = 0;
		class = probe(&d);

		if (class == 9)
		{
			if (count < sizeof hubs / sizeof hubs[0])
			{
				hubs[count++] = d;
			}
		}
		else if (class >= 0 && take(&d, &k) == 2 && nfast < DISKS)
		{
			fast[nfast++] = k;
		}
	}

	board = board_hub(hubs, count);

	for(h = 0; h < count; h++)
	{
		ports = hub_ports(&hubs[h]);

		for(port = 1; port <= ports; port++)
		{
			uint8_t speed;

			if (port_status(&hubs[h], port, &speed) != 0 || speed == HIGH)
			{
				continue;
			}

			d.speed = speed;
			d.hub = hubs[h].address;
			d.port = (uint8_t) port;

			for(address = 1; address <= 127; address++)
			{
				int class;

				d.address = (uint8_t) address;
				class = probe(&d);

				if (class >= 0 && class != 9)
				{
					if (take(&d, &k) == 2 && h == board && port < DISKS)
					{
						disks[port] = k;
						found = 1;
					}

					break;				/* one device by port */
				}
			}
		}
	}

	if (count == 0 && nfast != 0)
	{
		disks[0] = fast[0];				/* on the root port */
		found = 1;
	}

	ports = (count != 0 && nfast != 0) ? hub_ports(&hubs[board]) : 0;

	for(port = 1; port <= ports && port < DISKS; port++)
	{
		const struct device *list[DISKS];
		uint8_t speed;
		unsigned hidden;

		if (port_status(&hubs[board], port, &speed) != 0 || speed != HIGH)
		{
			continue;
		}

		for(i = 0; i < nfast; i++)
		{
			list[i] = &fast[i].dev;
		}

		hidden = behind(&hubs[board], port, list, nfast);

		/* one only : else it is a second hub, not read */
		for(i = 0; i < nfast; i++)
		{
			if (hidden == 1U << i)
			{
				disks[port] = fast[i];
				found = 1;
			}
		}
	}

	return found || has_keyboard;
}

/* Give the controller back as it was */
static void
release(void)
{
	unsigned i;

	/* the disks which were read, ready for the recovery of the system */
	for(i = 0; i < DISKS; i++)
	{
		if (disks[i].in != 0 && disks[i].recovered)
		{
			(void) recover(&disks[i]);
		}

		disks[i].in = 0;
	}

	if (has_keyboard && keyboard_protocol != 0)
	{
		(void) control(&keyboard, 0x21, 11, keyboard_protocol,
				keyboard_interface, 0);
	}

	has_keyboard = 0;
	USB(USBCMD) = RUN;
	(void) await(0xE0040000UL + USBSTS, 0xC000, 0, 100);
	iommu_close(IOM_USB, IOM_STATIC, &saved.window);
	iommu_close(IOM_USB, IOM_DATA, &saved.data);
	/* the completions and errors of the console alone */
	USB(USBSTS) = USB(USBSTS) & ~saved.status & 0x03;
	USB(X_CTRL) = saved.ctrl;
	USB(CTRLDSSEGMENT) = saved.segment;
	USB(PERIODICBASE) = saved.periodic;
	USB(ASYNCADDR) = saved.async;
	USB(USBINTR) = saved.intr;
	USB(USBCMD) = saved.cmd & ~(HCRESET | IAAD);
	borrowed = 0;
	started = 0;
}

/* The port is enabled : the keyboard and the disks of a halted system, without
   any reset.  0 : something was found. */
static int
borrow(void)
{
	unsigned i;

	saved.cmd = USB(USBCMD);
	saved.intr = USB(USBINTR);
	USB(USBINTR) = 0;
	USB(USBCMD) = (saved.cmd & ~(ASE | PSE | IAAD | HCRESET)) | 1;

	if (await(0xE0040000UL + USBSTS, 0xD000, 0, 100) != 0)
	{
		USB(USBCMD) = saved.cmd & ~(HCRESET | IAAD);
		USB(USBINTR) = saved.intr;
		return -1;
	}

	/* read once the schedules are stopped : the controller moves them */
	saved.status = USB(USBSTS);
	saved.segment = USB(CTRLDSSEGMENT);
	saved.periodic = USB(PERIODICBASE);
	saved.async = USB(ASYNCADDR);
	saved.ctrl = USB(X_CTRL);

	memset((void *) FRAMES, 0, 0x2000);
	iommu_open(IOM_USB, IOM_STATIC, FRAMES, 0x2000,
			IOM_READ | IOM_WRITE, &saved.window);
	/* saved, and closed until a disk is read */
	iommu_open(IOM_USB, IOM_DATA, FRAMES, 0, IOM_WRITE, &saved.data);
	USB(CTRLDSSEGMENT) = 0;
	USB(X_CTRL) = 0x001;
	has_keyboard = 0;
	borrowed = 1;
	started = 1;
	memset(held, 0, sizeof(held));
	failures = 0;

	for(i = 0; i < DISKS; i++)
	{
		disks[i].in = 0;
	}

	if (!scan_bus())
	{
		release();
		return -1;
	}

	polled = now();
	return 0;
}

/* The controller, the root port and what is behind.  0 : running. */
int
usb_start(void)
{
	struct device root;
	unsigned i;

	if (started)
	{
		return 0;
	}

	if (absent || link_start() != 0 || USB(ID) != ID_63F60)
	{
		return -1;
	}

	/* a halted system : its controller is borrowed when the port is enabled ;
	   it is reset only when the system does not run it */
	if (console_halted())
	{
		if ((USB(PORTSC) & 4) != 0 && borrow() == 0)
		{
			return 0;
		}

		if ((USB(USBCMD) & 1) != 0)
		{
			return -1;
		}
	}

	USB(USBCMD) = HCRESET;

	for(i = 0; i < 100000 && (USB(USBCMD) & 2) != 0; i++)
	{
	}

	memset((void *) FRAMES, 0, 0x2000);
	iommu_open(IOM_USB, IOM_STATIC, FRAMES, 0x2000,
			IOM_READ | IOM_WRITE, 0);

	for(i = 0; i < 1024; i++)
	{
		*word(FRAMES + 4 * i) = 1;
	}

	for(i = 0; i < DISKS; i++)
	{
		disks[i].in = 0;
	}

	has_keyboard = 0;
	keyboard_ep = 0;
	addresses = 0;
	USB(CTRLDSSEGMENT) = 0;
	USB(PERIODICBASE) = FRAMES;
	USB(USBCMD) = RUN;
	USB(X_CTRL) = 0x001;		/* PHY and hub out of reset */
	started = 1;
	delay(100);

	if (await(0xE0040000UL + PORTSC, 1, 1, 500) != 0)
	{
		absent = 1;				/* nothing on the root port */
		usb_close();
		return -1;
	}

	USB(PORTSC) = 0x100;		/* reset of the port */
	delay(50);
	USB(PORTSC) = 0;

	if (await(0xE0040000UL + PORTSC, 4, 4, 100) != 0)	/* high speed */
	{
		usb_close();
		return -1;
	}

	delay(10);
	root.speed = HIGH;
	root.hub = root.port = 0;

	if (enumerate(&root, 0) == 9)
	{
		hub(&root);
	}

	if (keyboard_ep != 0)
	{
		keyboard_start();
	}

	return 0;
}
