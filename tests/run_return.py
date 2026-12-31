#!/usr/bin/env python3
"""run_return.py [-v] : a console calls the monitor (sv_monitor) and cont goes back to it, on SIMH ; what is kept, what is refused
while a console waits, and set font.

  Copyright (C) 2026 Dr. BERTRAND Joël, Claude
"""
import os, re, select, signal, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, 'tools'))
from mkconsole import make

SIM = os.environ.get('M63F09') or os.path.expanduser('~/cvs/gcc/github/simh/BIN/m63f09')
BIN = os.environ.get('BIN') or os.path.expanduser('~/cvs/gcc/build/bin')
MON = os.path.join(ROOT, 'build', 'monitor.elf')
verbose = '-v' in sys.argv
bad = checks = 0


def check(name, ok, more=''):
    global bad, checks
    checks += 1
    bad += 0 if ok else 1
    print('%-52s %s' % (name, 'OK' if ok else 'FAIL ' + more), flush=True)


class Board:
    def __init__(self, images, load=()):
        self.directory = tempfile.TemporaryDirectory()  # removed with the board
        self.tmp = self.directory.name
        nor = bytearray(b'\xff' * 0x100000)
        for off, img in images.items():
            nor[off:off + len(img)] = img
        open(os.path.join(self.tmp, 'nor.bin'), 'wb').write(nor)
        ini = os.path.join(self.tmp, 's.ini')
        open(ini, 'w').write('set cpu extbase=F00000000\nset cpu extmem=16\nset amc nor=F80000000:100000\nset amc norfile=%s\n'
                             'set comp enable\n%sload %s\nreset\nboot cpu\nquit\n'
                             % (os.path.join(self.tmp, 'nor.bin'), ''.join('load %s\n' % f for f in load), MON))
        self.p = subprocess.Popen([SIM, ini], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                  env=dict(os.environ, SDL_VIDEODRIVER='dummy'))
        self.log, self.seen = b'', 0

    def expect(self, what, timeout=200):
        """True when `what' arrives after what has already been matched."""
        end = time.time() + timeout
        while what not in self.log[self.seen:]:
            r, _, _ = select.select([self.p.stdout], [], [], max(0, end - time.time()))
            data = os.read(self.p.stdout.fileno(), 4096) if r else b''
            if not data:
                return False
            self.log += data
        self.seen = self.log.index(what, self.seen) + len(what)
        return True

    def cmd(self, text, what=b'63F09> ', timeout=60):
        start = self.seen
        self.send(text)
        ok = self.expect(what, timeout)
        return ok, self.log[start:self.seen]

    def send(self, data):
        self.p.stdin.write(data)
        self.p.stdin.flush()

    def stop(self):
        self.p.send_signal(signal.SIGINT)
        try:
            self.log += self.p.communicate(timeout=60)[0]
        except subprocess.TimeoutExpired:
            self.p.kill()
            self.log += self.p.communicate()[0]
        if verbose:
            print(self.log.decode('latin-1'))


image = open(os.path.join(ROOT, 'build', 'testcon_a.img'), 'rb').read()
code_b = open(os.path.join(ROOT, 'build', 'testcon_b.img'), 'rb').read()[64:]

# the test console : Ctrl-P, the monitor, cont
b = Board({0: image, 0x80000: make(code_b, b'newer', 5, 0x80080040)})
b.expect(b'(2 s)')
b.send(b'x')
b.expect(b'63F09> ')
ok, out = b.cmd(b'cont\r')
check('cont without console', ok and b'no console waits' in out, repr(out))
b.send(b'boot a\r')
check('console A starts', b.expect(b'are echoed.\r\n'), repr(b.log[-300:]))
ok, out = b.cmd(b'\x10')
check('Ctrl-P : the monitor', ok and b'Monitor: console A waits (cont)' in out, repr(out))
ok, out = b.cmd(b'bac\r')
check('a command of the monitor', ok and b'63F09 at' in out, repr(out))
ok, out = b.cmd(b'cont\r', b'Console again.\r\n')
check('cont', ok, repr(out))
b.send(b'abc')
check('the console goes on', b.expect(b'abc', 30), repr(b.log[-200:]))
ok, out = b.cmd(b'\x10')
check('Ctrl-P a second time', ok and b'waits (cont)' in out, repr(out))
ok, out = b.cmd(b'boot\r')
check('boot refused while a console waits', ok and b'a console waits' in out, repr(out))
for name, text in (('erase', b'nor erase 80000000 1\r'), ('program', b'nor prog 80000100 FFFC0000 1\r')):
    if name == 'erase':
        b.cmd(text, b'(y/n)? ')
        ok, out = b.cmd(b'y')
    else:
        ok, out = b.cmd(text)
    check('nor %s of its chip refused' % name, ok and b'holds the console that waits' in out, repr(out))
b.cmd(b'nor erase 80080000 1\r', b'(y/n)? ')
ok, out = b.cmd(b'y')
check('nor erase of the other chip', ok and b'holds' not in out and b'failed' not in out, repr(out))
ok, out = b.cmd(b'nor flash\r', b'(y/n)? ')
check('nor flash : the other chip, though it was newer', ok and b'console B' in out and b'console A' not in out, repr(out))
ok, out = b.cmd(b'n')
ok, out = b.cmd(b'cont\r', b'Console again.\r\n')
check('cont after these', ok, repr(out))
b.send(b'xyz')
check('the console still goes on', b.expect(b'xyz', 30), repr(b.log[-200:]))
b.stop()

# a program in RAM : registers and vectors
tmp_dir = tempfile.TemporaryDirectory()         # removed when the script ends
tmp = tmp_dir.name
elf = os.path.join(tmp, 'ret.elf')
for c in ([BIN + '/m6809-unknown-elf-as', '-m63f09', HERE + '/ret.s', '-o', tmp + '/ret.o'],
          [BIN + '/m6809-unknown-elf-ld', '-m', 'm6809soc', '-T', HERE + '/ram.ld', tmp + '/ret.o', '-o', elf]):
    subprocess.run(c, check=True)
b = Board({}, (elf,))
b.expect(b'(2 s)')
b.send(b'x')
b.expect(b'63F09> ')
ok, out = b.cmd(b'g FFFC1000\r')
check('refused on the stack of the monitor', ok and b' refused ' in out, repr(out))
ok, out = b.cmd(b'g FFFC1100\r')
check('a program calls the monitor', ok and b'waits (cont)' in out, repr(out))
ok, out = b.cmd(b'bac\r')
ok, out = b.cmd(b'cont\r', b'63F09> ')
check('registers and vectors after cont', ok and b' restored ' in out, repr(out))
b.stop()

# set font : kept in the MRAM
b = Board({0: image})
b.expect(b'(2 s)')
b.send(b'x')
b.expect(b'63F09> ')
ok, out = b.cmd(b'show\r')
check('font auto by default', ok and b'font auto' in out, repr(out))
ok, out = b.cmd(b'set font 2\r')
check('set font 2', ok and b'font 2' in out, repr(out))
ok, out = b.cmd(b'set font 3\r')
check('set font 3 refused', ok and b'set font 1|2|auto' in out, repr(out))
ok, out = b.cmd(b'show\r')
check('kept in the MRAM', ok and b'font 2' in out, repr(out))
b.stop()

print('%d checks, %d failed' % (checks, bad))
sys.exit(1 if bad else 0)
