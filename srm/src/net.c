/* net.c : boot from the network. IPv4 only : ARP, IP without fragments, UDP,
   DHCP, TFTP. A file of the server is read whole into the upper part of the
   DDR4, then it is a file like one of a disk.
   Copyright (C) 2026 Dr. BERTRAND Joël, Claude */
#include "net.h"

#define TX_FRAME        ((uint8_t *) (work_area() + WORK_NET + 0xE000))
#define RX_FRAME        ((uint8_t *) (work_area() + WORK_NET + 0xE800))

#define ETH_HEADER      14
#define IP_HEADER       20
#define UDP_HEADER      8
#define PAYLOAD         (TX_FRAME + ETH_HEADER + IP_HEADER + UDP_HEADER)

#define DHCP_CLIENT     68
#define DHCP_SERVER     67
#define DHCP_SIZE       300
#define TFTP_PORT       69
#define TFTP_BLOCK      1432
#define NAME_SIZE       128
#define FILES           20		/* the list, the kernel, 16 modules */
#define TRIES           6
#define WAIT            2		/* seconds before a packet is sent again */
/* a clock which stands still : polls taken for one second */
#define SPIN_SECOND     0x00100000UL
#define CACHE_MAX       0x10000000UL	/* 256 MiB */

static uint8_t own_mac[6];
static uint8_t server_mac[6];
static uint32_t own_ip;
static uint32_t mask;
static uint32_t gateway;
static uint32_t server_ip;
static uint32_t next_hop;
static char server_file[NAME_SIZE];
static uint16_t ident;

static struct
{
	char name[NAME_SIZE];
	uint32_t at;
	uint32_t size;
}
cache[FILES];

static unsigned cached;
static uint32_t cache_base;
static uint32_t cache_end;
static uint32_t cache_used;

static unsigned
get16(const uint8_t *p)
{
	return ((unsigned) p[0] << 8) | p[1];
}

static uint32_t
get32(const uint8_t *p)
{
	return ((uint32_t) get16(p) << 16) | get16(p + 2);
}

static void
put16(uint8_t *p, unsigned v)
{
	p[0] = (uint8_t) (v >> 8);
	p[1] = (uint8_t) v;
}

static void
put32(uint8_t *p, uint32_t v)
{
	put16(p, (unsigned) (v >> 16));
	put16(p + 2, (unsigned) v);
}

int
parse_ip(const char *s, uint32_t *ip)
{
	uint32_t v = 0;
	unsigned i;
	unsigned n;

	for(i = 0; i < 4; i++)
	{
		unsigned digits = 0;

		for(n = 0; *s >= '0' && *s <= '9' && digits < 3; digits++)
		{
			n = 10 * n + (unsigned) (*s++ - '0');
		}

		if (digits == 0 || n > 255 || *s != (i < 3 ? '.' : '\0'))
		{
			return -1;
		}

		v = (v << 8) | n;
		s += (i < 3);
	}

	*ip = v;
	return 0;
}

int
mask_valid(uint32_t mask)
{
	uint32_t host = ~mask;

	return mask != 0 && host >= 3 && (host & (host + 1)) == 0;
}

int
host_valid(uint32_t ip)
{
	unsigned first = (unsigned) (ip >> 24);

	return first != 0 && first != 127 && first < 224;
}

static void
print_ip(uint32_t ip)
{
	print("%u.%u.%u.%u", ip >> 24, (ip >> 16) & 0xFF, (ip >> 8) & 0xFF,
			ip & 0xFF);
}

/* ------------------------------------------------------------------ Ethernet,
   ARP, IP, UDP */
static uint16_t
checksum(const uint8_t *p, unsigned n, uint32_t sum)
{
	for(; n > 1; n -= 2, p += 2)
	{
		sum += get16(p);
	}

	if (n != 0)
	{
		sum += (uint32_t) p[0] << 8;
	}

	while((sum >> 16) != 0)
	{
		sum = (sum & 0xFFFF) + (sum >> 16);
	}

	return (uint16_t) ~sum;
}

static void
send_frame(const uint8_t *to, unsigned type, unsigned n)
{
	memcpy(TX_FRAME, to, 6);
	memcpy(TX_FRAME + 6, own_mac, 6);
	put16(TX_FRAME + 12, type);
	n += ETH_HEADER;

	if (n < 60)
	{
		memset(TX_FRAME + n, 0, 60 - n);
		n = 60;
	}

	(void) ether_send(TX_FRAME, n);
}

