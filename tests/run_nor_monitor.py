#!/usr/bin/env python3
"""run_nor_monitor.py [-v] : NOR, XMODEM, S-records and flashing of the monitor, on the SIMH simulator m63f09.

  Copyright (C) 2026 Dr. BERTRAND Joël, Claude

The monitor is driven as a terminal would : the next characters are sent only when it has asked for them (XMODEM : after 'C' or ACK).
"""
import os, select, subprocess, sys, tempfile, time, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, 'tools'))
from mkconsole import make

SIM = os.environ.get('M63F09') or os.path.expanduser('~/cvs/gcc/github/simh/BIN/m63f09')
MON = os.path.join(ROOT, 'build', 'monitor.elf')
verbose = '-v' in sys.argv
tmp_dir = tempfile.TemporaryDirectory()         # removed when the script ends
tmp = tmp_dir.name
NOR = os.path.join(tmp, 'nor.bin')
bad = checks = 0


def check(name, ok, out=b''):
    global bad, checks
    checks += 1
    bad += 0 if ok else 1
    print('%-44s %s' % (name, 'OK' if ok else 'FAIL\n' + out[-700:].decode('latin-1')), flush=True)


class Board:
    def __init__(self):
        ini = os.path.join(tmp, 's.ini')
        open(ini, 'w').write('set cpu extbase=F00000000\nset cpu extmem=16\nset amc nor=F80000000:100000\nset amc norfile=%s\n'
                             'load %s\nreset\nboot cpu\nquit\n' % (NOR, MON))
        self.p = subprocess.Popen([SIM, ini], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.log = b''
        self.pos = 0

    def expect(self, what, timeout=60):
        end = time.time() + timeout
        while True:
            i = self.log.find(what, self.pos)
            if i >= 0:
                got = self.log[self.pos:i + len(what)]
                self.pos = i + len(what)
                return got
            r, _, _ = select.select([self.p.stdout], [], [], max(0, end - time.time()))
            data = os.read(self.p.stdout.fileno(), 4096) if r else b''
            if not data:
                raise RuntimeError('waiting for %r, got %r' % (what, self.log[self.pos:][-600:]))
            if verbose:
                sys.stdout.write(data.decode('latin-1'))
            self.log += data

    def send(self, data):
        self.p.stdin.write(data)
        self.p.stdin.flush()

    def cmd(self, line, until=b'63F09> '):
        self.send(line.encode() + b'\r')
        return self.expect(until).replace(b'\r', b'')

    def close(self):
        self.p.kill()
        self.p.wait()


def crc16(data):
    c = 0
    for b in data:
        c ^= b << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021 if c & 0x8000 else c << 1) & 0xFFFF
    return c


def xmodem(board, data, size=1024, spoil=None):
    """sends data ; returns True when the end was acknowledged.  spoil : the block sent once with a wrong CRC."""
    board.expect(b'C')
    n = 1
    for off in range(0, len(data), size):
        block = data[off:off + size].ljust(size, b'\x1a')
        frame = bytes([2 if size == 1024 else 1, n & 255, 255 - (n & 255)]) + block
        for attempt in range(3):
            c = crc16(block) ^ (1 if spoil == n and attempt == 0 else 0)
            board.send(frame + c.to_bytes(2, 'big'))
            board.p.stdout.flush()
            a = wait_byte(board, b'\x06\x15\x18')
            if a == 0x06:
                break
            if a == 0x18:
                return False
        else:
            return False
        n += 1
    board.send(b'\x04')
    return wait_byte(board, b'\x06\x18') == 0x06


def wait_byte(board, set_):
    end = time.time() + 120
    while True:
        for i in range(board.pos, len(board.log)):
            if board.log[i] in set_:
                board.pos = i + 1
                return board.log[i]
        r, _, _ = select.select([board.p.stdout], [], [], max(0, end - time.time()))
        data = os.read(board.p.stdout.fileno(), 4096) if r else b''
        if not data:
            raise RuntimeError('no answer to a block')
        board.log += data


def srec(typ, addr, data=b''):
    alen = {1: 2, 2: 3, 3: 4, 7: 4}[typ]
    body = bytes([alen + len(data) + 1]) + addr.to_bytes(alen, 'big') + data
    return 'S%d%s%02X' % (typ, body.hex().upper(), 255 - (sum(body) & 255))


def flash(board, image, label, address=0, **kw):
    board.send(b'nor flash\r')
    board.expect(b'(y/n)? ')
    board.send(b'y')
    board.expect(b'XMODEM (1K or 128)\r\n')
    ok = xmodem(board, make(image, label, 0, address), **kw)
    return ok, board.expect(b'63F09> ', 120).replace(b'\r', b'')


def slot(i):
    return open(NOR, 'rb').read()[i * 0x80000:(i + 1) * 0x80000]


