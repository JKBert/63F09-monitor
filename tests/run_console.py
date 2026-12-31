#!/usr/bin/env python3
"""run_console.py [-v] [--keep file.png] : the hand-over of the monitor to the test console and its banner, on SIMH.

  Copyright (C) 2026 Dr. BERTRAND Joël, Claude
"""
import os, re, select, shutil, signal, struct, subprocess, sys, tempfile, time, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, 'tools'))
from mkconsole import make

SIM = os.environ.get('M63F09') or os.path.expanduser('~/cvs/gcc/github/simh/BIN/m63f09')
MON = os.path.join(ROOT, 'build', 'monitor.elf')
verbose = '-v' in sys.argv
bad = checks = 0


def check(name, ok, more=''):
    global bad, checks
    checks += 1
    bad += 0 if ok else 1
    print('%-44s %s' % (name, 'OK' if ok else 'FAIL ' + more), flush=True)


def pixels(path):
    """width, height and a function giving the (r, g, b) of a pixel, from a PNG."""
    d = open(path, 'rb').read()
    p, data, head = 8, b'', None
    while p < len(d):
        n, t = struct.unpack('>I4s', d[p:p + 8])
        if t == b'IHDR':
            head = struct.unpack('>IIBBBBB', d[p + 8:p + 21])
        if t == b'IDAT':
            data += d[p + 8:p + 8 + n]
        p += 12 + n
    w, h, depth, kind = head[:4]
    bpp = {2: 3, 6: 4}[kind]
    raw, out, prev = zlib.decompress(data), [], bytes(w * bpp)
    for y in range(h):
        f = raw[y * (w * bpp + 1)]
        line = bytearray(raw[y * (w * bpp + 1) + 1:(y + 1) * (w * bpp + 1)])
        for i in range(len(line)):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
            else:
                line[i] = (line[i] + (0, a, b, (a + b) // 2)[f]) & 255
        prev = line
        out.append(bytes(line))
    return w, h, lambda x, y: tuple(out[y][x * bpp:x * bpp + 3])


directories = []        # of the runs : the screenshots are read after them


def run(images, typed, keys=b'hello', screen=''):
    """images : {offset in the NOR: file of a console} ; typed : sent when the monitor starts.  Returns output, screenshot."""
    directories.append(tempfile.TemporaryDirectory())    # removed when the script ends
    tmp = directories[-1].name
    nor = bytearray(b'\xff' * 0x100000)
    for off, img in images.items():
        nor[off:off + len(img)] = img
    open(os.path.join(tmp, 'nor.bin'), 'wb').write(nor)
    shot = os.path.join(tmp, 'shot')
    ini = os.path.join(tmp, 's.ini')
    open(ini, 'w').write('set cpu extbase=F00000000\nset cpu extmem=16\nset amc nor=F80000000:100000\nset amc norfile=%s\n'
                         'set comp enable\n%sload %s\nreset\nboot cpu\nscreenshot %s\nquit\n'
                         % (os.path.join(tmp, 'nor.bin'), screen, MON, shot))
    p = subprocess.Popen([SIM, ini], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         env=dict(os.environ, SDL_VIDEODRIVER='dummy'))
    log = b''

    def expect(what, timeout=200):
        nonlocal log
        end = time.time() + timeout
        while what not in log:
            r, _, _ = select.select([p.stdout], [], [], max(0, end - time.time()))
            data = os.read(p.stdout.fileno(), 4096) if r else b''
            if not data:
                return False
            log += data
        return True

    def send(data):
        p.stdin.write(data)
        p.stdin.flush()

    if typed:
        expect(b'(2 s)')
        send(b'x')
        expect(b'63F09> ')
        send(typed)
    if expect(b'are echoed.\r\n') and keys:
        send(keys)
        expect(keys, 30)
    time.sleep(3)                                       # the SDL window is refreshed from time to time only
    p.send_signal(signal.SIGINT)                        # stops the simulation, the script goes on
    try:
        log += p.communicate(timeout=60)[0]
    except subprocess.TimeoutExpired:
        p.kill()
        log += p.communicate()[0]
    if verbose:
        print(log.decode('latin-1'), tmp)
    shots = [os.path.join(tmp, f) for f in os.listdir(tmp) if f.startswith('shot')]
    return log, shots[0] if shots else None


image = open(os.path.join(ROOT, 'build', 'testcon_a.img'), 'rb').read()
code_b = open(os.path.join(ROOT, 'build', 'testcon_b.img'), 'rb').read()[64:]
newer = make(code_b, b'newer', 2, 0x80080040)

log, shot = run({0: image}, None)
check('automatic boot of console A', b'Booting console A' in log and b'are echoed.' in log, repr(log[-400:]))
check('the console echoes', log.endswith(b'hello') or b'hello' in log, repr(log[-200:]))
if not shot:
    check('banner', False, 'no screenshot')
else:
    if '--keep' in sys.argv:
        shutil.copy(shot, sys.argv[sys.argv.index('--keep') + 1])
    w, h, px = pixels(shot)
    white, blue = (255, 255, 255), (0x10, 0x20, 0x60)
    check('picture 1920 x 1080', (w, h) == (1920, 1080), '%d x %d' % (w, h))
    check('background and band', px(5, 5) == white and px(5, 70) == blue and px(1900, 200) == blue and px(5, 210) == white)

    # the first character of the banner against the font
    font = open(os.path.join(ROOT, 'srm', 'src', 'gallant.h')).read()
    font = font[font.index('gallant['):]
    words = [int(v, 16) for v in re.findall(r'0x([0-9A-F]{4})', font)]
    glyph = words[(ord('6') - 32) * 22:(ord('6') - 31) * 22]
    wrong = sum(px(96 + x, 112 + y) != (white if glyph[y] & (0x8000 >> x) else blue) for y in range(22) for x in range(12))
    check('first character of the banner, size 1', not wrong, '%d pixels differ' % wrong)

log, shot = run({0: image}, None, screen='set gfx monitor=1920x1080/13\n')
if not shot:
    check('dense screen', False, 'no screenshot')
else:
    w, h, px = pixels(shot)
    wrong = sum(px(96 + x, 112 + y) != (white if glyph[y // 2] & (0x8000 >> (x // 2)) else blue)
                for y in range(44) for x in range(24))
    check('dense screen (13 inches) : size 2', not wrong, '%d pixels differ' % wrong)

log, shot = run({0: image, 0x80000: newer}, None, b'')
check('the newer of the two consoles boots', b'Booting console B' in log and b'are echoed.' in log, repr(log[-400:]))
log, shot = run({0: image, 0x80000: newer}, b'boot a\r')
check('boot A from the monitor', b'Booting console A' in log and b'are echoed.' in log, repr(log[-400:]))
log, shot = run({0: image}, b'boot b\r', b'')
check('boot B without console', b'No SRM console' in log and b'Booting' not in log, repr(log[-400:]))

print('%d checks, %d failed' % (checks, bad))
sys.exit(1 if bad else 0)
