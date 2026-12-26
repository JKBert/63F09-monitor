# 63F09-monitor

- `src/` : the monitor, in the internal ROM of the SoC.
- `srm/` : the SRM console, in the NOR, started by the monitor (`make -C srm run` : on SIMH, screen of 1280 x 720).
  `ls` and `cat` read ODS/09, FAT16, FAT32 and ISO9660 (Rock Ridge), whole disk or partition (GPT, MBR). The tests need
  the ODS/09 tools (`~/cvs/gcc/ods09/build`), `mkfs.fat`, mtools and `xorriso`.
- `tests/` : the tests (`make test`) ; `tests/testcon/` : a small console for those of the monitor.

`flash [from-device] file` writes the other NOR with a console file (`srm_a.img` or `srm_b.img`, linked for that chip). On SIMH
it needs `set amc norchips=2`.

## SRM console : devices

| name | what |
|---|---|
| `dka0` to `dka3`, `cda0` to `cda3` | disks and CD or DVD drives on the SATA of the companion (number : the port) |
| `dkb0` to `dkb7`, `cdb0` to `cdb7` | the same on an AHCI card under the PCIe (no PCIe switch yet) |
| `dku0` to `dku8` | mass storages on the USB (number : the port of the hub ; 0 : on the root port) |
| `ewa0`, `ewb0` | Ethernet of the SoC (100 Mbit/s), of the companion (1 Gbit/s) |

A partition is `dka0.0`. A boot keyboard on the USB works as the PS/2 one (no automatic repeat). In a halted console, the
USB controller of the stopped system is borrowed without any reset for the keyboard and the disks, and given back at
`continue` as it was. A halted system must have no command of a USB disk in progress, and does the reset recovery of its
USB disks after `continue` (`boot.h`) : those which the console has read have new data toggles.

Network : DHCP, or `set net_mode static` with `net_addr`, `net_mask`, `net_gateway`, `net_server`. The file is the one of the
command (`-file`), else `net_file`, else the one the server names. `ls` does not exist there, `cat` and `boot` do. IPv4 only.

The console trusts nothing which it reads : disks, packets, descriptors of devices. No DMA master is left running when it
gives the machine to a system or to the monitor. No signature is checked : who serves the network or the disk chooses what
is booted.

`set keyboard` chooses the layout of both keyboards : `us`, `uk`, `fr`, `be`, `de`, `ch` (Swiss German), `es`, `it`.
The console is in ASCII : the accented letters give nothing and the dead keys give their character at once.

## SRM console : boot

`boot [device] [-file path] [-flags f]` ; without arguments : `bootdef_dev`, `boot_file`, `boot_osflags`. The file is a kernel
(ELF32 of the 63F09), or a text which names one kernel and up to 16 modules, on the same volume :

    # comment
    kernel /boot/kernel     console=acia0 root=dka0.0
    module /boot/initrd.img
    module "/boot/servers/the root one" -x

The segments go to the addresses of the ELF (DDR4), the modules after them on 4 KiB boundaries. The buffers of the console are
the 4 MiB at the top of the memory which the CPU reaches (at 2 MiB when its size is unknown) : nothing is loaded there. The
kernel starts with every interrupt masked, Q = `$63F09B00`, X = the information block of `srm/src/boot.h`.

The information block is the HWRPB of the machine : memory and reserved regions, processors, peripherals, screen, MAC
addresses. The booted system has its own drivers and needs no service of the console. It may give the machine back with the
`halt` address of the HWRPB (`continue` returns), and start its other cores through `smp_start` (monitor version 3, which
parks the cores other than 0). The conditions are written in `boot.h`.

`set auto_action boot` : at each start the console boots after `boot_delay` seconds (0 to 600, 5 by default : the time
the disks need to start), unless Ctrl-C is typed before.

## SRM console : still to do

- **DDR4 geometry** (not needed yet, not to be forgotten) : the memory controller of the companion is built for one geometry. The
  console will have to read the SPD (ranks, width of the chips) and reload the FPGA with the image which fits (63F73) before any
  use of the DDR4. Today it only takes the size from the SPD.
- PCIe switches (only a card directly under the root port is seen), NVMe.
- ext2/3/4 and FFS.
- Trials on the real board : all of the above was tried on SIMH only.
