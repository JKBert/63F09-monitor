#!/usr/bin/env python3
"""run_boot.py [-v] : boot of the SRM console on SIMH : a test kernel (tests/kernel) alone, then with modules, from ODS/09 and FAT ;
what the kernel receives ; the refusals.

  Copyright (C) 2026 Dr. BERTRAND Joël, Claude
"""
import os, re, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
# the board of run_srm.py, without its checks
source = open(os.path.join(HERE, 'run_srm.py'), encoding='utf-8').read()
exec(source[:source.index('def disk_image')])

TOOLS = os.environ.get('ODS09_TOOLS') or os.path.expanduser('~/cvs/gcc/ods09/build')
CROSS = os.environ.get('CROSS') or os.path.expanduser('~/cvs/gcc/build/bin/m6809-unknown-elf-')


def run(*args):
    return subprocess.run(args, check=True, capture_output=True, env=dict(os.environ, MTOOLS_SKIP_CHECK='1')).stdout


def data(name, content):
    open(path(name), 'wb').write(content)
    return path(name)


def build(name, address):
    run(CROSS + 'gcc', '-m63f09hf', '-Os', '-ffreestanding', '-nostdlib', '-I' + os.path.join(ROOT, 'srm', 'src'),
        '-Wl,-Ttext=0x%x' % address, '-Wl,-e,_start', os.path.join(HERE, 'kernel', 'start.s'),
        os.path.join(HERE, 'kernel', 'kernel.c'), '-lc', '-lgcc', '-o', path(name))
    return path(name)


def weigh(content):
    s = 0
    for c in content:
        s = (s * 31 + c) & 0xFFFFFFFF
    return s


