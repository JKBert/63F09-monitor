#!/usr/bin/env python3
"""run_ahci.py [-v] : the AHCI card under the PCIe, for the SRM console on
SIMH : dkb and cdb, show device, partitions, ls, cat, boot.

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
disk = bytearray(40 * 1024 * 1024)
fat = open(path('fat.img'), 'rb').read()
disk[2048 * 512:2048 * 512 + len(fat)] = fat
disk[446:462] = bytes([0, 0, 0, 0, 0x0E, 0, 0, 0]) \
    + (2048).to_bytes(4, 'little') + (len(fat) // 512).to_bytes(4, 'little')
disk[510:512] = b'\x55\xaa'
open(path('disk.img'), 'wb').write(disk)
tree = path('tree')
os.makedirs(tree)
shutil.copy(path('note.txt'), tree)
shutil.copy(path('kernel'), tree)
tool('xorriso', '-as', 'mkisofs', '-quiet', '-R', '-o', path('cd.iso'), tree)
open(path('mram.bin'), 'wb').write(b'\xff' * 0x8000)

CARD = 'set pcie ahci\nattach ahci0 %s\nset ahci1 cdrom\nattach ahci1 %s\n' % (
    path('disk.img'), path('cd.iso'))

b = Board(CARD)
b.console()
out = b.cmd('show device')
check('the disk of the card', re.search(r'dkb0 +40 MB +SIMH AHCI DISK', out),
      out)
check('its partition', re.search(r'dkb0\.0 +32 MB', out), out)
check('the drive of the card', re.search(r'cdb1 +SIMH AHCI CDROM', out), out)
out = b.cmd('ls dkb0.0 /')
check('ls on the disk', 'note.txt' in out.lower(), out)
out = b.cmd('cat dkb0.0 /note.txt')
check('cat on the disk', 'under the PCIe' in out, out)
out = b.cmd('cat cdb1 /note.txt')
check('cat on the drive', 'under the PCIe' in out, out)
out = b.cmd('ls dkb1')
check('a disk which is a drive', 'dkb1: no disk' in out, out)
out = b.cmd('ls dkb5')
check('a port without anything', 'dkb5: no disk' in out, out)
out = b.cmd('ls dkb9')
check('a unit too high', 'not a disk' in out, out)
out = b.cmd('show device')
check('again, after the commands', 'cdb1' in out, out)
out = b.cmd('boot dkb0.0 -file /kernel', what=b'END\r\n', timeout=300)
check('boot from the disk', 'KERNEL' in out and 'END' in out, out)
b.stop()

b = Board(CARD)
b.console()
out = b.cmd('boot cdb1 -file /kernel', what=b'END\r\n', timeout=300)
check('boot from the drive', 'KERNEL' in out and 'END' in out, out)
b.stop()

for name, settings in (('no card', ''), ('the test card', 'set pcie card\n')):
    b = Board(settings)
    b.console()
    out = b.cmd('ls dkb0')
    check(name + ' : no disk', 'dkb0: no disk' in out, out)
    b.stop()

print('%d checks, %d failed' % (checks, bad))
sys.exit(1 if bad else 0)
