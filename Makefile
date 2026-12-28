# ROM monitor of the 63F09 SoC
BIN ?= $(HOME)/cvs/gcc/build/bin
AS   = $(BIN)/m6809-unknown-elf-as
LD   = $(BIN)/m6809-unknown-elf-ld

OC   = $(BIN)/m6809-unknown-elf-objcopy
CC   = $(BIN)/m6809-unknown-elf-gcc
CFLAGS = -m63f09hf -Os -ffreestanding -fomit-frame-pointer -Wall -Wextra

all: build/monitor.elf build/testcon_a.img build/testcon_b.img srm

# the SRM console, in its directory
srm:
	$(MAKE) -C srm

.PHONY: all srm test clean

build/crt0.o: tests/testcon/crt0.s
	mkdir -p build
	$(AS) -m63f09 $< -o $@

build/testcon.o: tests/testcon/testcon.c srm/src/gallant.h srm/src/video_modes.h
	mkdir -p build
	$(CC) $(CFLAGS) -Isrm/src -c $< -o $@

# the same objects, linked for each NOR chip
build/testcon_a.img: BASE = 0x80000040
build/testcon_b.img: BASE = 0x80080040
build/testcon_%.img: build/crt0.o build/testcon.o tests/testcon/console.ld tools/mkconsole.py
	$(CC) -m63f09hf -nostdlib -T tests/testcon/console.ld -Wl,--defsym,BASE=$(BASE) build/crt0.o build/testcon.o -lgcc -o build/testcon_$*.elf
	$(OC) -O binary build/testcon_$*.elf build/testcon_$*.bin
	python3 tools/mkconsole.py -a $(BASE) -l "test console" build/testcon_$*.bin $@

# the table of the hardware, at the address which $FFFFFFB8 gives
build/hwtable.o: tools/mkhwtable.py
	mkdir -p build
	python3 tools/mkhwtable.py build/hwtable.s
	$(AS) -m63f09 build/hwtable.s -o $@

build/monitor.elf: src/monitor.s src/nor.s src/xfer.s src/settings.s src/cp.s src/spd.s build/hwtable.o
	mkdir -p build
	$(AS) -m63f09 -I src $< -o build/monitor.o
	$(LD) -m m6809soc -n -Map build/monitor.map --section-start=.hwptr=0xFFFFFFB8 build/monitor.o build/hwtable.o -o $@

test: all
	python3 tests/run_monitor.py
	python3 tests/run_nor_monitor.py
	python3 tests/run_console.py
	python3 tests/run_settings.py
	python3 tests/run_cp.py
	python3 tests/run_spd.py
	python3 tests/run_hwtable.py
	python3 tests/run_video.py
	python3 tests/run_return.py
	python3 tests/run_srm.py
	python3 tests/run_fs.py
	python3 tests/run_boot.py
	python3 tests/run_net.py
	python3 tests/run_cd.py
	python3 tests/run_ahci.py
	python3 tests/run_usb.py

clean:
	rm -rf build srm/build
