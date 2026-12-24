# 63F09-monitor

- `src/` : the monitor, in the internal ROM of the SoC.
- `srm/` : the SRM console, in the NOR, started by the monitor (`make -C srm run` : on SIMH, screen of 1280 x 720).
  `ls` and `cat` read ODS/09, FAT16 and FAT32, whole disk or partition (GPT, MBR) ; `tests/run_fs.py` needs the ODS/09
  tools (`~/cvs/gcc/ods09/build`), `mkfs.fat` and mtools.
- `tests/` : the tests (`make test`) ; `tests/testcon/` : a small console for those of the monitor.

`flash [from-device] file` writes the other NOR with a console file (`srm_a.img` or `srm_b.img`, linked for that chip). On SIMH
it needs `set amc norchips=2`.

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

`set auto_action boot` : at each start the console boots after 5 seconds, unless Ctrl-C is typed.

## SRM console : still to do

- **DDR4 geometry** (not needed yet, not to be forgotten) : the memory controller of the companion is built for one geometry. The
  console will have to read the SPD (ranks, width of the chips) and reload the FPGA with the image which fits (63F73) before any
  use of the DDR4. Today it only takes the size from the SPD.
- `boot` from the network (TFTP ; the device names and the way to give the addresses are to be decided).
