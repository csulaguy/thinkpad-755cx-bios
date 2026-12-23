#!/usr/bin/env python3
"""Microsoft COMPRESS.EXE (SZDD) expander: szdd.py in.ex_ out.exe"""
import sys
d = open(sys.argv[1], 'rb').read()
assert d[:8] == b'SZDD\x88\xf0\x27\x33', 'not SZDD'
size = int.from_bytes(d[10:14], 'little')
win = bytearray(b' ' * 4096); pos = 4096 - 16
out = bytearray(); i = 14
while i < len(d) and len(out) < size:
    flags = d[i]; i += 1
    for b in range(8):
        if i >= len(d) or len(out) >= size: break
        if flags & (1 << b):
            c = d[i]; i += 1; out.append(c); win[pos] = c; pos = (pos + 1) & 0xFFF
        else:
            if i + 1 >= len(d): break
            lo, hi = d[i], d[i + 1]; i += 2
            off = lo | ((hi & 0xF0) << 4); ln = (hi & 0x0F) + 3
            for k in range(ln):
                c = win[(off + k) & 0xFFF]; out.append(c); win[pos] = c; pos = (pos + 1) & 0xFFF
open(sys.argv[2], 'wb').write(out[:size])
