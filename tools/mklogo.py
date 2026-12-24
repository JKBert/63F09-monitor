#!/usr/bin/env python3
"""mklogo.py logo.png logo.h : the logo of the banner (PNG, 8 bits, grey with alpha) laid on white, as runs (length, grey).

  Copyright (C) 2026 Dr. BERTRAND Joël, Claude
"""
import struct, sys, zlib

d = open(sys.argv[1], 'rb').read()
p, data = 8, b''
while p < len(d):
    n, t = struct.unpack('>I4s', d[p:p + 8])
    if t == b'IHDR':
        w, h, depth, kind, _, _, interlace = struct.unpack('>IIBBBBB', d[p + 8:p + 21])
    if t == b'IDAT':
        data += d[p + 8:p + 8 + n]
    p += 12 + n
if (depth, kind, interlace) != (8, 4, 0):
    sys.exit('mklogo: a grey PNG with alpha, 8 bits, not interlaced')
raw, prev, pixels = zlib.decompress(data), bytes(2 * w), []
for y in range(h):
    f = raw[y * (2 * w + 1)]
    line = bytearray(raw[y * (2 * w + 1) + 1:(y + 1) * (2 * w + 1)])
    for i in range(len(line)):
        a = line[i - 2] if i >= 2 else 0
        b = prev[i]
        c = prev[i - 2] if i >= 2 else 0
        if f == 4:
            pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
            line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        else:
            line[i] = (line[i] + (0, a, b, (a + b) // 2)[f]) & 255
    prev = line
    pixels += [(line[2 * x] * line[2 * x + 1] + 255 * (255 - line[2 * x + 1]) + 127) // 255 for x in range(w)]
runs = []
for v in pixels:
    if runs and runs[-1][1] == v and runs[-1][0] < 255:
        runs[-1][0] += 1
    else:
        runs.append([1, v])
with open(sys.argv[2], 'w') as out:
    out.write('/* made by mklogo.py from %s */\n#define LOGO_WIDTH %d\n#define LOGO_HEIGHT %d\n\nstatic const uint8_t logo_runs[%d][2] =\n{\n'
              % (sys.argv[1].split('/')[-1], w, h, len(runs)))
    for i in range(0, len(runs), 8):
        out.write('    ' + ' '.join('{ %d, %d },' % tuple(r) for r in runs[i:i + 8]) + '\n')
    out.write('};\n')
