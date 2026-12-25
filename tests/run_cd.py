#!/usr/bin/env python3
"""run_cd.py [-v] : the optical drive cda of the SRM console on SIMH :
ISO9660 with and without Rock Ridge, ls, cat, boot.

  Copyright (C) 2026 Dr. BERTRAND Joël, Claude
"""
import os, re, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
# the board of run_srm.py, without its checks
source = open(os.path.join(HERE, 'run_srm.py'), encoding='utf-8').read()
exec(source[:source.index('def disk_image')])

CROSS = os.environ.get('CROSS') or os.path.expanduser(
    '~/cvs/gcc/build/bin/m6809-unknown-elf-')


def build(name, address):
    subprocess.run(
        [CROSS + 'gcc', '-m63f09hf', '-Os', '-ffreestanding', '-nostdlib',
         '-I' + os.path.join(ROOT, 'srm', 'src'),
         '-Wl,-Ttext=0x%x' % address, '-Wl,-e,_start',
         os.path.join(HERE, 'kernel', 'start.s'),
         os.path.join(HERE, 'kernel', 'kernel.c'), '-lc', '-lgcc',
         '-o', path(name)], check=True)
    return open(path(name), 'rb').read()


def iso(name, options):
    subprocess.run(['xorriso', '-as', 'mkisofs', '-quiet'] + options
                   + ['-o', path(name), tree], check=True,
                   capture_output=True)
    return path(name)


tree = path('tree')
os.makedirs(os.path.join(tree, 'boot'))
long_name = 'A long name, with spaces.txt'
for name, content in (
        ('boot/' + long_name, b'the text of the long name\n'),
        ('boot/kernel', build('kernel', 0x01000000)),
        ('boot/list', b'kernel /boot/kernel console=acia0\n'),
        ('README.TXT', b'at the root of the disc\n')):
    open(os.path.join(tree, name), 'wb').write(content)
rock = iso('rock.iso', ['-R'])
plain = iso('plain.iso', ['-iso-level', '2'])
open(path('mram.bin'), 'wb').write(b'\xff' * 0x8000)


def drive(image):
    return 'set sata2 cdrom\nattach sata2 %s\n' % image


b = Board(drive(rock))
b.console()
out = b.cmd('show device')
check('the drive is listed', 'cda2' in out, out)
out = b.cmd('ls cda2 /')
check('ls of the root', 'boot' in out and 'README.TXT' in out, out)
out = b.cmd('ls cda2 /boot')
check('the long names of Rock Ridge', long_name in out, out)
out = b.cmd('cat cda2 "/boot/%s"' % long_name)
check('cat of a long name', 'the text of the long name' in out, out)
out = b.cmd('ls cda2 /nothing')
check('not found', 'not found' in out, out)
out = b.cmd('ls cda2.0')
check('no partition on a disc', 'not a disk' in out, out)
out = b.cmd('ls cda1')
check('no drive on that port', 'cda1: no drive' in out, out)
out = b.cmd('boot cda2 -file /boot/list', what=b'END\r\n', timeout=300)
check('boot from the disc', 'KERNEL' in out and 'END' in out, out)
b.stop()

b = Board(drive(plain))
b.console()
out = b.cmd('cat cda2 /readme.txt')
check('plain ISO9660, without the case', 'at the root' in out, out)
out = b.cmd('boot cda2 -file /boot/kernel', what=b'END\r\n', timeout=300)
check('boot, plain ISO9660', 'KERNEL' in out, out)
b.stop()

b = Board('set sata2 cdrom\n')
b.console()
out = b.cmd('ls cda2')
check('a drive without a medium', 'no medium' in out, out)
b.stop()

print('%d checks, %d failed' % (checks, bad))
sys.exit(1 if bad else 0)
