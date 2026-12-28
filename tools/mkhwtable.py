#!/usr/bin/env python3
"""mkhwtable.py OUT.s : the table of the blocks of the SoC, put in the ROM of the monitor (SPEC_HWTABLE.md).
mkhwtable.py --check RTLDIR : the same list against the decoder (74F154.vhd) and the interrupt lines (SoC.vhd).

This list is the only source of the table.

  Copyright (C) 2026 Dr. BERTRAND Joël, Claude
"""
import os, re, struct, sys, zlib

MAGIC, VERSION, HEADER, ENTRY = 0x48575431, 1, 24, 32
SYSCLK, PERCLK, ETHCLK = 24000000, 400000000, 50000000
NONE = None

# type, instance, address (low 32 bits, $F_xxxx_xxxx), size, EIRQ, clock, second window of registers, select of the decoder
SOC = [
    (0x63F21, 0, 0xFFFEF000, 2, 19, 0, 0, 'PIA0'),
    (0x63F21, 1, 0xFFFEF002, 2, 18, 0, 0, 'PIA1'),
    (0x63F21, 2, 0xFFFEF004, 2, 17, 0, 0, 'PIA2'),
    (0x63F21, 3, 0xFFFEF006, 2, 16, 0, 0, 'PIA3'),
    (0x63F21, 4, 0xFFFEF008, 2, 8, 0, 0, 'PIA4'),
    (0x63F50, 0, 0xFFFEE000, 4, 23, SYSCLK, 0xFFFEE008, 'ACIA0'),     # second : the 8 registers of the FIFO
    (0x63F50, 1, 0xFFFEE004, 4, 22, SYSCLK, 0xFFFEE010, 'ACIA1'),
    (0x63F40, 0, 0xFFFED000, 8, 21, SYSCLK, 0, 'PTM0'),
    (0x63F40, 1, 0xFFFED008, 8, 20, SYSCLK, 0, 'PTM1'),
    (0x63F52, 0, 0xFFFEC000, 4, 13, PERCLK, 0, 'SPI0'),
    (0x63F54, 0, 0xFFFEB000, 8, 12, PERCLK, 0, 'TWI0'),
    (0x63F81, 0, 0xFFFEA000, 64, 14, 0, 0, 'BAC0'),
    (0x63F46, 0, 0xFFFE9000, 5, NONE, SYSCLK, 0, 'WDG0'),
    (0x63F44, 0, 0xFFFE4000, 0x5000, 15, 0, 0, 'DMA0'),                # channels 3 to 0, then the control page
    (0x63F35, 0, 0xFFFE3000, 8, 11, SYSCLK, 0, 'I2S0'),
    (0x63F20, 0, 0xFFFE2000, 8, 10, SYSCLK, 0, 'PS20'),
    (0x63F42, 0, 0xFFFE1000, 0x1000, NONE, 0, 0, 'AMC0'),
    (0x63F62, 0, 0xFFFE0000, 64, 9, ETHCLK, 0, 'ETH0'),
]


def table():
    body = b''
    for kind, instance, address, size, eirq, clock, second, _ in SOC:
        body += struct.pack('>IBBHQIBBHII', (kind << 12) | 1, 0, instance, 0, 0xF00000000 | address, size,
                            0 if eirq is None else 1, 0 if eirq is None else eirq, 0, clock, second)
    total = HEADER + len(body)
    head = struct.pack('>IHHIIII', MAGIC, VERSION, ENTRY, len(SOC), total, 0, 0)
    crc = zlib.crc32(head + body)
    return head[:16] + struct.pack('>I', crc) + head[20:] + body


def write(name):
    t = table()
    with open(name, 'w') as f:
        f.write('; written by tools/mkhwtable.py : do not edit\n')
        f.write('        .section .rodata.hwtable,"a"\n        .global hwtable\nhwtable:\n')
        for i in range(0, len(t), 16):
            f.write('        .byte   %s\n' % ','.join('0x%02x' % b for b in t[i:i + 16]))
        f.write('; read by the console at $FFFFFFB8\n        .section .hwptr,"a"\n        .long   hwtable\n')


