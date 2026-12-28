#!/usr/bin/env python3
"""run_hwtable.py : the table of the hardware.  The list of the blocks against the VHDL of the SoC, when its sources are
there (SOC_RTL), then the checking code of the console (srm/src/hwtable.c), compiled for the host with ASan and UBSan and
given damaged and random tables ; a copy of it with a bound removed must be caught.

  Copyright (C) 2026 Dr. BERTRAND Joël, Claude
"""
import os, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, 'tools'))
sys.dont_write_bytecode = True
import mkhwtable

MAIN = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hwtable.h"

static unsigned long seed = 1;
static unsigned r(unsigned n) { seed = seed * 1103515245UL + 12345UL; return (unsigned) ((seed >> 16) % n); }
static int bad;
#define CHECK(x) do { if (!(x)) { printf("wrong at line %d\n", __LINE__); bad = 1; } } while (0)

static void put32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

static uint32_t crc(const uint8_t *t, size_t n)
{
	uint32_t c = 0xFFFFFFFFu;
	size_t i;
	int b;

	for (i = 0; i < n; i++)
	{
		c ^= i >= 16 && i < 20 ? 0 : t[i];
		for (b = 0; b < 8; b++)
			c = c >> 1 ^ (c & 1 ? 0xEDB88320u : 0);
	}
	return ~c;
}

/* a copy of exactly n bytes : a read past them is seen */
static size_t check_copy(const uint8_t *t, size_t n)
{
	uint8_t *c = malloc(n ? n : 1);
	size_t got;

	if (n)
		memcpy(c, t, n);
	got = hwt_check(c, n);
	free(c);
	return got;
}

static void build(const uint8_t *rom, size_t n)
{
	uint32_t slot[HWT_SLOTS];
	size_t room = r(6000);
	uint8_t *in = malloc(n ? n : 1);
	uint8_t *out = malloc(room ? room : 1);
	size_t got;
	int i;

	for (i = 0; i < HWT_SLOTS; i++)
		slot[i] = r(3) == 0 ? 0xFFFFFFFFu : r(3) == 0 ? 0 : 0x63F00001u + (r(256) << 12);
	memcpy(in, rom, n);
	got = hwt_build(in, n, slot, 0x63F50, r(3), out, room);
	CHECK(got <= room);
	if (got != 0)
		CHECK(check_copy(out, got) == got);
	free(in);
	free(out);
}

int main(int argc, char **argv)
{
	static uint8_t rom[8192], t[8192];
	uint32_t slot[HWT_SLOTS];
	uint8_t out[4200];
	FILE *f;
	size_t n, i, got;
	long k;

	(void) argc;
	f = fopen(argv[1], "rb");
	n = fread(rom, 1, sizeof rom, f);
	fclose(f);

	CHECK(check_copy(rom, n) == n);
	for (i = 0; i < n; i++)
		CHECK(check_copy(rom, i) == 0);		/* cut short */
	for (i = 0; i < n * 8; i++)
	{
		memcpy(t, rom, n);
		t[i / 8] ^= 1 << (i % 8);
		CHECK(check_copy(t, n) == 0);		/* one bit */
	}

	/* the slots : appended, in order, with their sources */
	for (i = 0; i < HWT_SLOTS; i++)
		slot[i] = 0xFFFFFFFFu;
	slot[1] = 0x63F45001u;
	slot[15] = 0x63F71001u;
	got = hwt_build(rom, n, slot, 0x63F50, 0, out, sizeof out);
	CHECK(got == n + 2 * HWT_ENTRY && check_copy(out, got) == got);
	CHECK(out[n + 4] == HWT_BUS_COMPANION && out[n + 5] == 1 && out[n + 11] == 0x0E && out[n + 14] == 0x80);
	CHECK(out[n + 20] == HWT_IRQ_COMPANION && out[n + 21] == 1);
	CHECK(out[n + HWT_ENTRY + 20] == HWT_IRQ_NONE);
	CHECK(out[HWT_HEADER + 5 * HWT_ENTRY + 7] == HWT_USED && out[HWT_HEADER + 6 * HWT_ENTRY + 7] == 0);
	CHECK(hwt_build(rom, n, slot, 0x63F50, 0, out, got - 1) == 0);

	/* headers which lie, their CRC right : only the bounds protect */
	for (k = 0; k < 200000; k++)
	{
		size_t len = r(4) == 0 ? r(64) : n;

		memcpy(t, rom, n);
		switch (r(5))
		{
		case 0: t[6] = r(2) ? 0 : r(256); t[7] = r(256); break;
		case 1: put32(t + 8, r(2) ? r(200) : 0xFFFFFFFFu / (1 + r(64))); break;
		case 2: put32(t + 12, r(2) ? r(10000) : 0xFFFFFF00u + r(256)); break;
		case 3: put32(t + 8, r(140)); put32(t + 12, 24 + (uint32_t) ((t[8] << 24 | t[9] << 16 | t[10] << 8 | t[11]) * 32u)); break;
		default:
			for (i = 0; i < 1 + r(8); i++)
				t[r((unsigned) n)] = r(256);
			break;
		}
		if (len >= 24)
		{
			uint32_t total = (uint32_t) t[12] << 24 | t[13] << 16 | t[14] << 8 | t[15];

			put32(t + 16, crc(t, total <= len ? total : len));
		}
		got = check_copy(t, len);
		CHECK(got <= len);
		if (k % 16 == 0)
			build(t, len);
	}
	return bad;
}
'''


def compile_and_run(directory, source, table):
    exe = os.path.join(directory, 'hwt')
    main = os.path.join(directory, 'main.c')
    open(main, 'w').write(MAIN)
    subprocess.run(['gcc', '-std=gnu11', '-g', '-O1', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', '-I' + os.path.join(ROOT, 'srm', 'src'), main, source, '-o', exe], check=True)
    return subprocess.run([exe, table], capture_output=True, text=True, errors='replace')


failures = 0
rtl = os.environ.get('SOC_RTL') or os.path.expanduser('~/vhdl/63F09/63F09.srcs/sources_1/imports/rtl')
if os.path.exists(os.path.join(rtl, '74F154.vhd')):
    failures += mkhwtable.check(rtl)
else:
    print('run_hwtable : no VHDL at %s, the list is not compared (SOC_RTL)' % rtl)

with tempfile.TemporaryDirectory() as d:
    table = os.path.join(d, 'table.bin')
    open(table, 'wb').write(mkhwtable.table())
    source = os.path.join(ROOT, 'srm', 'src', 'hwtable.c')
    got = compile_and_run(d, source, table)
    print('OK ' if got.returncode == 0 else 'NOT OK ', 'damaged and random tables', got.stdout[:2000], got.stderr[:2000])
    failures += got.returncode != 0
    text = open(source).read()
    bound = ' || total > max\n'
    assert text.count(bound) == 1
    planted = os.path.join(d, 'planted.c')
    open(planted, 'w').write(text.replace(bound, '\n'))
    caught = compile_and_run(d, planted, table).returncode != 0
    print('OK ' if caught else 'NOT OK ', 'a bound removed is caught')
    failures += not caught

sys.exit(1 if failures else 0)