static void
arp_send(unsigned operation, const uint8_t *to_mac, uint32_t to_ip)
{
	static const uint8_t all[6] = { 255, 255, 255, 255, 255, 255 };
	uint8_t *a = TX_FRAME + ETH_HEADER;

	put16(a, 1);
	put16(a + 2, 0x0800);
	a[4] = 6;
	a[5] = 4;
	put16(a + 6, operation);
	memcpy(a + 8, own_mac, 6);
	put32(a + 14, own_ip);

	if (to_mac != 0)
	{
		memcpy(a + 18, to_mac, 6);
	}
	else
	{
		memset(a + 18, 0, 6);
	}

	put32(a + 24, to_ip);
	send_frame(to_mac != 0 ? to_mac : all, 0x0806, 28);
}

/* The next frame : ARP is answered here. A datagram for port : its data, its
   length, its sender ; else 0. -1 : the answer of next_hop came. */
static int
receive(unsigned port, const uint8_t **data, unsigned *from_port,
		uint32_t *from_ip)
{
	const uint8_t *f = RX_FRAME;
	const uint8_t *ip;
	const uint8_t *udp;
	unsigned n = ether_receive(RX_FRAME);
	unsigned total;
	unsigned length;

	if (n < 42)
	{
		return 0;
	}

	if (get16(f + 12) == 0x0806)
	{
		const uint8_t *a = f + ETH_HEADER;

		if (own_ip != 0 && get16(a + 6) == 1 && get32(a + 24) == own_ip)
		{
			uint8_t mac[6];

			memcpy(mac, a + 8, 6);
			arp_send(2, mac, get32(a + 14));
		}
		else if (get16(a + 6) == 2 && get32(a + 14) == next_hop)
		{
			memcpy(server_mac, a + 8, 6);
			return -1;
		}

		return 0;
	}

	ip = f + ETH_HEADER;
	udp = ip + IP_HEADER;

	/* IPv4 without options nor fragments, UDP */
	if (get16(f + 12) != 0x0800 || ip[0] != 0x45 || ip[9] != 17 ||
			(get16(ip + 6) & 0x3FFF) != 0 || checksum(ip, IP_HEADER, 0) != 0)
	{
		return 0;
	}

	total = get16(ip + 2);
	length = get16(udp + 4);

	/* total is checked from below first : total - IP_HEADER must not wrap */
	if (total > n - ETH_HEADER || total < IP_HEADER + UDP_HEADER ||
			length < UDP_HEADER || length > total - IP_HEADER ||
			get16(udp + 2) != port || (own_ip != 0 && get32(ip + 16) != own_ip))
	{
		return 0;
	}

	if (get16(udp + 6) != 0)
	{
		uint32_t sum = 17 + length;
		unsigned i;

		for(i = 12; i < IP_HEADER; i += 2)	/* the two addresses */
		{
			sum += get16(ip + i);
		}

		if (checksum(udp, length, sum) != 0)
		{
			return 0;
		}
	}

	*data = udp + UDP_HEADER;
	*from_port = get16(udp);
	*from_ip = get32(ip + 12);
	return (int) (length - UDP_HEADER);
}

/* n bytes at PAYLOAD */
static void
udp_send(const uint8_t *to_mac, uint32_t to_ip, unsigned from_port,
		unsigned to_port, unsigned n)
{
	uint8_t *ip = TX_FRAME + ETH_HEADER;
	uint8_t *udp = ip + IP_HEADER;
	uint32_t sum;
	unsigned i;
	unsigned length = n + UDP_HEADER;
	unsigned c;

	ip[0] = 0x45;
	ip[1] = 0;
	put16(ip + 2, IP_HEADER + length);
	put16(ip + 4, ident++);
	put16(ip + 6, 0x4000);
	ip[8] = 64;
	ip[9] = 17;
	put16(ip + 10, 0);
	put32(ip + 12, own_ip);
	put32(ip + 16, to_ip);
	put16(ip + 10, checksum(ip, IP_HEADER, 0));
	put16(udp, from_port);
	put16(udp + 2, to_port);
	put16(udp + 4, length);
	put16(udp + 6, 0);
	sum = 17 + length;

	for(i = 12; i < IP_HEADER; i += 2)
	{
		sum += get16(ip + i);
	}

	c = checksum(udp, length, sum);
	put16(udp + 6, c != 0 ? c : 0xFFFF);
	send_frame(to_mac, 0x0800, IP_HEADER + length);
}

