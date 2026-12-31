#!/usr/bin/env python3
"""run_settings.py [-v] : the settings of the monitor and the parameters of the consoles in the MRAM, on SIMH.

  Copyright (C) 2026 Dr. BERTRAND Joël, Claude
"""
import os, select, signal, subprocess, sys, tempfile, time, zlib, struct

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SIM = os.environ.get('M63F09') or os.path.expanduser('~/cvs/gcc/github/simh/BIN/m63f09')
MON = os.path.join(ROOT, 'build', 'monitor.elf')
tmp_dir = tempfile.TemporaryDirectory()         # removed when the script ends
tmp = tmp_dir.name
MRAM = os.path.join(tmp, 'mram.bin')
bad = checks = 0


def check(name, ok, out=''):
    global bad, checks
    checks += 1
    bad += 0 if ok else 1
    print('%-44s %s' % (name, 'OK' if ok else 'FAIL\n' + out[-700:]), flush=True)


def session(commands):
    """starts the monitor, stays in it, sends the commands ; returns what each one printed."""
    ini = os.path.join(tmp, 's.ini')
    open(ini, 'w').write('set cpu extbase=F00000000\nset cpu extmem=1\nset spi mramfile=%s\nload %s\nreset\nboot cpu\nquit\n'
                         % (MRAM, MON))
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


def mram():
    return open(MRAM, 'rb').read()


pattern = bytes((i * 11 + 5) & 255 for i in range(0x3800))
blank = bytearray(b'\xff' * 0x8000)
blank[0x1000:0x4800] = pattern
open(MRAM, 'wb').write(blank)

o = session(['show', 'help', 'set baud 57600', 'set flow none', 'set baud 230400', 'show'])
check('blank MRAM : the defaults', 'baud 115200, flow rtscts (default)' in o[0], o[0])
check('help goes to its end', 'boot [A|B]' in o[1] and 'reset' in o[1], o[1])
check('set baud, set flow', 'baud 57600, flow none (MRAM)' in o[5] and 'saved' in o[2], o[5])
check('a rate that the divisor cannot give', 'set baud 9600' in o[4], o[4])
block = b'MON1' + struct.pack('>HBB', 25, 0, 0)
check('block in the MRAM', mram()[:12] == block + struct.pack('>I', zlib.crc32(block)), mram()[:12].hex())

o = session(['show', 'params copy a b', 'set flow rtscts'])
check('the settings are read at the start', 'baud 57600, flow none (MRAM)' in o[0] and 'no hardware flow' in o[0], o[0])
check('params copy a b', 'done' in o[1] and mram()[0x4800:] == pattern and mram()[0x1000:0x4800] == pattern, o[1])

o = session(['show', 'params erase a', 'params erase c'])
check('RTS/CTS in use', 'flow rtscts (MRAM)' in o[0] and 'this session: RTS/CTS' in o[0], o[0])
check('params erase a, B kept', mram()[0x1000:0x4800] == b'\xff' * 0x3800 and mram()[0x4800:] == pattern, o[1])
check('params : wrong zone', 'params erase a|b' in o[2], o[2])

data = bytearray(mram())
data[5] ^= 1
open(MRAM, 'wb').write(data)
o = session(['show'])
check('wrong CRC : the defaults', 'baud 115200, flow rtscts (default)' in o[0], o[0])
o = session(['show', 'set mac soc 02:11:22:33:44:55', 'set mac cp 02-aa-bb-cc-dd-EE', 'set mac cp 01:00:00:00:00:01',
             'set mac soc 02:11:22:33:44', 'set mac soc 02:11:22:33:44:5G', 'set mac x 02:11:22:33:44:55'])
check('MAC : not set', 'MAC SoC       not set' in o[0] and 'MAC companion not set' in o[0], o[0])
check('set mac soc', 'MAC SoC       02:11:22:33:44:55' in o[1], o[1])
check('set mac cp, the other kept', '02:11:22:33:44:55' in o[2] and 'MAC companion 02:AA:BB:CC:DD:EE' in o[2], o[2])
check('a group address is refused', 'not a group' in o[3], o[3])
check('wrong addresses refused', all('set mac soc|cp' in x for x in o[4:]), ''.join(o[4:]))
rec = b'MAC1' + bytes.fromhex('021122334455') + bytes.fromhex('02aabbccddee')
check('record in the MRAM', mram()[0x100:0x114] == rec + struct.pack('>I', zlib.crc32(rec)), mram()[0x100:0x114].hex())
o = session(['show'])
check('MAC kept', '02:11:22:33:44:55' in o[0] and '02:AA:BB:CC:DD:EE' in o[0], o[0])
print('%d checks, %d failed' % (checks, bad))
sys.exit(1 if bad else 0)
