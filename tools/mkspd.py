#!/usr/bin/env python3
"""mkspd.py MB file : the first bytes of the SPD of a DDR4 module of MB megabytes (one rank, 8 chips of 8 bits), for the EEPROM of the simulator
(SET TWI EEPROM=50, EEPROMFILE=file), with SET COMP MEM=MB.

  Copyright (C) 2026 Dr. BERTRAND Joël, Claude
"""
import sys

DIE = [32, 64, 128, 256, 512, 1024, 2048, 4096]         # MB, byte 4 of the SPD
mb = int(sys.argv[1])
if mb % 8 or mb // 8 not in DIE:
    sys.exit('mkspd: 256, 512, 1024, 2048, 4096, 8192, 16384 or 32768 MB')
spd = bytearray(256)
spd[:14] = (0x23, 0x11, 0x0C, 0x02, DIE.index(mb // 8), 0x21, 0x00, 0x08, 0x00, 0x00, 0x00, 0x03, 0x01, 0x03)
open(sys.argv[2], 'wb').write(spd)
