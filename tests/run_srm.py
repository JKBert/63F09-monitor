#!/usr/bin/env python3
"""run_srm.py [-v] : the SRM console on SIMH, started by the ROM monitor : serial line, devices, monitor and cont, then screen and
PS/2 keyboard (the text of the screen is read back from the pixels with the font).

  Copyright (C) 2026 Dr. BERTRAND Joël, Claude
"""
import os, re, select, signal, struct, subprocess, sys, tempfile, time, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SIM = os.environ.get('M63F09') or os.path.expanduser('~/cvs/gcc/github/simh/BIN/m63f09')
MON = os.environ.get('MONITOR') or os.path.join(ROOT, 'build', 'monitor.elf')
verbose = '-v' in sys.argv
tmp_dir = tempfile.TemporaryDirectory()         # removed when the script ends
tmp = tmp_dir.name
bad = checks = 0


def check(name, ok, more=''):
    global bad, checks
    checks += 1
    bad += 0 if ok else 1
    print('%-48s %s' % (name, 'OK' if ok else 'FAIL ' + more), flush=True)


def path(name):
    return os.path.join(tmp, name)


class Board:
    def __init__(self, settings='', screen=None):
        nor = bytearray(b'\xff' * 0x100000)
        image = open(os.path.join(ROOT, 'srm', 'build', 'srm_a.img'), 'rb').read()
        nor[:len(image)] = image
        open(path('nor.bin'), 'wb').write(nor)
        after = 'screenshot %s\n' % path(screen) if screen else ''
        open(path('s.ini'), 'w').write(
            'set cpu extbase=F00000000\nset cpu extmem=16\nset amc nor=F80000000:100000\nset amc norchips=2\nset amc norfile=%s\n'
            'set spi mramfile=%s\nset comp enable\n%sload %s\nreset\nboot cpu\n%squit\n'
            % (path('nor.bin'), path('mram.bin'), settings, MON, after))
        self.p = subprocess.Popen([SIM, path('s.ini')], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                  env=dict(os.environ, SDL_VIDEODRIVER='dummy'))
        self.log, self.seen = b'', 0

    def expect(self, what, timeout=100):
        end = time.time() + timeout
        while what not in self.log[self.seen:]:
            r, _, _ = select.select([self.p.stdout], [], [], max(0, end - time.time()))
            data = os.read(self.p.stdout.fileno(), 4096) if r else b''
            if not data:
                return False
            self.log += data
        self.seen = self.log.index(what, self.seen) + len(what)
        return True

    def send(self, data):
        self.p.stdin.write(data)
        self.p.stdin.flush()

    def cmd(self, text, what=b'>>> ', timeout=60):
        start = self.seen
        self.send(text.encode() + b'\r')
        ok = self.expect(what, timeout)
        return self.log[start:self.seen if ok else len(self.log)].decode('latin-1').replace('\r', '')

    def console(self):
        """from the reset to the prompt of the console"""
        self.expect(b'(2 s)')
        self.send(b'x')
        self.expect(b'63F09> ')
        self.send(b'boot\r')
        return self.expect(b'>>> ')

    def stop(self):
        self.p.send_signal(signal.SIGINT)
        try:
            self.log += self.p.communicate(timeout=60)[0]
        except subprocess.TimeoutExpired:
            self.p.kill()
            self.log += self.p.communicate()[0]
        if verbose:
            print(self.log.decode('latin-1'))


def seal(d, at, entries):
    """the GPT header at the sector at, its entries at the sector entries"""
    h = bytearray(92)
    h[0:8] = b'EFI PART'
    struct.pack_into('<II', h, 8, 0x10000, 92)
    struct.pack_into('<Q', h, 24, at)
    struct.pack_into('<QIII', h, 72, entries, 128, 128, zlib.crc32(d[entries * 512:entries * 512 + 16384]))
    struct.pack_into('<I', h, 16, zlib.crc32(h))
    d[at * 512:at * 512 + 92] = h