img_a = bytes((i * 7 + 3) & 255 for i in range(150000))        # two sectors of the model
img_b = bytes((i * 13 + 1) & 255 for i in range(3000))
b = Board()
try:
    b.expect(b'(2 s)...\r\n')
    b.send(b'x')
    out = b.expect(b'63F09> ')
    check('start with a NOR', b'Monitor.' in out and b'no NOR' not in out, out)
    out = b.cmd('rb FFFEF000')
    check('LEDs : in the monitor, no error', b'\n80\n' in out, out)
    out = b.cmd('win')
    check('window 0 of the AMC', b'00: F80000 FFFF00 83' in out, out)
    out = b.cmd('nor info')
    check('nor info, blank', b'01 7E size 2^14 sector 00020000' in out and b'console A: none' in out and b'No SRM console' in out, out)

    # S-records
    b.send(b'ls\r')
    b.expect(b'(Ctrl-C stops)\r\n')
    data = bytes(range(40))
    b.send(('\r\n'.join([srec(3, 0xFFFC1000, data[:20]), srec(3, 0xFFFC1014, data[20:]), 'S30600000000FF00',
                         srec(7, 0xFFFC1004)])).encode())
    out = b.expect(b'63F09> ').replace(b'\r', b'')
    check('S-records', b'00000028 bytes, entry FFFC1004, bad records 01' in out, out)
    out = b.cmd('crc FFFC1000 28')
    check('S-records in memory', b'%08X' % zlib.crc32(data) in out, out)

    # XMODEM into the RAM
    for size in (128, 1024):
        data = bytes((i * 5 + size) & 255 for i in range(3 * size))
        b.send(b'rx FFFC2000\r')
        b.expect(b'XMODEM (1K or 128)\r\n')
        ok = xmodem(b, data, size, spoil=2)
        out = b.expect(b'63F09> ').replace(b'\r', b'')
        check('XMODEM %d, one bad block' % size, ok and b'%08X bytes' % len(data) in out, out)
        out = b.cmd('crc FFFC2000 %X' % len(data))
        check('XMODEM %d in memory' % size, b'%08X' % zlib.crc32(data) in out, out)

    # flashing
    ok, out = flash(b, img_a, b'first')
    check('flash console A', ok and b'console written and verified' in out and b'console A: valid, generation 00000001 first' in out, out)
    check('content of A', slot(0)[64:64 + len(img_a)] == img_a and slot(0)[:64] == make(img_a, b'first', 1)[:64])
    ok, out = flash(b, b'\x12' * 100, b'wrong chip', 0x80000040, size=128)      # the inactive console is B
    check('flash : image of the other NOR refused', not ok and b'linked for the other NOR' in out, out)
    ok, out = flash(b, img_b, b'second', size=128)
    check('flash : the inactive console (B)', ok and b'console B: valid, generation 00000002 second' in out and b'boots: console B' in out, out)
    check('A untouched', slot(0)[:64 + len(img_a)] == make(img_a, b'first', 1))
    check('content of B', slot(1)[:64 + len(img_b)] == make(img_b, b'second', 2))
    # a file that is not a console : A (inactive) has lost its header, B still boots
    b.send(b'nor flash\r')
    b.expect(b'(y/n)? ')
    b.send(b'y')
    b.expect(b'XMODEM (1K or 128)\r\n')
    ok = xmodem(b, b'x' * 1024)
    out = b.expect(b'63F09> ').replace(b'\r', b'')
    check('flash : not a console file', not ok and b'not a console file' in out, out)
    out = b.cmd('nor check')
    check('after it : B boots', b'console A: none' in out and b'boots: console B' in out, out)
    out = b.cmd('rb FFFEF000')
    check('LEDs : flashing error', b'\nC6\n' in out, out)

    # nor prog and erase
    b.cmd('f FFFC3000 10 5A')
    out = b.cmd('nor prog 800A0000 FFFC3000 10')
    out = b.cmd('d 800A0000 10')
    check('nor prog', b'5A 5A 5A 5A' in out, out)
    b.send(b'nor erase 800A0000 10\r')
    b.expect(b'(y/n)? ')
    b.send(b'y')
    b.expect(b'63F09> ')
    out = b.cmd('d 800A0000 10')
    check('nor erase', b'FF FF FF FF' in out and b'5A' not in out, out)
    check('erase : B untouched', slot(1)[:64 + len(img_b)] == make(img_b, b'second', 2))
finally:
    b.close()

# restart : the console boots after the wait
b = Board()
try:
    out = b.expect(b'Booting console ') + b.expect(b'\n')
    check('start : console B chosen', b'Booting console B' in out, out)
finally:
    b.close()
print('%d checks, %d failed' % (checks, bad))
sys.exit(1 if bad else 0)
