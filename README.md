# 63F09-monitor

- `src/` : the monitor, in the internal ROM of the SoC.
- `srm/` : the SRM console, in the NOR, started by the monitor (`make -C srm run` : on SIMH, screen of 1280 x 720).
  `ls` and `cat` read ODS/09, FAT16 and FAT32, whole disk or partition (GPT, MBR) ; `tests/run_fs.py` needs the ODS/09
  tools (`~/cvs/gcc/ods09/build`), `mkfs.fat` and mtools.
- `tests/` : the tests (`make test`) ; `tests/testcon/` : a small console for those of the monitor.

## SRM console : still to do

- **DDR4 geometry** (not needed yet, not to be forgotten) : the memory controller of the companion is built for one geometry. The
  console will have to read the SPD (ranks, width of the chips) and reload the FPGA with the image which fits (63F73) before any
  use of the DDR4. Today it only takes the size from the SPD.
- A command to flash the other NOR.