def disk_image(name, damaged=0):
    """64 MB, GPT with two partitions of 16 and 32 MB. damaged : 1, the primary table is wrong ; 2, the backup too."""
    d = bytearray(64 << 20)
    last_sector = len(d) // 512 - 1
    d[446 + 4] = 0xEE
    struct.pack_into('<II', d, 446 + 8, 1, last_sector)
    d[510:512] = b'\x55\xaa'
    for i, (first, last) in enumerate(((2048, 34815), (34816, 100351))):
        d[1024 + 128 * i] = 1
        struct.pack_into('<QQ', d, 1024 + 128 * i + 32, first, last)
    d[(last_sector - 32) * 512:last_sector * 512] = d[1024:1024 + 16384]
    seal(d, 1, 2)
    seal(d, last_sector, last_sector - 32)
    if damaged >= 1:
        d[1024 + 40] ^= 1
    if damaged >= 2:
        d[last_sector * 512 + 40] ^= 1
    open(path(name), 'wb').write(d)
    return path(name)


open(path('mram.bin'), 'wb').write(b'\xff' * 0x8000)
open(path('cd.iso'), 'wb').write(bytes(64 * 2048))
drives = 'attach sata0 %s\nset sata2 cdrom\nattach sata2 %s\n' % (disk_image('disk.img'), path('cd.iso'))
drives += 'attach sata1 %s\nattach sata3 %s\n' % (disk_image('wrong.img', 1), disk_image('lost.img', 2))

# ------------------------------------------------------------------ the serial console
b = Board(drives)
check('the console starts', b.console(), repr(b.log[-300:]))
out = b.cmd('show conf')
check('show conf, abbreviated', 'ethaddr_soc' in out, out)
out = b.cmd('help')
check('help', 'show config|device|memory|date' in out, out)
rows = [l.rstrip() for l in out.splitlines()]
rows = rows[[l.startswith('boot ') for l in rows].index(True):[l.startswith('test mem') for l in rows].index(True) + 1]
names = [l.split()[0] for l in rows if l[0] != ' ']
check('help in alphabetical order', names == sorted(names), out)
check('help in two aligned columns', all(len(l) > 39 and l[38] == ' ' and l[39] != ' ' and len(l) < 80 for l in rows), out)
check('help cut at 80 columns, continued at column 40', any(l.startswith(' ' * 39) for l in rows), out)
out = b.cmd('set date 2026-12-24 15:30:00')
check('set date', re.search(r'2026-12-24 15:30:0\d Thu', out) is not None, out)
out = b.cmd('show date')
check('show date', '2026-12-24 15:30' in out, out)
check('a wrong date is refused', 'set date yyyy' in b.cmd('set date 2026-02-30 10:00'))
out = b.cmd('show')
check('the presets', re.search(r'auto_action +wait\n', out) and re.search(r'console +auto\n', out)
      and re.search(r'keyboard +us\n', out) and re.search(r'video +auto\n', out) and re.search(r'ethaddr_soc +not set', out), out)
b.cmd('set bootdef_dev dka0.0')
b.cmd('set boot_file vmunix')
b.cmd('set boot_osflags -s')
b.cmd('set ethaddr_soc 02:11:22:33:44:55')
b.cmd('set font_size 1')
b.cmd('set video 1280x1024')
out = b.cmd('show')
check('variables set', all(re.search(r, out) for r in (r'bootdef_dev +dka0\.0', r'boot_file +vmunix', r'boot_osflags +-s',
      r'ethaddr_soc +02:11:22:33:44:55', r'font_size +1\n', r'video +1280x1024')), out)