kernel = build('kernel', 0x01000000)
rom = build('kernel.rom', 0x80000000)                  # not in the DDR4
initrd = bytes((i * 7 + i // 253) & 0xFF for i in range(20000))
server = b'a small server\n'
config = (b'# the list of the files\n\nkernel /boot/kernel console=acia0 root=dka0.0\r\nmodule /boot/initrd.img\n'
          b'module "/boot/a server" -x 2\n')

ods = data('ods.img', b'')
os.truncate(ods, 48 << 20)
run(TOOLS + '/mkfs.ods09', '-q', ods)
run(TOOLS + '/ods09tool', 'mkdir', ods, '/boot')
for name, content in (('/boot/kernel', open(kernel, 'rb').read()), ('/boot/initrd.img', initrd), ('/boot/a server', server),
                      ('/boot/multiboot', config), ('/boot/kernel.rom', open(rom, 'rb').read()),
                      ('/boot/lost', b'kernel /boot/kernel\nmodule /boot/nothing\n'),
                      ('/boot/wrong', b'kernal /boot/kernel\n'), ('/boot/not-elf', b'kernel /boot/a.txt\n'),
                      ('/boot/a.txt', b'just a text, long enough to be taken for a header of an ELF file\n')):
    run(TOOLS + '/ods09tool', 'put', ods, data('one', content), name)

# the longest list : 16 modules with their arguments, close to the 4095 bytes of the text
long_args = ['%02d-' % i + 'x' * 220 for i in range(16)]
full = 'kernel /boot/kernel\n' + ''.join('module /boot/a.txt %s\n' % a for a in long_args)
assert 3800 < len(full) <= 4095
run(TOOLS + '/ods09tool', 'put', ods, data('one', full.encode()), '/boot/full')

fat = data('fat.img', b'')
os.truncate(fat, 16 << 20)
run('/sbin/mkfs.fat', '-F', '16', '-s', '4', fat)
run('mcopy', '-i', fat, kernel, '::/vmunix')

open(path('mram.bin'), 'wb').write(b'\xff' * 0x8000)
drives = 'attach sata0 %s\nattach sata1 %s\n' % (ods, fat)


def booted(settings, command):
    """a new board, the variables, then boot : what is printed until the end of the kernel"""
    b = Board(drives + settings)
    b.console()
    for c in command[:-1]:
        b.cmd(c)
    out = b.cmd(command[-1], what=b'END\r\n', timeout=300)
    b.stop()
    return out


def value(out, name):
    m = re.search(r'^%s=(?:\[(.*)\]|([0-9a-f]{8}))$' % name, out, re.M)
    return None if not m else m.group(1) if m.group(1) is not None else int(m.group(2), 16)


# ------------------------------------------------------------------ a kernel alone
out = booted('', ['set bootdef_dev dka0', 'set boot_file /boot/kernel', 'set boot_osflags -s', 'boot'])
check('a kernel alone starts', 'KERNEL' in out and 'END' in out, out)
check('magic in Q and in the block', value(out, 'magic') == 0x63F09B00 and value(out, 'binfo') == 0x63F09B00
      and value(out, 'version') == 4, out)
check('IRQ and FIRQ masked', (value(out, 'cc') or 0) & 0x50 == 0x50, out)
check('data and bss of the kernel', value(out, 'data') == 'data' and value(out, 'bss') == 0, out)
check('the variables', value(out, 'osflags') == '-s' and value(out, 'device') == 'dka0'
      and value(out, 'file') == '/boot/kernel' and value(out, 'cmdline') == '' and value(out, 'modules') == 0, out)
check('the machine', value(out, 'mhz') == 100 and value(out, 'cpus') == 2 and value(out, 'console') == 0, out)
entries = [[int(x, 16) for x in m] for m in re.findall(r'^entry (\w{8}) (\w{8}) (\w{8}) (\w{8}) (\w{8})\s*$', out, re.M)]
soc = [e for e in entries if e[1] >> 24 == 0]
companion = [e for e in entries if e[1] >> 24 == 1]
check('the table of the hardware', value(out, 'hwtmagic') == 0x48575431 and value(out, 'hwtcount') == len(entries)
      and value(out, 'hwtsize') == 24 + 32 * len(entries) and value(out, 'hwt') + value(out, 'hwtsize') <= value(out, 'free'),
      out)
check('its blocks of the SoC, the ACIA0 marked as the console', len(soc) == 18
      and [0x63F50001, 0x00000001, 0x0000000F, 0xFFFEE000, 0x01170000] in soc
      and [0x63F50001, 0x00010000, 0x0000000F, 0xFFFEE004, 0x01160000] in soc, out)
check('its slots of the companion', len(companion) >= 8
      and any(e[0] >> 12 == 0x63F71 and e[1] == 0x010F0000 and e[2] == 0xE and e[3] == 0x78000 for e in companion)
      and any(e[1] == 0x01090000 and e[4] == 0x02090000 for e in companion), out)
check('the places', value(out, 'start') <= 0x01000000 < value(out, 'end') <= value(out, 'info') < value(out, 'free'), out)

# another board, the same MRAM : the variables are there, and boot alone uses them
out = booted('', ['boot'])
check('the variables are kept in the MRAM', value(out, 'device') == 'dka0' and value(out, 'file') == '/boot/kernel'
      and value(out, 'osflags') == '-s', out)
kept = open(path('mram.bin'), 'rb').read()
check('in the place shared by the consoles', kept[0x200:0x204] == b'CNS1' and b'boot_file=/boot/kernel' in kept[0x200:0x400]
      and kept[0x1000:0x1004] != b'CNS1')

out = booted('', ['boot dka1 -file /vmunix -flags -a'])
check('from a FAT volume, by the arguments', value(out, 'device') == 'dka1' and value(out, 'osflags') == '-a', out)

# ------------------------------------------------------------------ with modules
out = booted('', ['boot dka0 /boot/multiboot'])
mods = re.findall(r'^module=([0-9a-f]{8})\nsize=([0-9a-f]{8})\nsum=([0-9a-f]{8})\nargs=\[(.*)\]$', out, re.M)
check('two modules', value(out, 'modules') == 2 and len(mods) == 2, out)
check('the command line', value(out, 'cmdline') == 'console=acia0 root=dka0.0', out)
if len(mods) == 2:
    check('the first module', int(mods[0][1], 16) == len(initrd) and int(mods[0][2], 16) == weigh(initrd)
          and mods[0][3] == '/boot/initrd.img', out)
    check('the second, its arguments', int(mods[1][1], 16) == len(server) and int(mods[1][2], 16) == weigh(server)
          and mods[1][3] == '/boot/a server -x 2', out)
    check('aligned, after the kernel', int(mods[0][0], 16) >= value(out, 'end') and int(mods[0][0], 16) % 4096 == 0
          and int(mods[1][0], 16) % 4096 == 0 and value(out, 'info') >= int(mods[1][0], 16) + len(server), out)

out = booted('', ['boot dka0 /boot/full'])
got = re.findall(r'^args=\[(.*)\]$', out, re.M)
check('the longest list : every argument of the 16 modules', value(out, 'modules') == 16
      and got == ['/boot/a.txt ' + a for a in long_args], out[-600:])

# ------------------------------------------------------------------ the HWRPB, the second core
out = booted('', ['boot dka0 /boot/multiboot -flags smp'])
check('HWRPB : halt, second cores', 0x80000040 <= value(out, 'halt') < 0x80080000 and value(out, 'smp') == 0xFFFCF3D4, out)
check('HWRPB : reserved regions', value(out, 'res0') == 0xFFFC0000 and value(out, 'res0size') == 0x10000
      and value(out, 'res1') == 0x00200000 and value(out, 'res1size') == 0x00400000, out)
check('HWRPB : slots, screen, NOR, MRAM', value(out, 'slot9') == 0x50513637 and (value(out, 'slot15') >> 16) == 0x63F7
      and value(out, 'frame') == 0 and value(out, 'nor') == 0x80000000 and value(out, 'mramvar') == 0x200, out)
check('the second core starts where the system says', value(out, 'core1') == 0x5A and value(out, 'core1x') == 1, out)

# ------------------------------------------------------------------ halt, then continue
b = Board(drives)
b.console()
out = b.cmd('boot dka0 /boot/kernel -flags halt', timeout=300)
check('halt : the console prompts', 'halted by the system (continue)' in out and out.rstrip().endswith('>>>'), out)
out = b.cmd('show boot_file')
check('halted : the commands work', 'boot_file' in out and '>>>' in out, out)
out = b.cmd('ls dka0 /boot')
check('halted : the disks are read', 'initrd.img' in out, out)
for c in ('boot', 'test mem quick', 'monitor'):
    check('halted : %s is refused' % c, 'a system is halted' in b.cmd(c))
out = b.cmd('continue', timeout=120)
check('continue : back to the system, registers kept', 'continuing' in out and value(out, 'lost') == 0, out)
check('a second halt', 'halted by the system' in out, out)
out = b.cmd('c', what=b'END\r\n', timeout=120)
check('a second continue', value(out, 'lost2') == 0 and 'RESUMED' in out, out)
b.stop()
b = Board(drives)
b.console()
check('continue without a system', 'no system is halted' in b.cmd('continue'))
b.stop()

# ------------------------------------------------------------------ halt with the second core at work : the console stops it
b = Board(drives)
b.console()
out = b.cmd('boot dka0 /boot/kernel -flags smp,halt', timeout=300)
at = value(out, 'countat') or 0
seen = [re.findall(r':\s*([0-9A-Fa-f]{2})\b', b.cmd('examine -b %x' % at)) for _ in range(3)]
check('halted : the second core is stopped', at != 0 and seen[0] != [] and seen[0] == seen[1] == seen[2], str(seen))
out = b.cmd('continue', timeout=120)
check('continue : the second core goes on', value(out, 'moves') == 1, out)
b.stop()

# ------------------------------------------------------------------ reboot asked by the system
b = Board(drives)
b.console()
out = b.cmd('boot dka0 /boot/kernel -flags reboot', what=b'REBOOT\r\n', timeout=300)
ok = b.expect(b'reboot asked by the system', 120) and b.expect(b'REBOOT\r\n', 300)
log = b.log.decode('latin-1')
check('reboot : the same system is booted again', ok and log.count('KERNEL') >= 2 and 'NOT REBOOTED' not in log, log[-800:])
b.stop()

# ------------------------------------------------------------------ with the memory known (SPD), from the screen variables
run('python3', os.path.join(ROOT, 'tools', 'mkspd.py'), '4096', path('spd.bin'))
out = booted('set comp mem=4096\nset twi eeprom=50\nset twi eepromfile=%s\n' % path('spd.bin'), ['boot dka0 /boot/multiboot'])
check('memory from the SPD', value(out, 'memory') == 4096 and value(out, 'modules') == 2, out)

# ------------------------------------------------------------------ auto_action boot
def started(settings=''):
    """a new board, from the reset to the announce of the automatic boot"""
    b = Board(drives + settings)
    b.expect(b'(2 s)')
    b.send(b'x')
    b.expect(b'63F09> ')
    b.send(b'boot\r')
    return b, b.expect(b'(Ctrl-C to stop)', 60)


b = Board(drives)
b.console()
for c in ('set bootdef_dev dka0', 'set boot_file /boot/multiboot', 'set auto_action boot'):
    b.cmd(c)
b.stop()
b, ok = started()
check('auto_action boot : announced', ok, repr(b.log[-300:]))
ok = b.expect(b'END\r\n', 300)
check('auto_action boot : the kernel starts by itself', ok and b'module /boot/initrd.img' in b.log, repr(b.log[-300:]))
b.stop()
b, ok = started()
b.send(b'\x03')
ok = b.expect(b'>>> ', 60)
check('auto_action boot : Ctrl-C stops it', ok and b'stopped' in b.log and b'starting' not in b.log, repr(b.log[-300:]))
b.cmd('set boot_file /boot/nothing')
b.stop()
b, ok = started()
ok = b.expect(b'>>> ', 120)
check('auto_action boot : a failure gives the prompt', ok and b'/boot/nothing: not found' in b.log, repr(b.log[-300:]))
b.cmd('set auto_action wait')
b.stop()

# boot_delay : refused out of its range, then announced and obeyed
b = Board(drives)
b.console()
for wrong in ('601', '-1', 'x', '0005', '99999999999'):
    check('boot_delay %s refused' % wrong, '0 to 600 seconds' in b.cmd('set boot_delay ' + wrong), wrong)
for c in ('set boot_delay 2', 'set boot_file /boot/nothing', 'set auto_action boot'):
    b.cmd(c)
b.stop()
b = Board(drives)
b.console()
check('boot_delay kept', 'boot in 2 s' in b.log.decode('latin-1'), repr(b.log[-300:]))
b.cmd('set auto_action wait')
b.cmd('set boot_delay 5')
b.stop()

# ------------------------------------------------------------------ the refusals : the console stays
b = Board(drives)
b.console()
for what, command, want in (('no file', 'boot dka0 /boot/nothing', '/boot/nothing: not found'),
                            ('a module missing', 'boot dka0 /boot/lost', '/boot/nothing: not found'),
                            ('a wrong line', 'boot dka0 /boot/wrong', 'a line is not'),
                            ('not an ELF', 'boot dka0 /boot/not-elf', 'not an executable ELF'),
                            ('a kernel outside the DDR4', 'boot dka0 /boot/kernel.rom', 'outside the DDR4'),
                            ('no such disk', 'boot dka3 /boot/kernel', 'dka3: no disk')):
    out = b.cmd(command, timeout=300)
    check('refused : %s' % what, want in out and 'starting' not in out and out.rstrip().endswith('>>>'), out)
b.cmd('set boot_file ""')
check('refused : no file named', 'no file' in b.cmd('boot'))
b.stop()

print('%d checks, %d failed' % (checks, bad))
sys.exit(1 if bad else 0)
