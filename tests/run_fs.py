#!/usr/bin/env python3
"""run_fs.py [-v] : ls and cat of the SRM console on disks of SIMH : ODS/09 (made by the tools of ~/cvs/gcc/ods09), FAT16 and FAT32
(mkfs.fat, mtools), in the partitions of a GPT disk and on a whole disk.

  Copyright (C) 2026 Dr. BERTRAND Joël, Claude
"""
import os, re, struct, subprocess, sys, zlib

sys.argv.append('--fs')
HERE = os.path.dirname(os.path.abspath(__file__))
# the board of run_srm.py, without its checks
source = open(os.path.join(HERE, 'run_srm.py'), encoding='utf-8').read()
exec(source[:source.index('def disk_image')])

TOOLS = os.environ.get('ODS09_TOOLS') or os.path.expanduser('~/cvs/gcc/ods09/build')
MKFS_FAT = '/sbin/mkfs.fat'


def run(*args):
    return subprocess.run(args, check=True, capture_output=True, env=dict(os.environ, MTOOLS_SKIP_CHECK='1')).stdout


def data(name, content):
    open(path(name), 'wb').write(content)
    return path(name)


text = data('text', b''.join(b'line %04d of a file of several blocks\n' % i for i in range(600)))
kernel = data('kernel', b'the kernel\n')
empty = data('empty', b'')
many = ['a-file-with-a-rather-long-name-to-fill-the-directory-number-%03d' % i for i in range(150)]

# ------------------------------------------------------------------ the volumes
ods = data('ods.img', b'')
os.truncate(ods, 48 << 20)
run(TOOLS + '/mkfs.ods09', '-q', ods)


def tool(command, *args):
    return run(TOOLS + '/ods09tool', command, ods, *args)


tool('mkdir', '/boot')
tool('mkdir', '/boot/deep')
tool('mkdir', '/many')
run(TOOLS + '/ods09tool', 'put', ods, kernel, '/boot/vmunix')
run(TOOLS + '/ods09tool', 'put', ods, text, '/boot/deep/text')
run(TOOLS + '/ods09tool', 'put', ods, empty, '/boot/empty')
sparse = data('sparse', b'begin\n' + bytes(12282) + b'end\n')
run(TOOLS + '/ods09tool', 'put', '-S', ods, sparse, '/boot/sparse')
run(TOOLS + '/ods09tool', 'ln', '-s', ods, '/boot/deep', '/way')
run(TOOLS + '/ods09tool', 'ln', '-s', ods, 'deep/text', '/boot/link')
run(TOOLS + '/ods09tool', 'ln', '-s', ods, '/loop', '/loop')
# 200 versions of a file, over several blocks of the directory
run(TOOLS + '/ods09tool', 'mkdir', ods, '/ver')
run(TOOLS + '/ods09tool', 'limit', ods, '300', '/ver')
run(TOOLS + '/ods09tool', 'put', ods, data('one', b'version 1\n'), '/ver/file-with-many-versions')
for i in range(2, 201):
    run(TOOLS + '/ods09tool', 'put', '-n', ods, data('one', b'version %d\n' % i), '/ver/file-with-many-versions')
for name in many:
    run(TOOLS + '/ods09tool', 'put', ods, kernel, '/many/' + name)


# a volume filled up with holes of one block : the file written then has 11 extents, so an extension header
pieces = data('pieces.img', b'')
os.truncate(pieces, 40 << 20)
run(TOOLS + '/mkfs.ods09', '-q', pieces)


def put(content, name):
    return subprocess.run([TOOLS + '/ods09tool', 'put', pieces, data('one', content), name], capture_output=True).returncode == 0


for i in range(24):
    put(bytes(4096), '/s%02d' % i)
for size in (4096, 2048, 1024, 512, 256, 128, 64, 32, 16, 8, 4, 2, 1):
    if not put(bytes(size * 4096), '/fill%d' % size):
        subprocess.run([TOOLS + '/ods09tool', 'rm', pieces, '/fill%d' % size], capture_output=True)
for i in range(0, 24, 2):
    run(TOOLS + '/ods09tool', 'rm', pieces, '/s%02d' % i)
fragments = b''.join((b'piece %02d ' % i).ljust(4095, b'-') + b'\n' for i in range(11))
put(fragments, '/frag')
extensions = run(TOOLS + '/ods09tool', 'stat', pieces, '/frag').decode()


def fat(name, size, *options):
    image = data(name, b'')
    os.truncate(image, size)
    run(MKFS_FAT, *options, image)
    run('mmd', '-i', image, '::/boot', '::/boot/A directory with a long name')
    run('mcopy', '-i', image, kernel, '::/boot/VMUNIX')
    run('mcopy', '-i', image, text, '::/boot/A directory with a long name/Some text.txt')
    run('mcopy', '-i', image, empty, '::/boot/empty')
    for n in many[:40]:
        run('mcopy', '-i', image, kernel, '::/boot/' + n)
    return image


