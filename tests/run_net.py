#!/usr/bin/env python3
"""run_net.py [-v] : boot of the SRM console from the network, on SIMH : the NAT of the simulator gives the DHCP and TFTP servers.

  Copyright (C) 2026 Dr. BERTRAND Joël, Claude
"""
import os, re, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
# the board of run_srm.py, without its checks
source = open(os.path.join(HERE, 'run_srm.py'), encoding='utf-8').read()
exec(source[:source.index('def disk_image')])

CROSS = os.environ.get('CROSS') or os.path.expanduser('~/cvs/gcc/build/bin/m6809-unknown-elf-')

served = path('tftp')
os.makedirs(served)


def put(name, content):
    open(os.path.join(served, name), 'wb').write(content)


def build(name, address):
    subprocess.run([CROSS + 'gcc', '-m63f09hf', '-Os', '-ffreestanding', '-nostdlib', '-I' + os.path.join(ROOT, 'srm', 'src'),
                    '-Wl,-Ttext=0x%x' % address, '-Wl,-e,_start', os.path.join(HERE, 'kernel', 'start.s'),
                    os.path.join(HERE, 'kernel', 'kernel.c'), '-lc', '-lgcc', '-o', path(name)], check=True)
    return open(path(name), 'rb').read()


def weigh(content):
    s = 0
    for c in content:
        s = (s * 31 + c) & 0xFFFFFFFF
    return s


initrd = bytes((i * 7 + i // 253) & 0xFF for i in range(1500000))      # more than 1000 blocks
put('kernel', build('kernel', 0x01000000))
put('initrd.img', initrd)
put('multiboot', b'kernel kernel console=acia0\nmodule initrd.img\n')
put('exact', b'x' * (2 * 1432))                                        # a whole number of blocks
put('small', b'a text of the server\n')

open(path('mram.bin'), 'wb').write(b'\xff' * 0x8000)
ETH = 'attach eth nat:tftp=%s,bootfile=multiboot\n' % served
GETH = 'attach geth nat:tftp=%s,bootfile=kernel\n' % served


def value(out, name):
    m = re.search(r'^%s=(?:\[(.*)\]|([0-9a-f]{8}))$' % name, out, re.M)
    return None if not m else m.group(1) if m.group(1) is not None else int(m.group(2), 16)


MACS = ['set ethaddr_soc 02:11:22:33:44:55', 'set ethaddr_cmp 02:11:22:33:44:66']


def session(settings, commands, what=b'>>> ', macs=MACS):
    """a new board (MRAM erased), the commands, what the last one printed"""
    open(path('mram.bin'), 'wb').write(b'\xff' * 0x8000)
    b = Board(settings)
    b.console()
    for c in macs + commands[:-1]:
        b.cmd(c)
    out = b.cmd(commands[-1], what=what, timeout=300)
    b.stop()
    return out


# ------------------------------------------------------------------ the SoC interface
out = session(ETH, ['boot ewa0'], macs=[])
check('no MAC address is said', 'set ethaddr_soc' in out, out)

out = session(ETH, ['show device'])
check('show device lists the interfaces', re.search(r'ewa0 +02:11:22:33:44:55 +Ethernet SoC', out) is not None, out)

out = session(ETH, ['cat ewa0 small'])
check('DHCP and a file of the server', 'address 10.0.2.15, server 10.0.2.2' in out and 'a text of the server' in out, out)

out = session(ETH, ['cat ewa0 exact'])
check('a whole number of blocks', 'exact: 2864 bytes' in out, out[:400])

out = session(ETH, ['cat ewa0 nothing'])
check('a file the server has not', 'nothing' in out and 'not found' in out, out)

out = session(ETH, ['ls ewa0'])
check('a server cannot be listed', 'cannot be listed' in out, out)

out = session(ETH, ['boot ewa0'], what=b'END\r\n')
check('boot : the file the server names', 'file multiboot (the server)' in out and 'KERNEL' in out, out)
check('multiboot : the module is there', value(out, 'module_count') == 1 or 'module initrd.img' in out, out)
check('the module is whole', ('%08x' % weigh(initrd)) in out, out)
check('device and file given to the system', value(out, 'device') == 'ewa0' and value(out, 'file') == 'multiboot', out)

out = session(ETH, ['set boot_file /boot/disk', 'set net_file kernel', 'boot ewa0'], what=b'END\r\n')
check('net_file before the server, not boot_file', 'file kernel (net_file)' in out and 'KERNEL' in out, out)

out = session(ETH, ['set net_file nothing', 'boot ewa0 -file kernel'], what=b'END\r\n')
check('the command before net_file', 'KERNEL' in out, out)

fixed = ['set net_mode static', 'set net_addr 10.0.2.20', 'set net_server 10.0.2.2']
out = session(ETH, fixed + ['boot ewa0 -file kernel'], what=b'END\r\n')
check('a fixed address', 'address 10.0.2.20' in out and 'KERNEL' in out, out)

out = session(ETH, ['set net_mode static', 'set net_addr 10.0.2.20', 'boot ewa0 -file kernel'])
check('a fixed address needs a server', 'set net_server' in out, out)

out = session(ETH, ['set net_addr 10.0.2'])
check('a wrong address is refused', 'an IPv4 address' in out, out)

for mask in ('255.0.255.0', '0.0.0.0', '255.255.255.255', '255.255.255.254'):
    out = session(ETH, ['set net_mask ' + mask])
    check('mask %s is refused' % mask, 'ones then zeros' in out, out)

for address in ('0.0.0.0', '127.0.0.1', '224.0.0.1', '255.255.255.255'):
    out = session(ETH, ['set net_addr ' + address])
    check('address %s is refused' % address, 'not the address of a host' in out, out)

out = session(ETH, ['set net_mask 255.255.240.0', 'show net_mask'])
check('a good mask is kept', '255.255.240.0' in out, out)

out = session(ETH, ['set net_mode static', 'set net_addr 10.0.2.255', 'set net_server 10.0.2.2', 'boot ewa0 -file kernel'])
check('the broadcast address of the network', 'not the address of a host of this network' in out, out)

out = session(ETH, fixed + ['boot ewa0 -file kernel'], what=b'END\r\n')
check('the mask taken by default is said', '255.255.255.0 is taken' in out and 'KERNEL' in out, out)

out = session(ETH, fixed + ['set net_mask 255.255.255.0', 'set net_gateway 10.0.3.1', 'boot ewa0 -file kernel'],
              what=b'END\r\n')
check('a gateway of another network is ignored', 'gateway 10.0.3.1 is not on this network' in out and 'KERNEL' in out, out)

out = session('', ['set ethaddr_soc 02:ab:cd:ef:0a:0b', 'show ethaddr_soc'], macs=[])
check('a MAC address is shown in capitals', '02:AB:CD:EF:0A:0B' in out, out)

out = session('', ['set net_mode static', 'set net_addr 10.0.2.20', 'set net_server 10.0.2.2', 'boot ewa0 -file kernel'])
check('nobody answers', 'no answer of 10.0.2.2' in out, out[-400:])

# ------------------------------------------------------------------ the companion interface
out = session(GETH, ['boot ewb0'], what=b'END\r\n')
check('boot from the companion interface', 'file kernel (the server)' in out and 'KERNEL' in out, out)

out = session(GETH, ['cat ewb0 exact'])
check('the rings are used several times', 'exact: 2864 bytes' in out, out[:400])

print('%d checks, %d failed' % (checks, bad))
sys.exit(1 if bad else 0)
