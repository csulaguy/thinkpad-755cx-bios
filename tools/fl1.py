#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""ThinkPad 7xx BIOS image ($00xx000.FL1) tool.

  fl1.py unpack IMAGE OUTDIR            -> OUTDIR/blobA.bin blobB.bin bank4..bank7.bin
  fl1.py pack   IMAGE OUTDIR NEWIMAGE   rebuild: recompress blobs, copy banks, fix checksums
  fl1.py check  IMAGE                   show header fields and region sums

Layout (from $0017000.FL1, 755C class, 11/07/96):
  blob regions 00000 and 20000 (128K each): header 0x18 bytes, then raw -lh5- stream
    +00 dd E0000010   +04 dd packed+8   +08 8 zero bytes   +10 dd packed   +14 dd unpacked
  banks 40000/50000/60000/70000 (64K each)
  checksum: 8-bit sum of each region == 0, fix-up byte = last byte of the region.
"""
import os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lh5

BLOBS = {'blobA': 0x00000, 'blobB': 0x20000}
BANKS = {'bank4': 0x40000, 'bank5': 0x50000, 'bank6': 0x60000, 'bank7': 0x70000}
REGIONS = [(0x00000, 0x20000), (0x20000, 0x20000)] + [(o, 0x10000) for o in BANKS.values()]


def hdr(img, o):
    sig, tot, z1, z2, pk, unp = struct.unpack_from('<IIIIII', img, o)
    return sig, tot, z1, z2, pk, unp


def fix_sums(img):
    for o, sz in REGIONS:
        last = o + sz - 1
        img[last] = 0
        img[last] = (-sum(img[o:o + sz])) & 0xff


def check(img):
    for n, o in BLOBS.items():
        sig, tot, z1, z2, pk, unp = hdr(img, o)
        print(f"{n} @{o:05x}: sig={sig:08x} tot={tot:#x} pk={pk:#x} unp={unp:#x} zero={z1:#x},{z2:#x}")
    for o, sz in REGIONS:
        print(f"region {o:05x}+{sz:#x}: sum={sum(img[o:o + sz]) & 0xff:02x} fixup={img[o + sz - 1]:02x}")


def unpack(img, outdir):
    os.makedirs(outdir, exist_ok=True)
    for n, o in BLOBS.items():
        sig, tot, z1, z2, pk, unp = hdr(img, o)
        open(f"{outdir}/{n}.bin", 'wb').write(lh5.decode(img[o + 0x18:o + 0x18 + pk], unp))
    for n, o in BANKS.items():
        open(f"{outdir}/{n}.bin", 'wb').write(img[o:o + 0x10000])


def pack(img, indir):
    img = bytearray(img)
    for n, o in BLOBS.items():
        raw = open(f"{indir}/{n}.bin", 'rb').read()
        stream = lh5.encode(raw)
        if 0x18 + len(stream) > 0x20000 - 1:
            sys.exit(f"{n}: packed {len(stream):#x} does not fit in 128K region")
        sig = hdr(img, o)[0]
        img[o:o + 0x20000] = bytes(0x20000)
        struct.pack_into('<IIIIII', img, o, sig, len(stream) + 8, 0, 0, len(stream), len(raw))
        img[o + 0x18:o + 0x18 + len(stream)] = stream
        print(f"{n}: {len(raw):#x} -> {len(stream):#x}")
    for n, o in BANKS.items():
        b = open(f"{indir}/{n}.bin", 'rb').read()
        assert len(b) == 0x10000, n
        img[o:o + 0x10000] = b
    fix_sums(img)
    return img


if __name__ == '__main__':
    cmd = sys.argv[1]
    img = open(sys.argv[2], 'rb').read()
    if cmd == 'check':
        check(img)
    elif cmd == 'unpack':
        unpack(img, sys.argv[3])
    elif cmd == 'pack':
        new = pack(img, sys.argv[3])
        open(sys.argv[4], 'wb').write(new)
        check(new)