fat16 = fat('fat16.img', 16 << 20, '-F', '16', '-s', '4')
fat32 = fat('fat32.img', 40 << 20, '-F', '32', '-s', '1')
whole = fat('whole.img', 16 << 20, '-F', '16', '-s', '4')


def gpt(name, volumes):
    """volumes one after the other, from 1 MiB"""
    first, table = 2048, []
    for v in volumes:
        n = os.path.getsize(v) // 512
        table.append((first, first + n - 1, v))
        first += (n + 2047) // 2048 * 2048
    d = bytearray((first + 2048) * 512)
    d[446 + 4] = 0xEE
    struct.pack_into('<II', d, 446 + 8, 1, len(d) // 512 - 1)
    d[510:512] = b'\x55\xaa'
    d[512:520] = b'EFI PART'
    struct.pack_into('<QII', d, 512 + 72, 2, 128, 128)
    for i, (a, z, v) in enumerate(table):
        d[1024 + 128 * i] = 1
        struct.pack_into('<QQ', d, 1024 + 128 * i + 32, a, z)
        d[a * 512:(z + 1) * 512] = open(v, 'rb').read()
    h = bytearray(92)
    h[0:8] = b'EFI PART'
    struct.pack_into('<II', h, 8, 0x10000, 92)
    struct.pack_into('<Q', h, 24, 1)
    struct.pack_into('<QIII', h, 72, 2, 128, 128, zlib.crc32(d[1024:1024 + 16384]))
    struct.pack_into('<I', h, 16, zlib.crc32(h))
    d[512:604] = h
    return data(name, bytes(d))


disk = gpt('disk.img', [ods, fat16, fat32, pieces])
# a second ODS/09 whose first home block is destroyed, and a third one with a damaged directory
lost = bytearray(open(ods, 'rb').read())
lost[0:4096] = bytes(4096)
damaged = bytearray(open(ods, 'rb').read())
at = damaged.find(b'vmunix')
damaged[at] ^= 1
other = gpt('other.img', [data('lost.img', bytes(lost)), data('damaged.img', bytes(damaged))])

# the files of the consoles, on a FAT disk, one of them damaged
consoles = fat('consoles.img', 16 << 20, '-F', '16', '-s', '4')
for side in 'ab':
    run('mcopy', '-i', consoles, os.path.join(ROOT, 'srm', 'build', 'srm_%s.img' % side), '::/srm_%s.img' % side)
broken = bytearray(open(os.path.join(ROOT, 'srm', 'build', 'srm_b.img'), 'rb').read())
broken[1000] ^= 1
run('mcopy', '-i', consoles, data('broken', bytes(broken)), '::/broken.img')

open(path('mram.bin'), 'wb').write(b'\xff' * 0x8000)
b = Board('attach sata0 %s\nattach sata1 %s\nattach sata2 %s\nattach sata3 %s\n' % (disk, whole, consoles, other))
check('the console starts', b.console(), repr(b.log[-300:]))


SYSTEM = ['BADBLK.SYS', 'BITMAP.SYS', 'INDEXF.SYS', 'INDEXMAP.SYS', 'JOURNAL.SYS']


def names(out):
    return [l[16:].split(' -> ')[0] for l in out.split('\n') if re.match(r'[-dl] ', l)]


# ------------------------------------------------------------------ ODS/09
out = b.cmd('ls dka0.0')
check('ods09 : the root', names(out) == SYSTEM + ['boot', 'loop', 'lost+found', 'many', 'ver', 'way'] and 'way -> /boot/deep' in out, out)
out = b.cmd('ls dka0.0 /boot')
check('ods09 : a directory', names(out) == ['deep', 'empty', 'link', 'sparse', 'vmunix'] and re.search(r'- +11  vmunix', out), out)
out = b.cmd('cat dka0.0 /boot/vmunix')
check('ods09 : cat', '\nthe kernel\n>>> ' in out, out)
want = open(text).read()
out = b.cmd('cat dka0.0 /boot/deep/text', timeout=300)
check('ods09 : a file of several blocks', want in out, out[-300:])
out = b.cmd('cat dka0.0 /boot/link', timeout=300)
check('ods09 : a relative link', want in out, out[-300:])
out = b.cmd('ls dka0.0 /way')
check('ods09 : an absolute link to a directory', names(out) == ['text'], out)
out = b.cmd('ls dka0.0 /boot/../boot/./deep')
check('ods09 : . and ..', names(out) == ['text'], out)
out = b.cmd('cat dka0.0 /boot/sparse', timeout=300)
check('ods09 : a sparse file', 'begin\n' in out and 'end\n' in out and out.count('.') > 12000, repr(out[:80]))
out = b.cmd('cat dka0.0 /boot/empty')
check('ods09 : an empty file', out.strip().split('\n') == ['cat dka0.0 /boot/empty', '>>>'], repr(out))
out = b.cmd('ls dka0.0 /many', timeout=300)
check('ods09 : an indexed directory', names(out) == many, out[-400:])
out = b.cmd('cat dka0.0 /many/' + many[149])
check('ods09 : a name in an indexed directory', 'the kernel' in out, out)
check('ods09 : a loop of links', '/loop: not found' in b.cmd('ls dka0.0 /loop'))
check('ods09 : not found', '/boot/nothing: not found' in b.cmd('cat dka0.0 /boot/nothing'))
check('ods09 : names with their case', '/BOOT: not found' in b.cmd('ls dka0.0 /BOOT'))
check('cat of a directory', '/boot: not a file' in b.cmd('cat dka0.0 /boot'))

out = b.cmd('ls dka0.0 /ver', timeout=300)
check('ods09 : one line by name, whatever the versions', names(out) == ['file-with-many-versions'], out[-400:])
out = b.cmd('cat dka0.0 /ver/file-with-many-versions', timeout=300)
check('ods09 : the latest version', 'version 200\n' in out, out)

out = b.cmd('cat dka0.3 /frag', timeout=300)
check('ods09 : a file with an extension header', re.search("extension +1", extensions) is not None
      and fragments.decode() in out, extensions + out[-300:])

# ------------------------------------------------------------------ FAT
for device, kind in (('dka0.1', 'fat16'), ('dka0.2', 'fat32'), ('dka1', 'fat16, whole disk')):
    out = b.cmd('ls %s' % device)
    check('%s : the root' % kind, names(out) == ['boot'], out)
    out = b.cmd('ls %s /boot' % device, timeout=300)
    check('%s : long and short names' % kind,
          names(out) == sorted(['A directory with a long name', 'VMUNIX', 'empty'] + many[:40]), out)
    out = b.cmd('cat %s /BOOT/vmunix' % device)
    check('%s : cat, without case' % kind, '\nthe kernel\n>>> ' in out, out)
    out = b.cmd('cat %s "/boot/A directory with a long name/Some text.txt"' % device, timeout=300)
    check('%s : a name with spaces' % kind, want in out, out[-300:])

# ------------------------------------------------------------------ the default device, errors, damage
b.cmd('set bootdef_dev dka0.0')
out = b.cmd('ls /boot')
check('ls of bootdef_dev', 'vmunix' in out, out)
out = b.cmd('ls')
check('ls alone', 'boot' in names(out), out)
check('no such partition', 'dka0.7: no such partition' in b.cmd('ls dka0.7'))
check('no drive', 'cda1: no drive' in b.cmd('ls cda1'))
check('a wrong device', 'xyz: not a disk' in b.cmd('ls xyz /'))
out = b.cmd('ls dka3.0 /boot')
check('ods09 : the copy of the home block', 'taken from its copy' in out and 'vmunix' in out, out)
out = b.cmd('ls dka3.1 /boot')
check('ods09 : a damaged directory is refused', 'vmunix' not in out and ('cannot be read' in out or 'not found' in out), out)

# ------------------------------------------------------------------ flash : the other NOR
b.cmd('set boot_file /kept/by/both')
out = b.cmd('flash dka2 /broken.img')
check('flash : a damaged image', 'bad CRC of the image ; nothing written' in out, out)
out = b.cmd('flash dka2 /srm_a.img')
check('flash : the image of the running chip', 'for the NOR A, the one which runs' in out, out)
out = b.cmd('flash dka2 /boot/VMUNIX')
check('flash : not a console', 'not the file of a console' in out, out)
out = b.cmd('flash dka2 /srm_b.img', what=b'(y/n) ? ', timeout=600)
check('flash : the question', 'NOR B now : no console' in out and 'SRM console' in out, out)
out = b.cmd('n')
check('flash : refused by the user', 'nothing written' in out and 'erasing' not in out, out)
b.cmd('flash dka2 /srm_b.img', what=b'(y/n) ? ', timeout=600)
out = b.cmd('y', timeout=900)
check('flash : written', 'NOR B written, generation 1' in out, out)
b.send(b'monitor\r')
b.expect(b'63F09> ')
b.send(b'reset\r')
check('flash : the new console starts', b.console() and b'(NOR B)' in b.log[b.log.rfind(b'(2 s)'):], repr(b.log[-600:]))
check('flash : the other console has the same variables', '/kept/by/both' in b.cmd('show boot_file'))
out = b.cmd('flash dka2 /srm_a.img', what=b'(y/n) ? ', timeout=600)
check('flash : from B, the chip A', 'NOR A now : SRM console' in out and 'generation 0' in out, out)
out = b.cmd('y', timeout=900)
check('flash : A written', 'NOR A written, generation 2' in out, out)
b.stop()

print('%d checks, %d failed' % (checks, bad))
sys.exit(1 if bad else 0)