b.cmd('clear boot_file')
out = b.cmd('show boot_file')
check('clear', re.search(r'boot_file +\n', out) is not None, repr(out))
check('a value not allowed', 'wait|boot' in b.cmd('set auto_action halt'))
check('an unknown variable', 'unknown variable' in b.cmd('set nothing 1'))
b.cmd('deposit 00001000 12345678')
b.cmd('d -b 00001004 9A')
out = b.cmd('examine 00001000 2')
check('deposit, examine', '00001000: 12345678 9A' in out, out)
out = b.cmd('e -w 00001000 2')
check('examine by words', '00001000: 1234 5678' in out, out)
out = b.cmd('test mem quick 00000000 00400000')
check('test mem quick', 'passed' in out, out)
out = b.cmd('test mem full 00100000 4000')
check('test mem full', '... passed' in out, out)
check('test link', 'link: up' in b.cmd('test link'))
out = b.cmd('show config')
check('show config', 'console A, monitor 3' in out and 'companion: link up' in out and '02:11:22:33:44:55' in out, out)
out = b.cmd('show device')
check('show device : the disk', re.search(r'dka0 +64 MB +SIMH 63F09 DISK', out) is not None, out)
check('show device : its partitions', re.search(r'dka0\.0 +16 MB', out) and re.search(r'dka0\.1 +32 MB', out), out)
check('a wrong GPT : its backup is used', re.search(r'dka1 [^\n]*\n[^\n]*its backup is used[^\n]*\n\s*dka1\.0 +16 MB', out), out)
check('both GPT wrong : no partition', re.search(r'dka3 [^\n]*\n\s*bad GPT', out) and 'dka3.0' not in out, out)
check('a partition of a wrong GPT cannot be opened', 'no such partition' in b.cmd('ls dka3.0'))
check('show device : the optical drive',re.search(r'cda2 +SIMH 63F09 CDROM', out) is not None, out)
out = b.cmd('monitor', b'63F09> ')
check('monitor', 'console A waits (cont)' in out, out)
out = b.cmd('cont')
check('cont', 'console A' in out and out.endswith('>>> '), out)
check('the console goes on', re.search(r'bootdef_dev +dka0\.0', b.cmd('show bootdef_dev')) is not None)
b.stop()

# ------------------------------------------------------------------ kept after a restart
b = Board('set gfx monitor=1280x1024\n')
b.expect(b'(2 s)')
b.send(b'x')
b.expect(b'63F09> ')
b.send(b'boot\r')
check('a screen and a keyboard : the console goes there', b.expect(b'Enter here takes it back'), repr(b.log[-300:]))
b.send(b'\r')
b.expect(b'>>> ')
out = b.cmd('show')
check('variables kept in the MRAM', re.search(r'bootdef_dev +dka0\.0', out) and re.search(r'video +1280x1024', out), out)

# ------------------------------------------------------------------ to the screen and back
b.send(b'set console graphics\r')
check('set console graphics', b.expect(b'Enter here takes it back'), repr(b.log[-300:]))
time.sleep(2)
b.send(b'\r')
check('Enter on the serial line takes it back', b.expect(b'on the ACIA0 until the next start') and b.expect(b'>>> '), repr(b.log[-300:]))
check('commands again', re.search(r'console +graphics', b.cmd('show console')) is not None)
b.stop()

