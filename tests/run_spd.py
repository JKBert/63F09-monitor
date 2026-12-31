#!/usr/bin/env python3
"""run_spd.py [-v] : the command spd (size of the DDR4 from the SPD of the modules, TWI), on SIMH.

  Copyright (C) 2026 Dr. BERTRAND Joël, Claude
"""
import os, select, signal, subprocess, sys, tempfile, time, zlib, struct

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SIM = os.environ.get('M63F09') or os.path.expanduser('~/cvs/gcc/github/simh/BIN/m63f09')
MON = os.path.join(ROOT, 'build', 'monitor.elf')
tmp_dir = tempfile.TemporaryDirectory()         # removed when the script ends
tmp = tmp_dir.name
SPD = os.path.join(tmp, 'spd.bin')
bad = checks = 0


def check(name, ok, out=''):
    global bad, checks
    checks += 1
    bad += 0 if ok else 1
    print('%-44s %s' % (name, 'OK' if ok else 'FAIL\n' + out[-700:]), flush=True)


def session(commands, extra=''):
    """starts the monitor, stays in it, sends the commands ; returns what each one printed."""
    ini = os.path.join(tmp, 's.ini')
    open(ini, 'w').write('set cpu extbase=F00000000\nset cpu extmem=1\n%sload %s\nreset\nboot cpu\nquit\n'
                         % (extra, MON))
    p = subprocess.Popen([SIM, ini], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    log, pos = b'', 0

    def expect(what, timeout=90):
        nonlocal log, pos
        end = time.time() + timeout
        while log.find(what, pos) < 0:
            r, _, _ = select.select([p.stdout], [], [], max(0, end - time.time()))
            data = os.read(p.stdout.fileno(), 4096) if r else b''
            if not data:
                raise RuntimeError('waiting for %r, got %r' % (what, log[pos:][-600:]))
            log += data
        i = log.find(what, pos) + len(what)
        got, pos = log[pos:i], i
        return got.replace(b'\r', b'').decode('latin-1')

    out = []
    try:
        expect(b'(2 s)')
        p.stdin.write(b'x')
        p.stdin.flush()
        expect(b'63F09> ')
        for c in commands:
            p.stdin.write(c.encode() + b'\r')
            p.stdin.flush()
            out.append(expect(b'63F09> '))
    finally:
        p.send_signal(signal.SIGINT)
        try:
            p.communicate(timeout=30)
        except subprocess.TimeoutExpired:
            p.kill()
    if '-v' in sys.argv:
        print(''.join(out))
    return out


def spd(density, organisation, die=0, kind=0x0C):
    e = bytearray(b'\xff' * 256)
    e[0:16] = bytes(16)
    e[2], e[4], e[6], e[12], e[13] = kind, density, die, organisation, 0x03
    open(SPD, 'wb').write(e)
    return 'set twi eeprom=50\nset twi eepromfile=%s\n' % SPD


o = session(['spd', 'help'])
check('no module', 'no SPD EEPROM' in o[0], o[0])
check('help', 'spd                 DDR4 modules' in o[1], o[1])
for name, args, want in [('8 Gb x8, 1 rank : 8 GB', (5, 0x01), 8), ('16 Gb x16, 2 ranks : 16 GB', (6, 0x0A), 16),
                         ('4 Gb x8, 1 rank : 4 GB', (4, 0x01), 4), ('16 Gb x4, 2 ranks : 64 GB', (6, 0x08), 64),
                         ('12 Gb x8, 1 rank : 12 GB', (8, 0x01), 12), ('3DS of 4, 8 Gb x4 : 64 GB', (5, 0x00, 0xB2), 64)]:
    o = session(['spd', 'spd'], spd(*args))
    check(name, all('SPD $50: %d GB\nDDR4 %d GB\n' % (want, want) in x for x in o), o[0] + o[1])
o = session(['spd'], spd(5, 0x01, kind=0x0B))
check('a DDR3 module', 'not a DDR4 SPD' in o[0], o[0])
print('%d checks, %d failed' % (checks, bad))
sys.exit(1 if bad else 0)
