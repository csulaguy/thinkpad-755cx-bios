#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build the Fn+F2 battery-popup variant of the 755CE/CD/CV/CX BIOS.

  build_popup.py BASE.FL1 OUT.FL1

Takes a stock-layout $0017000.FL1 (91G2006, 512 KB) - e.g. one of our tpsetup builds -
and produces a popup-enabled FL1:

  1. assemble smpop_c000.asm (NASM, -dTOGGLE -dEXACT701) -> the popup drawing routine
  2. unpack blobB (the D000 SMM runtime), splice handler.bin at 0x261C, zero PCTBYTE 0x2639,
     re-pack blobB with lh5
  3. drop the popup into the uncompressed WD90C24 VGA BIOS pad at bank4 file offset 0x47862
     (must be all 0xCC and fit before 0x48000)
  4. fix region checksums; verify the lh5 blob round-trips

To get a flashable floppy, copy a matching tpsetup .img and swap the FL1 in:
    cp ../testing/755ce-tpsetup-121399.img popup.img
    mcopy -i popup.img -o OUT.FL1 '::$0017000.FL1'

Run from this directory. Needs: nasm, ../tools/fl1.py, ../tools/lh5.py.
"""
import os, sys, struct, subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'tools'))
import lh5, fl1

BLOBB      = 0x20000          # blobB region, lh5-compressed
# blobB decompresses to two 64 KB segments: C000 (0x00000) then D000 (0x10000).
# The Fn+F2 SMI runtime is the D000 segment, so D-seg offsets get +0x10000.
DSEG       = 0x10000
HANDLER_O  = DSEG + 0x261C    # splice point: D000:261C
PCTBYTE_O  = DSEG + 0x2639    # percent byte the popup reads (D000:2639), zeroed at build
POPUP_O    = 0x47862         # bank4 file offset: the 0xCC pad, shadowed at C000:7862
POPUP_END  = 0x48000


def main(base_path, out_path):
    popup = os.path.join(HERE, 'popup.bin')
    subprocess.run(['nasm', '-f', 'bin', '-dTOGGLE', '-dEXACT701',
                    '-o', popup, os.path.join(HERE, 'smpop_c000.asm')], check=True)
    pop = open(popup, 'rb').read()
    if POPUP_O + len(pop) > POPUP_END:
        sys.exit(f'popup is {len(pop)} B, overflows pad ({POPUP_END - POPUP_O} B max)')

    img  = bytearray(open(base_path, 'rb').read())
    hnd  = open(os.path.join(HERE, 'handler.bin'), 'rb').read()

    # --- blobB: unpack, patch handler + PCTBYTE, repack ---
    sig, tot, z1, z2, pk, unp = fl1.hdr(img, BLOBB)
    blob = bytearray(lh5.decode(img[BLOBB + 0x18:BLOBB + 0x18 + pk], unp))
    blob[HANDLER_O:HANDLER_O + len(hnd)] = hnd
    blob[PCTBYTE_O] = 0
    stream = lh5.encode(bytes(blob))
    if 0x18 + len(stream) > 0x20000 - 1:
        sys.exit('blobB does not fit after patching')
    img[BLOBB:BLOBB + 0x20000] = bytes(0x20000)
    struct.pack_into('<IIIIII', img, BLOBB, sig, len(stream) + 8, 0, 0, len(stream), len(blob))
    img[BLOBB + 0x18:BLOBB + 0x18 + len(stream)] = stream

    # --- bank4 pad: drop the popup in ---
    if any(b != 0xCC for b in img[POPUP_O:POPUP_O + len(pop)]):
        sys.exit('bank4 pad is not clean 0xCC - wrong base image?')
    img[POPUP_O:POPUP_O + len(pop)] = pop

    fl1.fix_sums(img)

    # --- verify ---
    for o, sz in fl1.REGIONS:
        assert sum(img[o:o + sz]) & 0xff == 0, f'region {o:#x} checksum'
    sig, tot, z1, z2, pk, unp = fl1.hdr(img, BLOBB)
    assert lh5.decode(img[BLOBB + 0x18:BLOBB + 0x18 + pk], unp) == bytes(blob), 'blobB round-trip'

    open(out_path, 'wb').write(img)
    print(f'popup {len(pop)} B -> pad has {POPUP_END - POPUP_O - len(pop)} B free; wrote {out_path}')


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2])
