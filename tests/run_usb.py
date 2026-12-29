#!/usr/bin/env python3
"""run_usb.py [-v] : the USB of the companion, for the SRM console on SIMH :
the disk dku (show device, ls, cat, boot) and the boot keyboard behind the
hub, what it types read back from the screen.

  Copyright (C) 2026 Dr. BERTRAND Joël, Claude
"""
import os, re, shutil, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
# the board of run_srm.py, without its checks
source = open(os.path.join(HERE, 'run_srm.py'), encoding='utf-8').read()
exec(source[:source.index('def disk_image')])

CROSS = os.environ.get('CROSS') or os.path.expanduser(
    '~/cvs/gcc/build/bin/m6809-unknown-elf-')


def tool(*command):
    subprocess.run(command, check=True, capture_output=True)


open(path('note.txt'), 'wb').write(b'a note on the disk under the PCIe\n')
tool(CROSS + 'gcc', '-m63f09hf', '-Os', '-ffreestanding', '-nostdlib',
     '-I' + os.path.join(ROOT, 'srm', 'src'), '-Wl,-Ttext=0x1000000',
     '-Wl,-e,_start', os.path.join(HERE, 'kernel', 'start.s'),
     os.path.join(HERE, 'kernel', 'kernel.c'), '-lc', '-lgcc',
     '-o', path('kernel'))
# a disk of 40 MB : one partition of FAT16 at the sector 2048
open(path('fat.img'), 'wb').truncate(32 * 1024 * 1024)
tool(shutil.which('mkfs.fat') or '/usr/sbin/mkfs.fat', '-F', '16', path('fat.img'))
tool('mcopy', '-i', path('fat.img'), path('note.txt'), '::note.txt')
tool('mcopy', '-i', path('fat.img'), path('kernel'), '::kernel')
# accents : a name in capitals, a content in UTF-8, a line in Latin-1 and a control of a terminal
open(path('accent.txt'), 'wb').write('d\xe9j\xe0 vu\n'.encode() + 'en Latin-1 : \xe9t\xe9\n'.encode('latin-1') + b'\xc2\x9b31m\n')
subprocess.run(['mcopy', '-i', path('fat.img'), path('accent.txt'), '::\xc9t\xe9.txt'], check=True, capture_output=True,
               env=dict(os.environ, LC_ALL='C.UTF-8'))
