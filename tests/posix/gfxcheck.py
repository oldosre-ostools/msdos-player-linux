#!/usr/bin/env python3
"""Check pixels of a frame saved by MSDOS_WINDOW_DUMP (32-bit BMP).

    gfxcheck.py frame.bmp WxH x,y=RRGGBB x,y=pal:N ...

pal:N is entry N of the default VGA DAC palette (vga_tables.h), so the
expectations do not repeat the palette here. Exits 1 on a mismatch.
"""
import os
import re
import struct
import sys


def read_bmp(path):
    d = open(path, 'rb').read()
    off = struct.unpack_from('<I', d, 10)[0]
    w, h = struct.unpack_from('<ii', d, 18)
    bpp = struct.unpack_from('<H', d, 28)[0]
    if bpp != 32:
        raise SystemExit('unsupported BMP: %d bpp' % bpp)
    flip = h > 0
    h = abs(h)

    def px(x, y):
        row = (h - 1 - y) if flip else y
        b, g, r, _ = struct.unpack_from('<BBBB', d, off + (row * w + x) * 4)
        return (r << 16) | (g << 8) | b
    return w, h, px


def vga_palette():
    here = os.path.dirname(os.path.abspath(__file__))
    src = open(os.path.join(here, '..', '..', 'vga_tables.h')).read()
    body = src[src.index('vga_pal_vga[768] = {'):]
    body = body[:body.index('};')]
    v = [int(x, 16) for x in re.findall(r'0x[0-9a-f]{2}', body)]

    def c8(c):
        return (c << 2) | (c >> 4)
    return [(c8(v[i * 3]) << 16) | (c8(v[i * 3 + 1]) << 8) | c8(v[i * 3 + 2]) for i in range(256)]


def main():
    path, size = sys.argv[1], sys.argv[2]
    w, h, px = read_bmp(path)
    fails = 0
    if '%dx%d' % (w, h) != size:
        print('size %dx%d, expected %s' % (w, h, size))
        fails += 1
    pal = None
    for spec in sys.argv[3:]:
        pos, want = spec.split('=')
        x, y = (int(n) for n in pos.split(','))
        if want.startswith('pal:'):
            pal = pal or vga_palette()
            want_rgb = pal[int(want[4:])]
        else:
            want_rgb = int(want, 16)
        got = px(x, y)
        if got != want_rgb:
            print('pixel %d,%d is %06X, expected %06X (%s)' % (x, y, got, want_rgb, want))
            fails += 1
    sys.exit(1 if fails else 0)


main()
