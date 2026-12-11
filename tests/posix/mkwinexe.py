#!/usr/bin/env python3
"""Make minimal Windows/OS/2 executables for the handoff tests.

    mkwinexe.py KIND out.exe

KIND: win16 (NE, Windows), win32 (PE, console), os2 (NE, OS/2 bound
program), dll16 (NE library). Each has a working DOS stub that prints
"STUB <KIND>" and exits with code 7, so a run of the stub is visible.
"""
import struct
import sys

kind, out = sys.argv[1], sys.argv[2]
msg = ('STUB %s\r\n$' % kind).encode()
# stub code at 0x40 (CS:0): push cs; pop ds; mov dx, msg; mov ah, 9;
# int 21h; mov ax, 4c07h; int 21h
code = bytes([0x0e, 0x1f, 0xba]) + struct.pack('<H', 0x10) + bytes([0xb4, 0x09, 0xcd, 0x21, 0xb8, 0x07, 0x4c, 0xcd, 0x21])
code = code + b'\x90' * (0x10 - len(code)) + msg
stub = code + b'\0' * (0x40 - len(code))
new = 0x80
mz = bytearray(0x40)
struct.pack_into('<HHHHHHHHHHHHH', mz, 0,
                 0x5a4d, 0x80, 1, 0, 4, 0x10, 0xffff, 0, 0xb8, 0, 0, 0, 0x40)
struct.pack_into('<I', mz, 0x3c, new)
body = bytes(mz) + stub
body += b'\0' * (new - len(body))
if kind == 'win32':
    hdr = bytearray(0x100)
    hdr[0:4] = b'PE\0\0'
    struct.pack_into('<H', hdr, 4, 0x14c)		# i386
    struct.pack_into('<H', hdr, 0x14, 0xe0)		# optional header size
    struct.pack_into('<H', hdr, 0x18, 0x10b)	# PE32
    struct.pack_into('<H', hdr, 0x5c, 3)		# console subsystem
else:
    hdr = bytearray(0x40)
    hdr[0:2] = b'NE'
    flags = 0x8000 if kind == 'dll16' else 0x0302
    struct.pack_into('<H', hdr, 0x0c, flags)
    hdr[0x36] = 1 if kind == 'os2' else 2
    struct.pack_into('<H', hdr, 0x3e, 0 if kind == 'os2' else 0x030a)
open(out, 'wb').write(body + bytes(hdr))
