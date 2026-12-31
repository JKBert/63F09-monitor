#!/usr/bin/env python3
"""run_video.py [-v] : the video mode (set video, EDID of the screen, default) through the monitor and the test console, on SIMH.

  Copyright (C) 2026 Dr. BERTRAND Joël, Claude
"""
import os, re, select, signal, struct, subprocess, sys, tempfile, time, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SIM = os.environ.get('M63F09') or os.path.expanduser('~/cvs/gcc/github/simh/BIN/m63f09')
MON = os.path.join(ROOT, 'build', 'monitor.elf')
tmp_dir = tempfile.TemporaryDirectory()         # removed when the script ends
tmp = tmp_dir.name
MRAM = os.path.join(tmp, 'mram.bin')
NOR = os.path.join(tmp, 'nor.bin')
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


def run(screen, commands=None):
    """screen : WxH of the screen plugged in, or None.  commands : typed at the monitor (then boot), None : automatic boot.
    Returns the output, the screenshot and the pixel clock of the model."""
    nor = bytearray(b'\xff' * 0x100000)
    image = open(os.path.join(ROOT, 'build', 'testcon_a.img'), 'rb').read()
    nor[:len(image)] = image
    open(NOR, 'wb').write(nor)
    shot = os.path.join(tmp, 'shot')
    for f in os.listdir(tmp):
        if f.startswith('shot'):
            os.remove(os.path.join(tmp, f))
    ini = os.path.join(tmp, 's.ini')
    open(ini, 'w').write('set cpu extbase=F00000000\nset cpu extmem=16\nset amc nor=F80000000:100000\nset amc norfile=%s\n'
                         'set spi mramfile=%s\nset comp enable\n%sload %s\nreset\nboot cpu\nshow gfx monitor\n'
                         'screenshot %s\nquit\n'
                         % (NOR, MRAM, 'set gfx monitor=%s\n' % screen if screen else '', MON, shot))
    p = subprocess.Popen([SIM, ini], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         env=dict(os.environ, SDL_VIDEODRIVER='dummy'))
    log, pos = b'', 0

    def expect(what, timeout=200):
        nonlocal log, pos
        end = time.time() + timeout
        while log.find(what, pos) < 0:
            r, _, _ = select.select([p.stdout], [], [], max(0, end - time.time()))
            data = os.read(p.stdout.fileno(), 4096) if r else b''
            if not data:
                return False
            log += data
        pos = log.find(what, pos) + len(what)
        return True

    def send(data):
        p.stdin.write(data)
        p.stdin.flush()

    if commands is not None:
        expect(b'(2 s)')
        send(b'x')
        expect(b'63F09> ')
        for c in commands:
            send(c.encode() + b'\r')
            expect(b'63F09> ') if not c.startswith('boot') else None
    if expect(b'are echoed.\r\n'):
        time.sleep(3)                                   # the SDL window is refreshed from time to time only
    p.send_signal(signal.SIGINT)
    try:
        log += p.communicate(timeout=60)[0]
    except subprocess.TimeoutExpired:
        p.kill()
        log += p.communicate()[0]
    text = log.decode('latin-1').replace('\r', '')
    if '-v' in sys.argv:
        print(text)
    shots = [os.path.join(tmp, f) for f in os.listdir(tmp) if f.startswith('shot')]
    clock = re.search(r'pixel clock ([0-9.]+) MHz', text)
    return text, shots[0] if shots else None, float(clock.group(1)) if clock else 0.0


font = open(os.path.join(ROOT, 'srm', 'src', 'gallant.h')).read()
words = [int(v, 16) for v in re.findall(r'0x([0-9A-F]{4})', font[font.index('gallant['):])]
glyph = words[(ord('6') - 32) * 22:(ord('6') - 31) * 22]


def picture(name, shot, size):
    if not shot:
        check(name + ' : picture', False, 'no screenshot')
        return
    w, h, px = pixels(shot)
    check(name + ' : picture %d x %d' % size, (w, h) == size, '%d x %d' % (w, h))
    if (w, h) != size:
        return
    white, blue = (255, 255, 255), (0x10, 0x20, 0x60)
    scale = 1                                           # the screens of the model : 53 cm, not dense
    wrong = sum(px(w // 20 + x, 112 + y) != (white if glyph[y // scale] & (0x8000 >> (x // scale)) else blue)
                for y in range(22 * scale) for x in range(12 * scale))
    check(name + ' : band and first character',
          px(5, 5) == white and px(w - 5, 200) == blue and px(5, h - 5) == white and not wrong, '%d pixels differ' % wrong)


def case(name, screen, commands, source, size, mhz):
    text, shot, clock = run(screen, commands)
    check(name + ' : mode from ' + source, 'Video mode from %s\n' % source in text, repr(text[-500:]))
    check(name + ' : pixel clock %.3f MHz' % mhz, abs(clock - mhz) < 0.01, str(clock))
    picture(name, shot, size)
    return text


open(MRAM, 'wb').write(b'\xff' * 0x8000)
case('nothing', None, None, 'default', (1920, 1080), 148.438)
case('screen 1280x1024', '1280x1024', None, 'EDID', (1280, 1024), 108.0)
case('screen unknown', '1366x768', None, 'default', (1920, 1080), 148.438)
text = case('set video', '1280x1024', ['set video 123x45', 'set video 800x600', 'show', 'boot'], 'set video', (800, 600), 40.0)
check('a mode unknown is refused', 'set video auto|640x480' in text)
check('show gives the mode', text.count('\nvideo 800x600\n') == 2, repr(text[-900:]))
case('setting kept', '640x480', None, 'set video', (800, 600), 40.0)
case('set video auto', '640x480', ['set video auto', 'boot'], 'EDID', (640, 480), 25.177)
print('%d checks, %d failed' % (checks, bad))
sys.exit(1 if bad else 0)
