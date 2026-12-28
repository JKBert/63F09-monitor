# SRM console of the 63F09 : one image for each NOR chip
VERSION := $(shell sed -n 's/^\#define VERSION *"\(.*\)"/\1/p' src/srm.h)
BIN ?= $(HOME)/cvs/gcc/build/bin
CC   = $(BIN)/m6809-unknown-elf-gcc
AS   = $(BIN)/m6809-unknown-elf-as
OC   = $(BIN)/m6809-unknown-elf-objcopy
# char is unsigned : the console works in Latin-1
CFLAGS = -Ibuild -m63f09hf -Os -ffreestanding -funsigned-char -fomit-frame-pointer -Wall -Wextra
OBJS = $(addprefix build/,crt0.o main.o io.o nvram.o rtc.o mem.o dev.o gfx.o kbd.o serial.o banner.o fs.o ods09.o fat.o flash.o boot.o ether.o net.o iso.o ahci.o usb.o iommu.o hwtable.o)

all: build/srm_a.img build/srm_b.img

build/logo.h: logo.png ../tools/mklogo.py
	@mkdir -p build
	python3 ../tools/mklogo.py logo.png $@

build/gfx.o: build/logo.h

build/%.o: src/%.c src/srm.h src/fs.h src/boot.h src/net.h src/hwtable.h
	@mkdir -p build
	$(CC) $(CFLAGS) -c $< -o $@

build/crt0.o: src/crt0.s
	@mkdir -p build
	$(AS) -m63f09 $< -o $@

build/srm_a.img: BASE = 0x80000040
build/srm_b.img: BASE = 0x80080040
build/srm_%.img: $(OBJS) console.ld ../tools/mkconsole.py
	$(CC) -m63f09hf -nostdlib -T console.ld -Wl,--defsym,BASE=$(BASE) $(OBJS) -lc -lgcc -o build/srm_$*.elf
	$(OC) -O binary build/srm_$*.elf build/srm_$*.bin
	python3 ../tools/mkconsole.py -a $(BASE) -l "SRM console $(VERSION)" build/srm_$*.bin $@

# the NOR with the console A, for srm_720p.ini (the monitor is built by the Makefile above)
run: all
	$(MAKE) -C .. build/monitor.elf
	python3 ../tools/mkspd.py 4096 build/spd.bin
	python3 -c "d = open('build/srm_a.img', 'rb').read(); open('build/nor.bin', 'wb').write(d + bytes([255]) * (0x100000 - len(d)))"
	test -f mram.bin || python3 -c "open('mram.bin', 'wb').write(bytes([255]) * 0x8000)"
	$(HOME)/cvs/gcc/github/simh/BIN/m63f09 srm_720p.ini

test: all
	$(MAKE) -C .. build/monitor.elf
	python3 ../tests/run_srm.py

clean:
	rm -rf build
