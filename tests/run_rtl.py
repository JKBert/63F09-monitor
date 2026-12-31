#!/usr/bin/env python3
"""run_rtl.py : the ROM monitor on the RTL emulator soc63f09 (the VHDL of the SoC).  Long : about 20 minutes.

The emulator runs about 13000 instructions per second : the key that keeps the monitor is sent as soon as the wait
message is there (the 2 s without a key are tried on SIMH only).  The serial line is a socket.  No MRAM model on its
select line (the defaults), no companion.

  Copyright (C) 2026 Dr. BERTRAND Joël, Claude
"""
import os, re, select, socket, subprocess, sys, tempfile, time, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
BIN = os.environ.get('BIN') or os.path.expanduser('~/cvs/gcc/build/bin')
EMU = os.environ.get('SOC63F09') or os.path.expanduser('~/cvs/gcc/github/63F09-emulator/build/soc63f09')
tmp_dir = tempfile.TemporaryDirectory()         # removed when the script ends
tmp = tmp_dir.name
sock, nor = tmp + '/a0.sock', tmp + '/nor.bin'

# the test console in the first chip
with open(ROOT + '/build/testcon_a.img', 'rb') as f:
    img = f.read()
with open(nor, 'wb') as f:
    f.write(img + b'\xff' * (0x100000 - len(img)))

# the program of the sv_monitor check, in the internal RAM
for c in ([BIN + '/m6809-unknown-elf-as', '-m63f09', HERE + '/ret.s', '-o', tmp + '/ret.o'],
          [BIN + '/m6809-unknown-elf-ld', '-m', 'm6809soc', '-T', HERE + '/ram.ld', tmp + '/ret.o', '-o', tmp + '/ret.elf']):
    subprocess.run(c, check=True)

emu = subprocess.Popen([EMU, '--ncpus', '1', '--ticks', '0', '--ext', '0xF00000000:0x100000', '--nor', '0xF80000000:0x100000,file=' + nor,
                        '--elf', ROOT + '/build/monitor.elf', '--elf', tmp + '/ret.elf', '--acia', '0,socket=' + sock + ',wait'],
                       stdout=open(tmp + '/emu.log', 'w'), stderr=subprocess.STDOUT)
while not os.path.exists(sock):
    if emu.poll() is not None:
        sys.exit(open(tmp + '/emu.log').read())
    time.sleep(0.1)
line = socket.socket(socket.AF_UNIX)
line.connect(sock)

bad = checks = 0
t0 = time.time()


def until(what, limit=900):
    """The output up to the regular expression, or what came when the time is over."""
    out, end = b'', time.time() + limit
    while not re.search(what, out) and time.time() < end:
        if select.select([line], [], [], 1)[0]:
            data = line.recv(4096)
            if not data:
                break
            out += data
    return out.decode('latin-1').replace('\r', '')


def check(name, ok, out=''):
    global bad, checks
    checks += 1
    bad += 0 if ok else 1
    print('%-36s %s  (%.0f s)' % (name, 'OK' if ok else 'FAIL\n' + repr(out[-600:]), time.time() - t0), flush=True)


def command(name, text, want, prompt=rb'63F09> $'):
    line.sendall(text.encode() + b'\r')
    out = until(prompt)
    check(name, re.search(want, out, re.S) is not None, out)
    return out


try:
    out = until(rb'\(2 s\)')
    check('banner', '63F09 monitor, version 3' in out, out)
    line.sendall(b'x')
    out = until(rb'63F09> $')
    check('a key keeps the monitor', 'Monitor.' in out, out)
    command('settings, RTS/CTS', 'show', r'^show\nbaud 115200, flow rtscts \(default\)\nthis session: RTS/CTS\nMAC SoC       not set\nMAC companion not set\nvideo auto\nfont auto\n63F09> $')
    command('writes and dump', 'wl FFFC0100 31323334', r'63F09> $')
    command('byte', 'wb FFFC0104 35', r'63F09> $')
    command('dump', 'd FFFC0100 5', r'FFFC0100: 31 32 33 34 35 +12345\n')
    command('CRC-32', 'crc FFFC0100 5', r'%08X\n' % zlib.crc32(b'12345'))
    command('8 bytes', 'wq FFFC0200 0123456789ABCDEF', r'63F09> $')
    command('8 bytes read', 'rq FFFC0200', r'0123456789ABCDEF\n')
    command('fill, copy, compare', 'f FFFC0300 40 AA', r'63F09> $')
    command('copy', 'c FFFC0300 FFFC0400 40', r'63F09> $')
    command('compare', 'cmp FFFC0300 FFFC0400 40', r'identical\n')
    # 100 characters pasted at once : the receive FIFO, RTS and the ring of the monitor
    paste = ''.join('wb FFFC05%02X %02X\r' % (i, i + 1) for i in range(8))
    line.sendall(paste.encode())
    out = until(rb'wb FFFC0507 08\r\n63F09> $')
    check('lines pasted at once', out.count('63F09> ') == 8 and 'unknown' not in out and 'syntax' not in out, out)
    command('what was pasted', 'd FFFC0500 8', r'FFFC0500: 01 02 03 04 05 06 07 08 ')
    # one core : 00 00 00 from a SoC whose registers do not exist then, 01 01 10 since 63F81.vhd gives them (2 cores : 01 01 28)
    command('BAC', 'bac', r'MHz: (00 00 00|01 01 10) 03 64\n1 x 63F09 at 100 MHz, dedicated FPU\n')
    command('windows of the AMC', 'win', r'F8')
    command('NOR : CFI and consoles', 'nor info', r'A.*test console')
    command('NOR : check', 'nor check', r'A')
    command('link without companion', 'link', r'ready no, up no, enabled no')
    command('unknown command', 'nimporte', r'unknown command: nimporte\n')
    out = command('help, a long output', 'help', r'help.*boot.*reset')
    check('no character repeated after it', until(rb'.{1}', 20) == '', out)
    # sv_monitor and cont on the VHDL of the core : the program of tests/ret.s, loaded with the monitor
    command('refused on the stack of the monitor', 'g FFFC1000', r' refused ')
    command('a program calls the monitor', 'g FFFC1100', r'Monitor: console A waits \(cont\)\n63F09> $')
    command('a command in between', 'bac', r'1 x 63F09')
    command('cont : registers and vectors', 'cont', r' restored ')
    command('hand-over to the console', 'boot a', r'Booting console A\n.*Test console\n', rb'Test console[^$]*?\n(.*\n)+')
finally:
    emu.terminate()
    emu.wait()
print('%d checks, %d failed' % (checks, bad))
sys.exit(1 if bad else 0)