disk = bytearray(40 * 1024 * 1024)
fat = open(path('fat.img'), 'rb').read()
disk[2048 * 512:2048 * 512 + len(fat)] = fat
disk[446:462] = bytes([0, 0, 0, 0, 0x0E, 0, 0, 0]) \
    + (2048).to_bytes(4, 'little') + (len(fat) // 512).to_bytes(4, 'little')
disk[510:512] = b'\x55\xaa'
open(path('disk.img'), 'wb').write(disk)
# the reader of the screen of run_srm.py
exec(source[source.index("font = open("):source.index('def screen_session')])
open(path('mram.bin'), 'wb').write(b'\xff' * 0x8000)
STICK = 'attach usb1 %s\n' % path('disk.img')

b = Board(STICK)
b.console()
out = b.cmd('show device')
check('the disk on the USB', re.search(r'dku3 +40 MB +SIMH +63F09 USB DISK', out),
      out)
check('its partition', re.search(r'dku3\.0 +32 MB', out), out)
out = b.cmd('ls dku3.0 /')
check('ls on the disk', 'note.txt' in out.lower(), out)
out = b.cmd('cat dku3.0 /note.txt')
check('cat on the disk', 'under the PCIe' in out, out)
seen = lambda text: text.encode().decode('latin-1')		# as the line shows it
out = b.cmd('ls dku3.0 /')
check('an accented name on the serial line', seen('\xc9t\xe9.txt') in out, out)
out = b.cmd('cat dku3.0 /\xe9t\xe9.txt')
check('typed in UTF-8, found without the capital', seen('d\xe9j\xe0 vu') in out, out)
check('a line in Latin-1 of the same file', seen('en Latin-1 : \xe9t\xe9') in out, out)
check('a control of terminal is not written', '?31m' in out and '\xc2\x9b' not in out, repr(out))
out = b.cmd('ls dku2')
check('a port without a disk', 'dku2: no disk' in out, out)
out = b.cmd('ls dku9')
check('a unit too high', 'not a disk' in out, out)
out = b.cmd('show device')
check('again, after the commands', 'dku3.0' in out, out)
out = b.cmd('boot dku3.0 -file /kernel', what=b'END\r\n', timeout=300)
check('boot from the USB', 'KERNEL' in out and 'END' in out, out)
b.stop()

b = Board('set usb nohub\n' + STICK)
b.console()
out = b.cmd('ls dku3')
check('nothing on the root port', 'dku3: no disk' in out, out)
b.stop()

# HID usages of a text : letters, space, enter
def usages(text):
    table = {' ': 0x2C, '\r': 0x28, '.': 0x37, '-': 0x2D}
    return [table.get(c, ord(c) - ord('a') + 4) for c in text]


def typed(name, settings, lines, extra=''):
    """the console on the screen with the USB keyboard only ; the keys are
    pressed once the console says where it is"""
    presses = ';'.join(['set usb press=%X' % u for u in usages(lines)] + ['go'])
    b = Board('set ps2 nokeyboard\nset gfx monitor=1280x1024\n' + settings
              + 'expect "takes it back" %s\n' % presses, name)
    ok = b.expect(b'Enter here takes it back')
    time.sleep(20)
    b.stop()
    text = read_screen(name, 1)[0]
    return ok, '\n'.join(text or []), b


ok, text, b = typed('k1', '', 'show boot\r')
check('a USB keyboard : the console on the screen', ok, repr(b.log[-300:]))
check('typed on the USB keyboard', '>>> show boot' in text, text[-800:])
open(path('mram.bin'), 'wb').write(b'\xff' * 0x8000)
b = Board('set ps2 nokeyboard\nset usb nokeyboard\nset gfx monitor=1280x1024\n')
ok = b.console()
check('no keyboard at all : the serial line', ok and b'on the screen' not in b.log,
      repr(b.log[-300:]))
b.stop()

# halt : the console borrows the controller of the system, the keys typed there
# say continue (twice : the kernel halts again), then the system finds its own
open(path('mram.bin'), 'wb').write(b'\xff' * 0x8000)
b = Board(STICK)
b.console()
b.cmd('set bootdef_dev dku3.0')
b.cmd('set boot_file /kernel')
b.cmd('set boot_osflags halt,usb')
b.cmd('set auto_action boot')
b.stop()
# c and enter for each halt, pressed just before it : what is typed while the console says that it continues is
# dropped
presses = ';'.join(['set usb press=%X' % u for u in usages('c\r')] + ['go'])
b = Board('set ps2 nokeyboard\nset gfx monitor=1280x1024\n' + STICK
          + 'expect "mramvar=" %s\nexpect "lost=" %s\n' % (presses, presses), 'k2')
ok = b.expect(b'iomhigh=', timeout=600) and b.expect(b'END\r\n', timeout=60)
b.stop()
out = b.log.decode('latin-1') + '\n' + '\n'.join(read_screen('k2', 1)[0] or [])
found = dict(re.findall(r'(usb\w+|iom\w*|lost2?)=([0-9a-f]{8})', out))
check('halted : the USB keyboard says continue, twice',
      ok and found.get('lost') == found.get('lost2') == '00000000', out[-1500:])
check('the USB controller given back to the system',
      [found.get(k) for k in ('usbintr', 'usbseg', 'usbper', 'usbasync')]
      == ['00000015', '00000005', '01234000', '01235660']
      and int(found.get('usbcmd', '1'), 16) & 0x31 == 0, out[-900:])
check('the system starts with the USB stopped', found.get('usbrun') == '00000000', out[-900:])
check('its IOMMU window as before', found.get('iom') == '00012345'
      and found.get('iomhigh') == 'e0012345', out[-900:])

# the disks in a halted console (on the serial line) : the controller of the system is borrowed for them
open(path('mram.bin'), 'wb').write(b'\xff' * 0x8000)
b = Board(STICK)
b.console()
out = b.cmd('boot dku3.0 -file /kernel -flags halt,usb', timeout=300)
check('halted by a system booted from the USB', 'halted by the system' in out, out[-600:])
out = b.cmd('ls dku3.0 /')
check('halted : ls on the USB disk', 'note.txt' in out.lower(), out)
out = b.cmd('show device')
check('halted : show device finds it on its port', re.search(r'dku3 +40 MB +SIMH +63F09 USB DISK', out), out)
out = b.cmd('c', timeout=200)
check('continue, halted again', 'halted by the system' in out, out[-600:])
out = b.cmd('cat dku3.0 /note.txt')
check('halted : cat on the USB disk', 'under the PCIe' in out, out)
out = b.cmd('c', what=b'END\r\n', timeout=200)
found = dict(re.findall(r'(usb\w+|iom\w*)=([0-9a-f]{8})', out))
check('the controller given back after the disks',
      [found.get(k) for k in ('usbintr', 'usbseg', 'usbper', 'usbasync')]
      == ['00000015', '00000005', '01234000', '01235660'] and found.get('usbctrl') == '00000101', out[-900:])
check('both IOMMU windows as before', (found.get('iom'), found.get('iomhigh'), found.get('iomdata'),
      found.get('iomdatahigh')) == ('00012345', 'e0012345', '00005678', 'e0005678'), out[-900:])
b.stop()

# a disk of 3 TB, sparse : a partition beyond 2^32 sectors, a wrong primary GPT, so that the backup at the end is used
# (READ CAPACITY and READ (16) on the USB) ; a second entry which leaves the disk must not be a partition
SECTORS = 3 << 31
FAR = (1 << 32) + 2048


def backup_header():
    entries = bytearray(32 * 512)
    for i, (first, last) in enumerate([(FAR, FAR + len(fat) // 512 - 1), (FAR, SECTORS)]):
        entries[128 * i] = 1
        entries[128 * i + 32:128 * i + 48] = first.to_bytes(8, 'little') + last.to_bytes(8, 'little')
    h = bytearray(92)
    h[0:8] = b'EFI PART'
    struct.pack_into('<II', h, 8, 0x10000, 92)
    struct.pack_into('<Q', h, 24, SECTORS - 1)
    struct.pack_into('<QIII', h, 72, SECTORS - 33, 128, 128, zlib.crc32(entries))
    struct.pack_into('<I', h, 16, zlib.crc32(h))
    return entries, h


mbr = bytearray(512)
mbr[446 + 4] = 0xEE
struct.pack_into('<II', mbr, 446 + 8, 1, 0xFFFFFFFF)
mbr[510:512] = b'\x55\xaa'
entries, header = backup_header()
with open(path('big.img'), 'wb') as f:
    f.truncate(SECTORS * 512)
    for sector, data in ((0, mbr), (1, b'EFI PART, broken'), (FAR, fat), (SECTORS - 33, entries), (SECTORS - 1, header)):
        f.seek(sector * 512)
        f.write(data)
for name, attach in (('dku3', 'attach usb1'), ('dka0', 'attach sata0')):
    open(path('mram.bin'), 'wb').write(b'\xff' * 0x8000)
    b = Board('%s %s\n' % (attach, path('big.img')))
    b.console()
    out = b.cmd('show device')
    check(name + ' of 3 TB : its partition, from the backup GPT',
          re.search(name + r'\.0 +32 MB', out) and 'wrong GPT' in out, out)
    check(name + ' : an entry which leaves the disk is no partition', name + '.1' not in out, out)
    out = b.cmd('cat %s.0 /note.txt' % name)
    check(name + ' : a file beyond 2 TB', 'under the PCIe' in out, out)
    b.stop()

print('%d checks, %d failed' % (checks, bad))
sys.exit(1 if bad else 0)
