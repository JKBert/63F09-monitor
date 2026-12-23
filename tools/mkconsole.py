#!/usr/bin/env python3
"""mkconsole.py [-l label] [-a address] image.bin console.img : the file of a console, header then image (SPEC_MONITEUR.md, 4.2).

  Copyright (C) 2026 Dr. BERTRAND Joël, Claude
"""
import argparse, struct, sys, zlib

MAX = 0x80000 - 64


def make(image, label=b'', generation=0, address=0):
    """address : where the image is linked to run ; 0 : anywhere."""
    if len(image) > MAX:
        raise ValueError('image of %d bytes, %d at most' % (len(image), MAX))
    head = struct.pack('>8s6I28s', b'63F09CON', 1, generation, len(image), zlib.crc32(image), address, 1, label[:28])
    return head + struct.pack('>I', zlib.crc32(head)) + image


if __name__ == '__main__':
    a = argparse.ArgumentParser()
    a.add_argument('-l', '--label', default='')
    a.add_argument('-a', '--address', type=lambda v: int(v, 0), default=0)
    a.add_argument('image')
    a.add_argument('output')
    o = a.parse_args()
    try:
        data = make(open(o.image, 'rb').read(), o.label.encode(), address=o.address)
    except ValueError as e:
        sys.exit(str(e))
    open(o.output, 'wb').write(data)