def decoded(rtl):
    """select -> set of the low 16 bits of $FFFFExxxx which the decoder gives it"""
    text = open(os.path.join(rtl, '74F154.vhd'), encoding='latin-1').read()
    text = text[text.index('case A(15 downto 12) is'):text.index('elsif A(35 downto 16) = x"FFFFD"')]
    got, page, offsets = {}, None, None
    for line in text.split('\n')[1:]:
        line = line.split('--')[0].strip()
        m = re.match(r'when x"([0-9A-F])" =>', line)
        if m:
            page, offsets = int(m.group(1), 16), None
            continue
        if page is None:
            continue
        if 'A(11 downto 6) = "000000"' in line:
            offsets = set(range(64))
        found = re.findall(r'x"([0-9A-F]{3})"', line)
        if found:
            offsets = (offsets or set()) if not line.startswith('when') else (offsets or set())
            offsets |= {int(x, 16) for x in found}
        m = re.search(r'cs\(MUX_(\w+)\) := \'1\'', line)
        if m:
            where = offsets if offsets else set(range(0x1000))
            got.setdefault(m.group(1), set()).update((page << 12) | o for o in where)
            offsets = None
    return got


def lines(rtl):
    """select -> EIRQ of the block which has it"""
    text = open(os.path.join(rtl, 'SoC.vhd'), encoding='latin-1').read()
    got, select = {}, None
    for line in text.split('\n'):
        line = line.split('--')[0]
        m = re.match(r'\s*(\w+)\s*:\s*\w+_63F\w+\s*$', line)     # the label of an instance
        if m:
            select = m.group(1)
        m = re.search(r'IRQ_n\s*=>\s*EIRQ_n\((\d+)\)', line)
        if m and select:
            got[select] = int(m.group(1))
            select = None
    for name, select in (('I2S', 'I2S0'), ('PS2', 'PS20'), ('ETH', 'ETH0'), ('SLEEP', 'BAC0')):
        m = re.search(r'EIRQ_n\((\d+)\)\s*<=\s*%s_IRQ_n' % name, text)
        if m:
            got[select] = int(m.group(1))
    return got


def check(rtl):
    where, irq, bad = decoded(rtl), lines(rtl), 0
    for kind, instance, address, size, eirq, clock, second, select in SOC:
        low = address & 0xFFFF
        if address >> 16 != 0xFFFE:
            print('%s : not in the page of the devices' % select)
            bad += 1
        wanted = set(range(low, low + size))
        if second:
            wanted |= set(range(second & 0xFFFF, (second & 0xFFFF) + 8))
        have = set(where.get(select, set()))
        if select == 'DMA0':
            wanted = {o & 0xF000 for o in wanted}
            have = {o & 0xF000 for o in have}
        if not wanted <= have:
            print('%s : the decoder does not give it $%04X..' % (select, min(wanted - have)))
            bad += 1
        if select != 'DMA0' and select != 'AMC0' and have - wanted:
            print('%s : the decoder gives it more, from $%04X' % (select, min(have - wanted)))
            bad += 1
        if irq.get(select) != eirq:
            print('%s : EIRQ %s here, %s in SoC.vhd' % (select, eirq, irq.get(select)))
            bad += 1
    for select in where:
        if select not in [s[7] for s in SOC]:
            print('%s : decoded, not in the table' % select)
            bad += 1
    print('mkhwtable : %d blocks, %d differences' % (len(SOC), bad))
    return 1 if bad else 0


if __name__ == '__main__':
    if len(sys.argv) == 3 and sys.argv[1] == '--check':
        sys.exit(check(sys.argv[2]))
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    write(sys.argv[1])
