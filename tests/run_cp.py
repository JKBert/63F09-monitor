#!/usr/bin/env python3
"""run_cp.py [-v] : the cp commands of the monitor (the companion through its debug master 63F99), on the SIMH simulator.

  Copyright (C) 2026 Dr. BERTRAND Joël, Claude
"""
import os, re, select, subprocess, sys, tempfile, time, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SIM = os.environ.get('M63F09') or os.path.expanduser('~/cvs/gcc/github/simh/BIN/m63f09')
MON = os.path.join(ROOT, 'build', 'monitor.elf')
verbose = '-v' in sys.argv
tmp_dir = tempfile.TemporaryDirectory()         # removed when the script ends
tmp = tmp_dir.name
bad = checks = 0


def check(name, ok, out=b''):
    global bad, checks
    checks += 1
    bad += 0 if ok else 1
    print('%-44s %s' % (name, 'OK' if ok else 'FAIL\n' + repr(out[-700:])), flush=True)


class Board:
    def __init__(self, extra):
        ini = os.path.join(tmp, 's.ini')
        open(ini, 'w').write('%sload %s\nreset\nboot cpu\nquit\n' % (extra, MON))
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


def start(extra):
    b = Board(extra)
    b.expect(b'(2 s)')
    b.send(b'x')
    b.expect(b'63F09> ')
    return b


def has(name, line, want, b):
    out = b.cmd(line)
    check(name, re.search(want, out, re.S) is not None, out)
    return out


b = start('')
has('companion absent', 'cp info', rb'the companion does not answer\ncompanion link:', b)
has('companion absent, a read', 'cp rl 0', rb'the companion does not answer\n63F09> $', b)
b.close()

b = start('set comp enable\n')
has('info', 'cp info', rb'debug master version 0001, MAXLEN 0100, status 00000002\ncompanion link:.*ready no', b)
has('write 4 bytes', 'cp wl 1000 31323334', rb'^cp wl 1000 31323334\n63F09> $', b)
has('read 4 bytes', 'cp rl 1000', rb'\n31323334\n', b)
has('write 1, 2 bytes', 'cp wb 1004 35', rb'34 *35\n63F09> $|35\n63F09> $', b)
has('write 2 bytes', 'cp ww 1006 3738', rb'3738\n63F09> $', b)
has('read 8 bytes', 'cp rq 1000', rb'\n3132333435003738\n', b)
has('read 1 byte', 'cp rb 1007', rb'\n38\n', b)
has('write and read 8 bytes', 'cp wq 1008 0123456789ABCDEF', rb'EF\n63F09> $', b)
has('read them', 'cp rq 1008', rb'\n0123456789ABCDEF\n', b)
has('misaligned', 'cp rl 1002', rb'refused by the companion, status 03\n', b)
has('fill by 4', 'cp f 2000 40 A1B2C3D4', rb'D4\n63F09> $', b)
has('dump, 36-bit address', 'cp d 2000 14', rb'000002000: A1 B2 C3 D4 A1.*\n000002010: A1 B2 C3 D4 +', b)
has('dump of ASCII', 'cp d 1000 5', rb'000001000: 31 32 33 34 35  12345\n', b)
pat = bytes.fromhex('A1B2C3D4') * 16
has('CRC', 'cp crc 2000 40', rb'\n%08X\n' % zlib.crc32(pat), b)
has('memtest', 'cp memtest 3000 100', rb'\n00000000 words in error\n', b)
has('register of the companion', 'cp rl E00078000', rb'\n[0-9A-F]{8}\n', b)
has('link, in reset', 'cp link', rb'flags 00.*\nthe link is held in reset', b)
b.cmd('link on')
has('link, sound', 'cp link', rb'flags 3B, locked in the SoC 0F, locked in the companion 1F\nSoC to companion: all lanes locked\ncompanion to SoC: all lanes locked', b)
for fault, pat in (('A', rb'SoC to companion: failed lanes: A\ncompanion to SoC: unknown'),
                   ('OUT2', rb'SoC to companion: failed lanes: D_out2\n'),
                   ('IN3', rb'companion to SoC: failed lanes: D_in3\n')):
    f = start('set comp enable\nset comp fault=%s\n' % fault)
    f.cmd('link on')
    has('link, pair ' + fault, 'cp link', pat, f)
    f.close()
b.cmd('link off')
has('reset', 'cp reset 0', rb'^cp reset 0\n63F09> $', b)
has('usage', 'cp', rb'syntax error', b)
# S-records to the companion
data = bytes(range(200))
b.send(b'cp ls\r')
b.expect(b'(Ctrl-C stops)\r\n')
b.send(''.join(srec(3, 0x4000 + i, data[i:i + 32]) + '\r\n' for i in range(0, len(data), 32)).encode())
b.send(srec(7, 0x4000).encode())
out = b.expect(b'63F09> ')
check('S-records to the companion', b'000000C8 bytes, entry 00004000, bad records 00' in out, out)
has('CRC of the S-records', 'cp crc 4000 C8', rb'\n%08X\n' % zlib.crc32(data), b)
# XMODEM to the companion, both block sizes
blob = bytes((i * 7 + i // 256) & 255 for i in range(3 * 1024))
for name, addr, size in (('XMODEM-1K', 0x10000, 1024), ('XMODEM 128', 0x20000, 128)):
    d = blob if size == 1024 else blob[:640]
    b.send(b'cp rx %X\r' % addr)
    ok = xmodem(b, d, size=size)
    out = b.expect(b'63F09> ', 120)
    check(name + ' to the companion', ok and b'%08X bytes' % len(d) in out, out)
    has(name + ' : CRC', 'cp crc %X %X' % (addr, len(d)), rb'\n%08X\n' % zlib.crc32(d), b)
# the same memory seen from the SoC through the link and the alias
has('link on', 'link on', rb'enabled yes', b)
has('what cp wrote, read by the SoC', 'rl 1000', rb'\n31323334\n', b)
b.close()
print('%d checks, %d failed' % (checks, bad))
sys.exit(1 if bad else 0)
