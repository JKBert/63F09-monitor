#!/usr/bin/env python3
"""run_rtl_cp.py : the cp commands of the monitor on the RTL emulator soc63f09 ; a small 63F99 in Python answers on the ACIA1
(the FIFOs and RTS/CTS of the VHDL, at 1.5 Mbaud).  Long : about 10 minutes.

  Copyright (C) 2026 Dr. BERTRAND Joël, Claude
"""
import os, re, select, socket, struct, subprocess, sys, tempfile, time, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
EMU = os.environ.get('SOC63F09') or os.path.expanduser('~/cvs/gcc/github/63F09-emulator/build/soc63f09')
tmp_dir = tempfile.TemporaryDirectory()         # removed when the script ends
tmp = tmp_dir.name
verbose = '-v' in sys.argv
s0, s1 = tmp + '/a0.sock', tmp + '/a1.sock'
emu = subprocess.Popen([EMU, '--ncpus', '1', '--ticks', '0', '--ext', '0xF00000000:0x100000', '--elf', ROOT + '/build/monitor.elf',
                        '--acia', '1,baud=1500000,socket=' + s1, '--acia', '0,socket=' + s0 + ',wait'],
                       stdout=open(tmp + '/emu.log', 'w'), stderr=subprocess.STDOUT)


def connect(path):
    while not os.path.exists(path):
        if emu.poll() is not None:
            sys.exit(open(tmp + '/emu.log').read())
        time.sleep(0.1)
    s = socket.socket(socket.AF_UNIX)
    s.connect(path)
    return s


# in this order : the emulator waits for the peer of the ACIA0 before it creates the socket of the ACIA1
line = connect(s0)
cp = connect(s1)


def crc16(data):
    c = 0xFFFF
    for b in data:
        c ^= b << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021 if c & 0x8000 else c << 1) & 0xFFFF
    return c


mem, frame, seen = {}, b'', []


def serve(data):
    """the debug master : INFO, RD, WR, CRC."""
    global frame
    frame += data
    if verbose:
        print('ACIA1 -> %s  (%.0f s)' % (data.hex(), time.time() - t0), flush=True)
    while True:
        i = frame.find(b'\xa5')
        if i < 0:
            frame = b''
            return
        frame = frame[i:]
        if len(frame) < 4:
            return
        n = struct.unpack('>H', frame[2:4])[0]
        if len(frame) < 11 + n:
            return
        req, frame = frame[:11 + n], frame[11 + n:]
        op, addr, d = req[1] & 15, int.from_bytes(req[4:9], 'big'), req[9:9 + n]
        status, out = 0, b''
        if crc16(req[:9 + n]) != int.from_bytes(req[9 + n:], 'big'):
            status = 1
        elif op == 0:
            out = b'63CP' + struct.pack('>HHI', 1, 256, 0x3f)
        elif op == 1:
            out = bytes(mem.get(addr + k, 0) for k in range(struct.unpack('>H', d)[0]))
        elif op == 2:
            mem.update({addr + k: v for k, v in enumerate(d)})
        elif op == 4:
            out = struct.pack('>I', zlib.crc32(bytes(mem.get(addr + k, 0) for k in range(struct.unpack('>I', d)[0]))))
        else:
            status = 2
        seen.append((op, addr, n, status))
        r = bytes([0x5a, status]) + struct.pack('>H', len(out)) + out
        cp.sendall(r + struct.pack('>H', crc16(r)))
        if verbose:
            print('ACIA1 <- %s  (%.0f s)' % ((r + struct.pack('>H', crc16(r))).hex(), time.time() - t0), flush=True)


bad = checks = 0
t0 = time.time()


def until(what, limit=900):
    out, end = b'', time.time() + limit
    while not re.search(what, out) and time.time() < end:
        for s in select.select([line, cp], [], [], 1)[0]:
            data = s.recv(4096)
            if not data:
                return out.decode('latin-1').replace('\r', '')
            if s is cp:
                serve(data)
            else:
                out += data
                if verbose:
                    print('ACIA0 -> %r  (%.0f s)' % (data, time.time() - t0), flush=True)
    return out.decode('latin-1').replace('\r', '')


def check(name, ok, out=''):
    global bad, checks
    checks += 1
    bad += 0 if ok else 1
    print('%-36s %s  (%.0f s)' % (name, 'OK' if ok else 'FAIL\n' + repr(out[-600:]) + repr(seen[-4:]), time.time() - t0), flush=True)


def command(name, text, want):
    line.sendall(text.encode() + b'\r')
    out = until(rb'63F09> $')
    check(name, re.search(want, out, re.S) is not None, out)


try:
    until(rb'\(2 s\)')
    line.sendall(b'x')
    until(rb'63F09> $')
    command('info', 'cp info', r'debug master version 0001, MAXLEN 0100, status 0000003F\ncompanion link:')
    command('write 8 bytes', 'cp wq 1000 0123456789ABCDEF', r'63F09> $')
    command('read them', 'cp rq 1000', r'\n0123456789ABCDEF\n')
    # a response of 70 bytes, more than the FIFO of the ACIA1
    for k in range(64):
        mem[0x2000 + k] = k + 0x30
    command('dump of 64 bytes', 'cp d 2000 40', r'000002000: 30 31 .*000002030: 60 61 .* 6E 6F ')
    command('CRC', 'cp crc 2000 40', r'\n%08X\n' % zlib.crc32(bytes(range(0x30, 0x70))))
    command('refused', 'cp memtest 0 8', r'refused by the companion, status 02\n')
    check('frames of the reference', [(o, a, n, s) for o, a, n, s in seen[:3]] == [(0, 0, 0, 0), (2, 0x1000, 8, 0), (1, 0x1000, 2, 0)], '')
finally:
    emu.terminate()
    emu.wait()
print('%d checks, %d failed' % (checks, bad))
sys.exit(1 if bad else 0)