/* ------------------------------------------------------------------ the
   time */
struct timer
{
	uint32_t spins;
	uint8_t last;
	unsigned seconds;
};

static void
timer_start(struct timer *t)
{
	t->spins = 0;
	t->last = rtc_seconds();
	t->seconds = 0;
}

/* 1 : WAIT seconds are gone */
static int
timer_late(struct timer *t)
{
	uint8_t now = rtc_seconds();

	if (now != t->last || ++t->spins >= SPIN_SECOND)
	{
		t->last = now;
		t->spins = 0;
		t->seconds++;
	}

	return t->seconds > WAIT;
}

/* ------------------------------------------------------------------ DHCP */
struct lease
{
	unsigned kind;				/* 2 offer, 5 acknowledge, 6 refused */
	uint32_t ip;
	uint32_t mask;
	uint32_t gateway;
	uint32_t server;
	uint32_t next;
	char file[NAME_SIZE];
};

static void
copy_name(char *to, const uint8_t *from, unsigned n)
{
	unsigned i;

	if (n > NAME_SIZE - 1)
	{
		n = NAME_SIZE - 1;
	}

	for(i = 0; i < n && from[i] != '\0'; i++)
	{
		to[i] = (from[i] < ' ' || from[i] == 127) ? '?' : (char) from[i];
	}

	to[i] = '\0';
}

static uint8_t *
option(uint8_t *o, unsigned code, const void *value, unsigned n)
{
	*o++ = (uint8_t) code;
	*o++ = (uint8_t) n;
	memcpy(o, value, n);
	return o + n;
}

static void
dhcp_send(uint32_t xid, unsigned kind, const struct lease *offer)
{
	static const uint8_t all[6] = { 255, 255, 255, 255, 255, 255 };
	static const uint8_t wanted[] = { 1, 3, 54, 66, 67 };
	uint8_t *p = PAYLOAD;
	uint8_t *o;
	uint8_t type = (uint8_t) kind;
	uint8_t id[4];

	memset(p, 0, DHCP_SIZE + 64);
	p[0] = 1;
	p[1] = 1;
	p[2] = 6;
	put32(p + 4, xid);
	put16(p + 10, 0x8000);		/* the answers to everybody : no address yet */
	memcpy(p + 28, own_mac, 6);
	put32(p + 236, 0x63825363UL);
	o = option(p + 240, 53, &type, 1);
	o = option(o, 60, "63F09", 5);
	o = option(o, 55, wanted, sizeof wanted);

	if (offer != 0)
	{
		put32(id, offer->ip);
		o = option(o, 50, id, 4);
		put32(id, offer->server);
		o = option(o, 54, id, 4);
	}

	*o++ = 255;
	udp_send(all, 0xFFFFFFFFUL, DHCP_CLIENT, DHCP_SERVER,
			(unsigned) (o - p) < DHCP_SIZE ? DHCP_SIZE : (unsigned) (o - p));
}

static int
dhcp_read(const uint8_t *p, unsigned n, uint32_t xid, struct lease *l)
{
	const uint8_t *o;
	const uint8_t *end = p + n;

	if (n < 241 || p[0] != 2 || get32(p + 4) != xid ||
			memcmp(p + 28, own_mac, 6) != 0 || get32(p + 236) != 0x63825363UL)
	{
		return -1;
	}

	memset(l, 0, sizeof *l);
	l->ip = get32(p + 16);
	l->next = get32(p + 20);
	copy_name(l->file, p + 108, NAME_SIZE);

	for(o = p + 240; o < end && *o != 255;)
	{
		unsigned code = *o++;
		unsigned size;

		if (code == 0)
		{
			continue;
		}

		if (o >= end)
		{
			break;
		}

		size = *o++;

		if (size > (unsigned) (end - o))
		{
			break;
		}

		if (code == 53 && size == 1)
		{
			l->kind = o[0];
		}
		else if (code == 1 && size == 4)
		{
			l->mask = get32(o);
		}
		else if (code == 3 && size >= 4)
		{
			l->gateway = get32(o);
		}
		else if (code == 54 && size == 4)
		{
			l->server = get32(o);
		}
		else if (code == 66 && size < 16)
		{
			char text[16];
			uint32_t ip;

			copy_name(text, o, size);

			if (parse_ip(text, &ip) == 0)
			{
				l->next = ip;
			}
		}
		else if (code == 67)
		{
			copy_name(l->file, o, size);
		}

		o += size;
	}

	return 0;
}