# ------------------------------------------------------------------ screen and keyboard from the start
font = open(os.path.join(ROOT, 'srm', 'src', 'gallant.h')).read()
words = [int(v, 16) for v in re.findall(r'0x([0-9A-F]{4})', font[font.index('gallant['):])]
# the first code wins : the unbreakable space is drawn as the space
glyphs = {tuple(words[22 * i:22 * i + 22]): chr(32 + i) for i in reversed(range(len(words) // 22))}


def read_screen(name, scale):
    """the lines of text of the screenshot"""
    files = [f for f in os.listdir(tmp) if f.startswith(name)]
    if not files:
        return None, 0, 0
    d = open(path(files[0]), 'rb').read()
    p, data = 8, b''
    while p < len(d):
        n, t = struct.unpack('>I4s', d[p:p + 8])
        if t == b'IHDR':
            w, h, depth, kind = struct.unpack('>IIBB', d[p + 8:p + 18])
        if t == b'IDAT':
            data += d[p + 8:p + 8 + n]
        p += 12 + n
    bpp = {2: 3, 6: 4}[kind]
    raw, rows, prev = zlib.decompress(data), [], bytes(w * bpp)
    for y in range(h):
        f = raw[y * (w * bpp + 1)]
        line = bytearray(raw[y * (w * bpp + 1) + 1:(y + 1) * (w * bpp + 1)])
        if f:
            for i in range(len(line)):
                a = line[i - bpp] if i >= bpp else 0
                b_ = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                if f == 4:
                    pa, pb, pc = abs(b_ - c), abs(a - c), abs(a + b_ - 2 * c)
                    line[i] = (line[i] + (a if pa <= pb and pa <= pc else b_ if pb <= pc else c)) & 255
                else:
                    line[i] = (line[i] + (0, a, b_, (a + b_) // 2)[f]) & 255
        prev = line
        rows.append(bytes(line))
    text = []
    for row in range((h - 32) // (22 * scale)):
        s = ''
        for col in range((w - 32) // (12 * scale)):
            g = []
            for r in range(22):
                line = rows[16 + scale * (22 * row + r)]
                v = 0
                for k in range(12):
                    if line[bpp * (16 + scale * (12 * col + k))] < 128:
                        v |= 0x8000 >> k
                g.append(v)
            cursor = tuple(g[:20])
            s += glyphs.get(tuple(g), '_' if g[20] == 0xFFF0 and cursor == (0,) * 20 else '?')
        text.append(s.rstrip())
    while text and not text[-1]:
        text.pop()
    return text, w, h


def screen_session(name, settings, typed, scale, wait=12):
    b = Board('set ps2 console\nset gfx monitor=1280x1024\n' + settings, name)
    b.expect(b'Enter here takes it back')
    time.sleep(3)
    for line in typed:                                  # the keys go to the PS/2 keyboard
        for ch in line + '\r':
            b.send(ch.encode('latin-1'))
            time.sleep(0.05)
        time.sleep(1)
    time.sleep(wait)
    b.stop()
    return read_screen(name, scale)


text, w, h = screen_session('s1', '', ['show console', 'set nothing 1', 'Help?'], 1)
all_text = '\n'.join(text or [])
check('screen 1280 x 1024 (set video)', (w, h) == (1280, 1024), '%d x %d' % (w, h))
check('the banner on the screen', '63F09 SRM console V0.1' in all_text, all_text[:400])
check('typed on the PS/2 keyboard', '>>> show console' in all_text and re.search(r'console +graphics', all_text), all_text[:800])
check('shift', 'unknown command: Help?' in all_text, all_text[-600:])
check('the cursor after the prompt', text and text[-1] == '>>> _', repr((text or [''])[-1]))
text, w, h = screen_session('s2', '', ['help', 'help', 'help', 'help', 'help', 'show date'], 1, wait=40)
all_text = '\n'.join(text or [])
check('scrolling', text is not None and len(text) == (1024 - 32) // 22 and '>>> show date' in all_text
      and '63F09 SRM console V' not in all_text, '%d lines\n%s' % (len(text or []), all_text[-600:]))
# the keys of a US keyboard read with the French layout : a is q, q is a, the semicolon is m
text, w, h = screen_session('s3', '', ['set keyboard fr', 'qz;'], 1)
all_text = '\n'.join(text or [])
check('French layout', 'unknown command: awm' in all_text, all_text[-500:])
# the German layout : y and z are exchanged, the key of the minus gives the sharp s, slash is the key of -
open(path('mram.bin'), 'wb').write(b'\xff' * 0x8000)
text, w, h = screen_session('s4', '', ['set keyboard de', 'yz-/'], 1)
all_text = '\n'.join(text or [])
check('German layout', 'unknown command: zy\xdf-' in all_text, all_text[-500:])
# accents : in French, the keys 2 and 0 and the dead circumflex of the key [ followed by e
open(path('mram.bin'), 'wb').write(b'\xff' * 0x8000)
text, w, h = screen_session('s5', '', ['set keyboard fr', '2[e0'], 1)
all_text = '\n'.join(text or [])
check('accents and a dead key', 'unknown command: \xe9\xea\xe0' in all_text, all_text[-500:])

# ------------------------------------------------------------------ automatic choice : what is there
open(path('mram.bin'), 'wb').write(b'\xff' * 0x8000)
for name, settings, screen in (('screen and keyboard', 'set gfx monitor=1280x1024\n', True),
                               ('screen without keyboard', 'set gfx monitor=1280x1024\nset ps2 nokeyboard\nset usb nokeyboard\n', False),
                               ('no screen', 'set gfx monitor=none\n', False)):
    b = Board(settings)
    started = b.console() if not screen else None
    if screen:
        b.expect(b'(2 s)')
        b.send(b'x')
        b.expect(b'63F09> ')
        b.send(b'boot\r')
        ok = b.expect(b'Enter here takes it back')
    else:
        ok = started and b'on the screen' not in b.log
    check('auto, %s : %s' % (name, 'screen' if screen else 'serial lines'), ok, repr(b.log[-300:]))
    b.stop()

# ------------------------------------------------------------------ the ACIA1
import socket


def tcp_port():
    s = socket.socket()
    s.bind(('127.0.0.1', 0))
    n = s.getsockname()[1]
    s.close()
    return n


def acia1(line, what, timeout=60):
    got, end = b'', time.time() + timeout
    while what not in got and time.time() < end:
        if select.select([line], [], [], 1)[0]:
            data = line.recv(4096)
            if not data:
                break
            got += data
    return got


port = tcp_port()
b = Board('set gfx monitor=none\nattach acia1 %d\n' % port)
b.expect(b'(2 s)')
b.send(b'x')
b.expect(b'63F09> ')
line = socket.create_connection(('127.0.0.1', port))
acia1(line, b'device')                                # accepted by the simulator
b.send(b'boot\r')
check('the prompt on the ACIA0', b.expect(b'>>> '), repr(b.log[-300:]))
got = acia1(line, b'>>> ', 8)
check('nothing on the ACIA1 by default', b'>>>' not in got and b'console' not in got, repr(got[-200:]))
b.send(b'set console acia1\r')
check('set console acia1', b.expect(b'console on the ACIA1'), repr(b.log[-300:]))
got = acia1(line, b'>>> ', 30)
check('the prompt on the ACIA1', b'>>> ' in got, repr(got[-200:]))
line.sendall(b'show console\r')
got = acia1(line, b'>>> ', 30)
check('commands on the ACIA1', re.search(rb'console +acia1', got) is not None, repr(got[-300:]))
line.sendall(b'e -b FFFE1021\r')
got = acia1(line, b'>>> ', 30)
check('the monitor turned the ACIA1 to its pins', re.search(rb'FFFE1021: 0[4-7]', got) is not None, repr(got[-200:]))
b.send(b'\r')
check('Enter on the ACIA0 takes it back', b.expect(b'on the ACIA0 until the next start') and b.expect(b'>>> '), repr(b.log[-300:]))
line.sendall(b'show console\r')
check('the ACIA1 is not listened to then', b'auto' not in acia1(line, b'>>> ', 8))
b.send(b'set console acia1\r')
b.expect(b'console on the ACIA1')
acia1(line, b'>>> ', 30)
line.sendall(b'set console acia0\r')
check('set console acia0, from the ACIA1', b.expect(b'console on the ACIA0'), repr(b.log[-300:]))
b.expect(b'>>> ')
check('commands on the ACIA0 then', re.search(r'console +acia0', b.cmd('show console')) is not None)
b.cmd('set console acia1', b'console on the ACIA1')
acia1(line, b'>>> ', 30)
line.sendall(b'set console auto\r')
check('set console auto, from the ACIA1', b.expect(b'console on the ACIA0'), repr(b.log[-300:]))
line.close()
b.stop()

# ------------------------------------------------------------------ the banner : memory from an SPD, restart
open(path('mram.bin'), 'wb').write(b'\xff' * 0x8000)
b = Board('set twi eeprom=50\n')
b.console()
check('banner : memory size unknown', b'Memory size unknown' in b.log and b'Ethernet ewa0 not set' in b.log, repr(b.log[-300:]))
b.cmd('set ethaddr_cmp 02:aa:bb:cc:dd:ee')
check('a serial number too long', 'at most' in b.cmd('set sys_serial_num 01234567890123456'))
b.cmd('set sys_serial_num SN-63F09-0001')
check('show sys_serial_num', 'SN-63F09-0001' in b.cmd('show sys_serial_num'))


def twi(reg, value):
    b.cmd('d -b FFFEB00%X %02X' % (reg, value))


# 8 Gb dies, x8, one rank, 64 bits : 8 GB ; bytes 0 to 13 written in the EEPROM of the model
spd = (0x23, 0x11, 0x0C, 0x02, 0x05, 0x21, 0x00, 0x08, 0x00, 0x00, 0x00, 0x03, 0x01, 0x03)
twi(1, 0x10)
for reg, v in ((4, 0x06), (5, 0x3F), (6, 0), (7, 0x50), (0, 0), (1, 0x01)):
    twi(reg, v)
for i, v in enumerate(spd):
    twi(0, v)
    twi(1, 0x09 if i == len(spd) - 1 else 0x01)
out = b.cmd('restart', timeout=90)
check('restart restarts, the banner again', '2 x 63F09' in out or 'x 63F09 at 100 MHz' in out, repr(out[-400:]))
check('banner : side of the NOR', 'console V0.1 (NOR A)' in out, repr(out[-400:]))
check('banner : serial number', 'Serial number SN-63F09-0001' in out, repr(out[-400:]))
check('banner : memory from the SPD', '8192 MB memory installed' in out, repr(out[-400:]))
check('banner : the MAC address', 'Ethernet ega0 02:AA:BB:CC:DD:EE' in out, repr(out[-400:]))
b.stop()

# ------------------------------------------------------------------ the banner on the screen
for name, settings, scale, shot in (('screen of 24 inches', 'set gfx monitor=1920x1080/24\n', 1, 's4'),
                                    ('screen of 13 inches', 'set gfx monitor=1920x1080/13\n', 2, 's5'),
                                    ('screen 640x480', 'set gfx monitor=640x480\n', 1, 's6')):
    b = Board('set ps2 console\n' + settings, shot)
    b.expect(b'Enter here takes it back')
    time.sleep(8)
    b.stop()
    text, w, h = read_screen(shot, scale)
    lines = text or []
    there = lambda what: any(l.endswith(what) for l in lines)
    check('banner, %s' % name, there('63F09 SRM console V0.1 (NOR A)') and there('Serial number SN-63F09-0001') and there('MHz, dedicated FPU')
          and there('Ethernet ewa0 not set') and there('>>> _'), '\n'.join(lines))

# ------------------------------------------------------------------ the banner : cores and FPU (register 29 of the BAC)
for name, settings, want in (('two cores, shared FPU', 'set bac fpu=shared\n', b'2 x 63F09 at 100 MHz, shared FPU'),
                             ('two cores, dedicated FPU', 'set bac fpu=dedicated\n', b'2 x 63F09 at 100 MHz, dedicated FPU'),
                             ('eight cores, shared FPU', 'set cpu cores=8\nset bac fpu=shared\n', b'8 x 63F09 at 100 MHz, shared FPU'),
                             ('one core', 'set cpu cores=1\n', b'1 x 63F09 at 100 MHz, dedicated FPU')):
    b = Board(settings)
    b.console()
    check('banner, %s' % name, want in b.log, repr(b.log[-300:]))
    b.stop()

print('%d checks, %d failed' % (checks, bad))
sys.exit(1 if bad else 0)
