#!/usr/bin/env python3
"""run_monitor.py [-v] : the ROM monitor (src/monitor.s) on the SIMH simulator m63f09.

  Copyright (C) 2026 Dr. BERTRAND Joël, Claude
"""
import os, re, select, subprocess, sys, tempfile, time, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SIM = os.environ.get('M63F09') or os.path.expanduser('~/cvs/gcc/github/simh/BIN/m63f09')
BIN = os.path.expanduser('~/cvs/gcc/build/bin')
MON = os.path.join(ROOT, 'build', 'monitor.elf')
verbose = '-v' in sys.argv
tmp_dir = tempfile.TemporaryDirectory()         # removed when the script ends
tmp = tmp_dir.name

svc = os.path.join(tmp, 'svc.elf')
for cmd in ([BIN + '/m6809-unknown-elf-as', '-m63f09', HERE + '/svc.s', '-o', tmp + '/svc.o'],
            [BIN + '/m6809-unknown-elf-ld', '-m', 'm6809soc', '-T', HERE + '/ram.ld', tmp + '/svc.o', '-o', svc]):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        sys.exit(r.stderr)


def run(keys, stop, extra='', after=''):
    ini = os.path.join(tmp, 's.ini')
    open(ini, 'w').write('load %s\n%sload %s\nreset\nexpect "%s"\nboot cpu\n%sshow time\nquit\n' % (svc, extra, MON, stop, after))
    t = time.time()
    # the keys only once the ACIA0 is set : what arrives before is lost, as on the board
    p = subprocess.Popen([SIM, ini], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    log = b''
    while keys and b'(2 s)' not in log:
        data = os.read(p.stdout.fileno(), 4096) if select.select([p.stdout], [], [], 90)[0] else b''
        if not data:
            break
        log += data
    try:
        log += p.communicate(keys.encode(), timeout=120)[0]
    except subprocess.TimeoutExpired:
        p.kill()
        log += p.communicate()[0]
    print('    session : %.1f s' % (time.time() - t), flush=True)
    out = log.decode('latin-1').replace('\r', '')
    if verbose:
        print(out)
    return out


bad = checks = 0


def check(name, ok, out=''):
    global bad, checks
    checks += 1
    bad += 0 if ok else 1
    print('%-36s %s' % (name, 'OK' if ok else 'FAIL\n' + out[-600:]))


# nothing on the line : after 2 s, no console, the LEDs, the prompt
out = run('', '63F09> ')
check('wait without a key', 'No SRM console' in out and '63F09 monitor, version 3' in out, out)
m = re.search(r'Time:\s*(\d+)', out)
print('    instructions until the prompt : %s' % (m.group(1) if m else '?'))

cmds = [
    'rb FFFEF000',
    'wb FFFC0100 31', 'wb FFFC0101 32', 'ww FFFC0102 3334', 'wl $FFFC0104 35363738', 'wb FFFC0108 39',
    'd FFFC0100 9', 'crc FFFC0100 9',
    'wq FFFC0200 0123456789ABCDEF', 'rq FFFC0200', 'rl FFFC0204', 'rw FFFC0206',
    'f FFFC0300 10 AA', 'c FFFC0300 FFFC0400 10', 'cmp FFFC0300 FFFC0400 10', 'wb FFFC0405 0', 'cmp FFFC0300 FFFC0400 10',
    'bac', 'g FFFC1000', 'Z',
    'wl FFFC2000 113D3139', 'g FFFC2000', 'rl FFFC2000', 'nimporte', 'rb', 'fin',
]
# the key of the 2 s wait, then the commands ; 'Z' is read by the program in RAM
keys = 'x' + ''.join(c + '\r' if c != 'Z' else c for c in cmds)
out = run(keys, 'unknown command: fin')
check('a key keeps the monitor', 'Monitor.' in out, out)
for name, want in [('LEDs : monitor, NOR absent', r'rb FFFEF000\nC2\n'),
                   ('dump', r'FFFC0100: 31 32 33 34 35 36 37 38 39  123456789\n'),
                   ('CRC-32', r'crc FFFC0100 9\n%08X\n' % zlib.crc32(b'123456789')),
                   ('access of 8 bytes', r'rq FFFC0200\n0123456789ABCDEF\n'),
                   ('access of 4 and 2 bytes', r'rl FFFC0204\n89ABCDEF\n.*rw FFFC0206\nCDEF\n'),
                   ('compare, same', r'cmp FFFC0300 FFFC0400 10\nidentical\n'),
                   ('compare, different', r'FFFC0305 AA FFFC0405 00\n'),
                   ('BAC', r'MHz: 01 01 [0-9A-F]{2} 03 64\n'),
                   ('services, hook, interrupt input', r'g FFFC1000\n3 services HZ'),
                   ('TRAP of a LDMD after S', r'vector 18 .*illegal instruction'),
                   ('prompt after the trap', r'rl FFFC2000\n113D3139\n'),
                   ('unknown command', r'unknown command: nimporte\n'),
                   ('missing argument', r'rb\nsyntax error or missing argument')]:
    check(name, re.search(want, out, re.S) is not None, out)
out = run('xg FFFC1200\rOK', ' mode31 OK')
check('console entry : LDMD, interrupts', ' mode31 OK' in out and 'unexpected' not in out, out)
out = run('xlink\rlink on\rfin\r', 'unknown command: fin')
check('link without companion', out.count('ready no, up no, enabled no') == 1 and 'no companion' in out, out)
out = run('xlink\rlink on\rlink\rlink off\rfin\r', 'unknown command: fin', extra='set comp enable\n')
got = re.findall(r'ready (\w+), up (\w+), enabled (\w+)', out)
check('link status, on, off', got == [('no', 'no', 'no'), ('yes', 'yes', 'yes'), ('yes', 'yes', 'yes'), ('no', 'no', 'no')], out)
cmds = ['link on', 'wl 00400000 1234ABCD', 'rl 00400000', 'rl E0078000', 'rl E0078038', 'wl E0078038 0', 'rl 00400000', 'link off',
        'link on', 'rl 00400000', 'fin']
out = run('x' + ''.join(c + '\r' for c in cmds), 'unknown command: fin', extra='set comp enable\n')
got = re.findall(r'rl (?:00400000|E00780\w\w)\n([0-9A-F]{8})', out)
check('alias : DDR4, registers, cut, back', got == ['1234ABCD', '63F71001', '00000001', 'FFFFFFFF', '1234ABCD'], out)
print('%d checks, %d failed' % (checks, bad))
sys.exit(1 if bad else 0)