/* 1 : the host part is neither all zeros (the network) nor all ones (the
   broadcast) */
static int
on_host(uint32_t ip)
{
	return (ip & ~mask) != 0 && (ip & ~mask) != ~mask;
}

/* The addresses of the interface, typed or given by a server, before they are
   used ; 0 : the network may be opened */
static int
check_addresses(void)
{
	if (!mask_valid(mask))
	{
		print("no usable network mask: 255.255.255.0 is taken\n");
		mask = 0xFFFFFF00UL;
	}

	if (!host_valid(own_ip) || !on_host(own_ip))
	{
		print_ip(own_ip);
		print(": not the address of a host of this network\n");
		return -1;
	}

	if (gateway != 0 && (!host_valid(gateway) || !on_host(gateway) ||
			((gateway ^ own_ip) & mask) != 0 || gateway == own_ip))
	{
		print("gateway ");
		print_ip(gateway);
		print(" is not on this network: ignored\n");
		gateway = 0;
	}

	if (server_ip != 0 && (!host_valid(server_ip) || server_ip == own_ip))
	{
		print("server ");
		print_ip(server_ip);
		print(": not the address of another host\n");
		server_ip = 0;
	}

	return 0;
}

static int
dhcp(void)
{
	struct lease offer;
	struct lease l;
	struct timer t;
	uint32_t xid =
			0x63F09000UL ^ ((uint32_t) own_mac[4] << 8) ^ own_mac[5] ^
			((uint32_t) rtc_seconds() << 16), from;
	const uint8_t *data;
	unsigned tries;
	unsigned port;
	int state = 0;
	int n;

	own_ip = 0;
	next_hop = 0;

	for(tries = 0; tries < TRIES; tries++)
	{
		dhcp_send(xid, state == 0 ? 1 : 3, state == 0 ? 0 : &offer);
		timer_start(&t);

		while(!timer_late(&t))
		{
			if (interrupted())
			{
				return -1;
			}

			n = receive(DHCP_CLIENT, &data, &port, &from);

			if (n <= 0 || port != DHCP_SERVER ||
					dhcp_read(data, (unsigned) n, xid, &l) != 0)
			{
				continue;
			}

			if (state == 0 && l.kind == 2)
			{
				offer = l;
				state = 1;
				tries = 0;
				dhcp_send(xid, 3, &offer);
				timer_start(&t);
			}
			else if (state == 1 && l.kind == 5)
			{
				own_ip = l.ip;
				mask = l.mask;
				gateway = l.gateway;
				server_ip = l.next != 0 ? l.next : l.server;
				strcpy(server_file, l.file);
				return 0;
			}
			else if (state == 1 && l.kind == 6)
			{
				state = 0;
				break;
			}
		}
	}

	print("no answer of a DHCP server\n");
	return -1;
}

/* ------------------------------------------------------------------ the
   interface */
int
net_device(const char *name)
{
	return name[0] == 'e' && (name[1] == 'w' || name[1] == 'g') &&
			name[2] == 'a' && name[3] == '0' && name[4] == '\0';
}

const char *
net_server_file(void)
{
	return server_file;
}

void
net_close(void)
{
	ether_close();
}

/* the address of the server, or of the gateway when the server is on another
   network */
static int
resolve(void)
{
	struct timer t;
	const uint8_t *data;
	unsigned tries;
	unsigned port;
	uint32_t from;

	next_hop = (((server_ip ^ own_ip) & mask) != 0 &&
			gateway != 0) ? gateway : server_ip;

	for(tries = 0; tries < TRIES; tries++)
	{
		arp_send(1, 0, next_hop);
		timer_start(&t);

		while(!timer_late(&t))
		{
			if (interrupted())
			{
				return -1;
			}

			if (receive(0, &data, &port, &from) < 0)
			{
				return 0;
			}
		}
	}

	print("no answer of ");
	print_ip(next_hop);
	print("\n");
	return -1;
}

