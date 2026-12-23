#!/bin/sh
# sim.sh : the monitor on the SIMH simulator m63f09, the test console in the NOR A, the companion enabled.
# Copyright (C) 2026 Dr. BERTRAND Joël, Claude
# Every path comes from the place of this script : it also works through a mount of the development machine (sshfs).
ROOT=$(cd "$(dirname "$0")/.." && pwd -P)
SIM=${M63F09:-$ROOT/../simh/BIN/m63f09}
NOR=$ROOT/build/nor.bin

# rebuilt only where the toolchain is (the development machine)
BIN=$ROOT/../../build/bin
if "$BIN/m6809-unknown-elf-gcc" --version > /dev/null 2>&1
then
    make -C "$ROOT" -s BIN="$BIN" || exit 1
fi
# a fresh NOR of 1 MiB, blank but the console A
head -c 1048576 /dev/zero | tr '\0' '\377' > "$NOR"
dd if="$ROOT/build/testcon_a.img" of="$NOR" conv=notrunc status=none

cat > "$ROOT/build/sim.ini" <<EOF
set cpu extbase=F00000000
set cpu extmem=16
set amc nor=F80000000:100000
set amc norfile=$NOR
set spi mramfile=$ROOT/build/mram.bin
set comp enable
load $ROOT/build/monitor.elf
reset
boot cpu
EOF
exec "$SIM" "$ROOT/build/sim.ini"