int
net_open(const char *device)
{
	unsigned unit = (device[1] == 'g');	/* 0 : ewa0, 1 : ega0 */
	int fixed = strcmp(get_variable("net_mode"), "static") == 0;
	const char *server = get_variable("net_server");
	uint32_t top;

	if (console_halted())
	{
		print("%s: a system is halted (continue, or restart)\n", device);
		return -1;
	}

	board_mac(unit, own_mac);

	if ((own_mac[0] | own_mac[1] | own_mac[2] | own_mac[3] | own_mac[4] |
					own_mac[5]) == 0)
	{
		print("%s: no MAC address (set %s)\n", device,
				unit == 0 ? "ethaddr_soc" : "ethaddr_cmp");
		return -1;
	}

	if (link_start() != 0)
	{
		print("no companion: no DDR4 for the files\n");
		return -1;
	}

	/* the files : under the buffers of the console, else above them */
	top = work_area();
	cache_end = top;

	if (memory_size() >= 16)	/* else : top is $200000, the size is unknown */
	{
		cache_base = top - (top / 2 < CACHE_MAX ? top / 2 : CACHE_MAX);
	}
	else
	{
		cache_base = top + WORK_SIZE;
		cache_end = cache_base + 0x00800000UL;
	}

	cache_used = 0;
	cached = 0;
	server_file[0] = '\0';
	server_ip = 0;

	if (ether_open(unit, own_mac) != 0)
	{
		return -1;
	}

	if (!fixed)
	{
		if (dhcp() != 0)
		{
			ether_close();
			return -1;
		}
	}
	else if (parse_ip(get_variable("net_addr"), &own_ip) != 0)
	{
		print("set net_addr\n");
		ether_close();
		return -1;
	}
	else
	{
		if (parse_ip(get_variable("net_mask"), &mask) != 0)
		{
			mask = 0;
		}

		if (parse_ip(get_variable("net_gateway"), &gateway) != 0)
		{
			gateway = 0;
		}
	}

	if (server[0] != '\0')		/* the choice made here wins */
	{
		(void) parse_ip(server, &server_ip);
	}

	if (check_addresses() != 0)
	{
		ether_close();
		return -1;
	}

	if (server_ip == 0)
	{
		print("no server (set net_server)\n");
		ether_close();
		return -1;
	}

	print("%s: address ", device);
	print_ip(own_ip);
	print(", server ");
	print_ip(server_ip);
	print("\n");

	if (resolve() != 0)
	{
		ether_close();
		return -1;
	}

	return 0;
}

/* ------------------------------------------------------------------ TFTP */
static unsigned
add_string(uint8_t *p, unsigned at, const char *s)
{
	strcpy((char *) p + at, s);
	return at + (unsigned) strlen(s) + 1;
}

static int
tftp_get(const char *name, uint32_t at, uint32_t max, uint32_t *size)
{
	struct timer t;
	const uint8_t *data;
	unsigned tries = 0, port, server_port = 0, length, block = 1, block_size =
			512, mine;
	uint32_t from;
	uint32_t total = 0;
	uint32_t mark = 0x100000UL;
	static uint8_t request[NAME_SIZE + 48];
	int n;

	mine = 0xC000u | (unsigned) ((ident * 77u + rtc_seconds()) & 0x3FFF);
	put16(request, 1);
	length = add_string(request, 2, name);
	length = add_string(request, length, "octet");
	length = add_string(request, length, "blksize");
	length = add_string(request, length, "1432");
	memcpy(PAYLOAD, request, length);
	udp_send(server_mac, server_ip, mine, TFTP_PORT, length);
	timer_start(&t);

	for(;;)
	{
		if (interrupted())
		{
			return -1;
		}

		if (timer_late(&t))
		{
			if (++tries == TRIES)
			{
				print("%s: the server does not answer\n", name);
				return -1;
			}

			/* the last packet again : the request, or the last acknowledge */
			if (server_port == 0)
			{
				memcpy(PAYLOAD, request, length);
				udp_send(server_mac, server_ip, mine, TFTP_PORT, length);
			}
			else
			{
				put16(PAYLOAD, 4);
				put16(PAYLOAD + 2, (block - 1) & 0xFFFF);
				udp_send(server_mac, server_ip, mine, server_port, 4);
			}

			timer_start(&t);
		}

		n = receive(mine, &data, &port, &from);

		if (n < 4 || from != server_ip || (server_port != 0 &&
						port != server_port))
		{
			continue;
		}

		if (get16(data) == 5)
		{
			char text[64];

			copy_name(text, data + 4,
					(unsigned) n - 4 <
					sizeof text ? (unsigned) n - 4 : sizeof text - 1);
			print("%s: %s\n", name, text);
			return -1;
		}

		if (get16(data) == 6 && server_port == 0)	/* OACK : the block size */
		{
			const char *o = (const char *) data + 2, *end =
					(const char *) data + n;

			while(o < end && end[-1] == '\0')
			{
				const char *value = o + strlen(o) + 1;
				unsigned v = 0;

				if (value >= end)
				{
					break;
				}

				if (strcmp(o, "blksize") == 0 && parse_dec(value, &v) == 0 &&
						v >= 8 && v <= TFTP_BLOCK)
				{
					block_size = v;
				}

				o = value + strlen(value) + 1;
			}

			server_port = port;
			put16(PAYLOAD, 4);
			put16(PAYLOAD + 2, 0);
			udp_send(server_mac, server_ip, mine, server_port, 4);
			tries = 0;
			timer_start(&t);
			continue;
		}

		if (get16(data) != 3)
		{
			continue;
		}

		server_port = port;

		/* the numbers wrap after 65535 */
		if (get16(data + 2) == (block & 0xFFFF))
		{
			unsigned got = (unsigned) n - 4;

			if (got > block_size || got > max - total)
			{
				print("%s: too long for the memory\n", name);
				put16(PAYLOAD, 5);
				put16(PAYLOAD + 2, 3);
				PAYLOAD[4] = 0;
				udp_send(server_mac, server_ip, mine, server_port, 5);
				return -1;
			}

			memcpy((void *) (at + total), data + 4, got);
			total += got;
			put16(PAYLOAD, 4);
			put16(PAYLOAD + 2, block & 0xFFFF);
			udp_send(server_mac, server_ip, mine, server_port, 4);
			block++;
			tries = 0;
			timer_start(&t);

			if (total >= mark)
			{
				print(".");
				mark += 0x100000UL;
			}

			if (got < block_size)
			{
				*size = total;
				return 0;
			}
		}
		/* our acknowledge was lost */
		else if (get16(data + 2) == ((block - 1) & 0xFFFF))
		{
			put16(PAYLOAD, 4);
			put16(PAYLOAD + 2, (block - 1) & 0xFFFF);
			udp_send(server_mac, server_ip, mine, server_port, 4);
		}
	}
}

int
net_find(const char *path, struct node *n)
{
	unsigned i;

	for(i = 0; i < cached && strcmp(cache[i].name, path) != 0; i++)
	{
	}

	if (i == cached)
	{
		uint32_t at = (cache_base + cache_used + 0xFFF) & ~0xFFFUL;
		uint32_t size = 0;

		if (cached == FILES || strlen(path) >= NAME_SIZE || at >= cache_end)
		{
			print("%s: no room for one more file\n", path);
			return -1;
		}

		if (tftp_get(path, at, cache_end - at, &size) != 0)
		{
			return -1;
		}

		print("%s: %u bytes\n", path, size);
		strcpy(cache[i].name, path);
		cache[i].at = at;
		cache[i].size = size;
		cache_used = at + size - cache_base;
		cached++;
	}

	n->id = i;
	n->size = cache[i].size;
	n->type = FS_FILE;
	return 0;
}

int
net_memory_free(uint32_t address, uint32_t size)
{
	return cached == 0 || address + size <= cache_base ||
			address >= cache_base + cache_used;
}

static int
tftp_read(const struct node *n, data_fn f, void *context)
{
	const uint8_t *p = (const uint8_t *) cache[(unsigned) n->id].at;
	uint32_t left = (uint32_t) n->size;

	while(left != 0)
	{
		unsigned part = left > 4096 ? 4096 : (unsigned) left;
		int r = f(p, part, context);

		if (r != 0)
		{
			return r;
		}

		p += part;
		left -= part;
	}

	return 0;
}

const struct filesystem tftp_fs = { "TFTP", 0, 0, 0, 0, tftp_read, 0 };

void
show_network(void)
{
	uint8_t m[6];
	unsigned i;

	for(i = 0; i < 2; i++)
	{
		board_mac(i, m);
		print("%s     %02x:%02x:%02x:%02x:%02x:%02x  %s\n",
				i == 0 ? "ewa0" : "ega0", m[0], m[1], m[2], m[3], m[4], m[5],
				i == 0 ? "Ethernet SoC" : "Ethernet Cmp");
	}
}
