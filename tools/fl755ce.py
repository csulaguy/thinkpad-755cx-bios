#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build a modified ThinkPad 755CE/CD/CV/CX BIOS image ($0017000.FL1, 91G2006, 512 KB, IBM 11/07/96).

  fl755ce.py IBM.FL1 OUT.FL1 --setup tpsetup_romce.elf --date MM/DD/YY [--fast blobA_fast.bin]

Same image format and the same plan as fl760.py (the 760's BIOS is a later build of this one):
  * blob A: IBM's Easy-Setup, optionally with the animation delays removed (patch_fastsetup.py), recompressed.
  * tpsetup (ROM build romce: SMAPI settings, IBM's Easy-Setup stays in flash) as an lh5 stream right behind
    blob A in region 00000, registered as that directory's second entry.
  * POST hooks in the runtime F000 bank (bank5); stubs in IBM's CC padding at F000:DEB4..DFF3 (320 bytes, no
    code or data reference into it, no segment pointing at it):
      558A  xor bx,bx / jmp ret (no F1, no errors) -> boot stub: "TPBS" at 0:04F0, run tpsetup, bx=0, ret
      55B7  call 7A02 (Easy-Setup, F1 or errors)     -> F1 stub: run tpsetup, call C0C5 as IBM does, then boot
  * date (bank5 FFF5, bank5 DEAC, bank4 00C5; bank7 untouched), every region checksum.

Difference from the 760: the 755CE's launcher (F000:7A14, copies F000:7A42-81AA to 6000:0000 and jumps there) has
no "second entry" flag: it always reads the directory entry at E000:0000 (mov si,0000 at 7A65). The run stub
therefore makes its own copy of the launcher at 6000:0000 (exactly as 7A14 does), changes that copy's mov si,0000
to mov si,0008 and jumps in; the copy returns through IBM's F000:7A40 (popf / ret) as usual. IBM's code in the
ROM is not changed; IBM's Easy-Setup (F000:7A02, and tpsetup's EASY-SETUP item) still loads the first entry.
"""
import argparse, os, struct, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lh5, fl1

B5 = 0x50000                      # runtime F000 bank
SITES = dict(boot=0x558A, f1=0x55B7, after=0xC0C5, setup=0x7A02, launcher=0x7A14)
SETUP_CODE = bytes.fromhex('b800108ec0bf0000b003e80500ea00000010')   # 7A02: es:di = 1000:0, al = 3, call 7A14, jmp 1000:0
COPY_FROM, COPY_END = 0x7A42, 0x81A9                                    # IBM: cx = (81A9 - 7A42 + 2) / 2 words
SI_IMM = 0x7A66                                                         # imm16 of "mov si,0000" (BE 00 00 at 7A65)
STUB_AT, PAD_END = 0xDEB4, 0xDFF4


def rel(frm, to):
    return ((to - frm) & 0xFFFF).to_bytes(2, 'little')


def program(elf, setup):
    syms = {}
    for line in subprocess.run(['nm', elf], capture_output=True, text=True, check=True).stdout.splitlines():
        p = line.split()
        if len(p) == 3:
            syms[p[2]] = int(p[0], 16)
    binf = elf[:-4] + '.bin'
    img = bytearray(open(binf, 'rb').read())
    end = syms['_end_image']
    assert len(img) <= end and end + 0x1800 <= 0xFFF0, hex(end)
    img += bytes(end - len(img))                  # bss as zeros, payload_len = 0 (nothing nested)
    assert struct.unpack_from('<I', img, syms['payload_len'])[0] == 0
    img[syms['payload_pn']:syms['payload_pn'] + 8] = b'91G2006\0'   # this ROM's Easy-Setup is the 755CE's own
    j = b'\xea' + setup.to_bytes(2, 'little') + b'\x00\xf0'           # crt0: ljmp F000:7A02 (CHAIN_ROM)
    assert img.count(j) == 1, "tpsetup's jump to IBM's Easy-Setup path (CHAIN_ROM=0x7A02) not found"
    return bytes(img)


def hooks(img):
    b = lambda o: B5 + o
    s = SITES
    assert img[b(s['boot']):b(s['boot']) + 4] == bytes.fromhex('33dbeb3d'), "boot point not as expected"
    assert img[b(s['boot']) + 4 + 0x3D] == 0xC3, "boot jmp does not go to a ret"
    assert img[b(s['f1']):b(s['f1']) + 3] == b'\xe8' + rel(s['f1'] + 3, s['setup']), "55B7 is not call 7A02"
    assert img[b(s['f1']) + 3:b(s['f1']) + 6] == b'\xe8' + rel(s['f1'] + 6, s['after']), "55BA is not call C0C5"
    assert img[b(s['setup']):b(s['setup']) + len(SETUP_CODE)] == SETUP_CODE, "7A02 changed"
    assert img[b(0x7A14):b(0x7A23)] == bytes.fromhex('9cfa5006578cc88ed8be427ab80060'), "launcher 7A14 changed"
    assert img[b(0x7A28):b(0x7A2E)] == bytes.fromhex('b9a981b8427a'), "launcher copy length changed"
    assert img[b(0x7A3B):b(0x7A42)] == bytes.fromhex('ea000000609dc3'), "launcher jump/return changed"
    assert img[b(SI_IMM) - 1:b(SI_IMM) + 2] == bytes.fromhex('be0000'), "7A65 is not mov si,0000"
    assert img[b(0x7A88):b(0x7A8D)] == bytes.fromhex('ea407a00f0'), "launcher does not return via F000:7A40"
    assert img[b(STUB_AT) - 1] != 0xCC and all(c == 0xCC for c in img[b(STUB_AT):b(PAD_END)]), "padding not free"
    words = (COPY_END - COPY_FROM + 2) >> 1
    # launch2: IBM's 7A14 with the copy's directory offset set to 8 (second entry); near-called, returns via 7A40
    launch_at = STUB_AT
    launch = bytearray(bytes.fromhex('9cfa5006571e5651'))          # pushf, cli, push ax/es/di, push ds/si/cx
    launch += bytes.fromhex('8cc88ed8be') + COPY_FROM.to_bytes(2, 'little')   # ds = cs, si = 7A42
    launch += bytes.fromhex('b800608ec031ffb9') + words.to_bytes(2, 'little') + bytes.fromhex('fcf3a5')
    launch += bytes.fromhex('26c706') + (SI_IMM - COPY_FROM).to_bytes(2, 'little') + (8).to_bytes(2, 'little')
    launch += bytes.fromhex('595e1f5f0758' 'ea00000060')            # pop cx/si/ds/di/es/ax, jmp 6000:0000
    run_at = launch_at + len(launch)
    # run tpsetup: ES:DI = 1000:0000, AL = 3 (flash 00000 window), launch2, jmp 1000:0000 (as IBM's 7A02 does)
    run = bytearray(bytes.fromhex('b800108ec031ffb003e8'))
    run += rel(run_at + len(run) + 2, launch_at)
    run += bytes.fromhex('ea00000010')
    boot_at = run_at + len(run)
    # pusha, push ds, push es, ds = 0, "TPBS" at 0:04F0, push cs, call run (far frame for tpsetup's RETF)
    boot = bytearray(bytes.fromhex('601e0631c08ed8c706f0045450c706f2044253' '0ee8'))
    boot += rel(boot_at + len(boot) + 2, run_at)
    boot += bytes.fromhex('31c08ed8a3f004a3f204071f6131dbc3')   # clear TPBS, pop es/ds, popa, bx = 0, ret
    f1_at = boot_at + len(boot)
    f1 = bytearray(bytes.fromhex('601e060ee8')); f1 += rel(f1_at + len(f1) + 2, run_at)
    f1 += bytes.fromhex('071f61e8'); f1 += rel(f1_at + len(f1) + 2, s['after'])   # pop es/ds, popa, call C0C5
    f1 += bytes.fromhex('83c40231dbc3')           # drop the return to 55BA, bx = 0 -> boot (as the 760 stub)
    stubs = launch + run + boot + f1
    assert STUB_AT + len(stubs) <= PAD_END, len(stubs)
    img[b(STUB_AT):b(STUB_AT) + len(stubs)] = stubs
    img[b(s['boot']):b(s['boot']) + 4] = b'\xe8' + rel(s['boot'] + 3, boot_at) + b'\xc3'
    img[b(s['f1']):b(s['f1']) + 3] = b'\xe8' + rel(s['f1'] + 3, f1_at)
    print(f"POST hooks: launch F000:{launch_at:04X}, run {run_at:04X}, boot {boot_at:04X}, F1 {f1_at:04X} "
          f"({len(stubs)} of {PAD_END - STUB_AT} bytes)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('ibm'); ap.add_argument('out')
    ap.add_argument('--setup', required=True, help='tpsetup_romce.elf (the .bin next to it is used)')
    ap.add_argument('--date', required=True)
    ap.add_argument('--fast', help='blob A with the delays removed (patch_fastsetup.py)')
    a = ap.parse_args()
    img = bytearray(open(a.ibm, 'rb').read())
    assert len(img) == 0x80000 and img[0x50000:0x50007] == b'91G2006', "not IBM's 755CE/CD/CV/CX image"
    if a.fast:                                    # blob A: same header, new stream
        raw = open(a.fast, 'rb').read()
        st = lh5.encode(raw)
        assert lh5.decode(st, len(raw)) == raw
        assert 0x18 + len(st) <= 0x1FFFF, "blob A does not fit"
        img[0x00000:0x20000] = bytes(0x20000)
        struct.pack_into('<IIIII', img, 0, 0xE0000010, len(st) + 8, 0, 0, 0)
        struct.pack_into('<II', img, 0x10, len(st), len(raw))
        img[0x18:0x18 + len(st)] = st
        print(f"blob A: fast Easy-Setup, packed 0x{len(st):x}, free {0x1FFFF - 0x18 - len(st)}")
    end_a = 0x18 + struct.unpack_from('<I', img, 0x10)[0]
    tp_at = (end_a + 15) & ~15                    # 16-byte aligned: far pointer SEG:0000, no 64K wrap while decoding
    assert not any(img[0x08:0x10]), "second entry of 00000 already used"
    assert not any(img[end_a:0x1FFFF]), "region 00000 not empty after blob A"
    prog = program(a.setup, SITES['setup'])
    st = lh5.encode(prog)
    assert lh5.decode(st, len(prog)) == prog
    assert tp_at + 8 + len(st) <= 0x1FFFF, f"tpsetup does not fit: {tp_at + 8 + len(st) - 0x1FFFF} bytes too many"
    struct.pack_into('<II', img, tp_at, len(st), len(prog))
    img[tp_at + 8:tp_at + 8 + len(st)] = st
    struct.pack_into('<HHI', img, 0x08, 0x0000, 0xE000 + (tp_at >> 4), len(st) + 8)
    print(f"tpsetup: 0x{len(prog):x} -> 0x{len(st):x} at flash {tp_at:05X} ({0xE000 + (tp_at >> 4):04X}:0000 in "
          f"window 3), free {0x1FFFF - tp_at - 8 - len(st)}")
    hooks(img)
    d = a.date.encode()
    assert len(d) == 8 and d[2:3] == b'/' and d[5:6] == b'/'
    # bank5 FFF5 (the F000:FFF5 that DOS, Windows and UPDTFLSH read at runtime), bank5 DEAC (\x02 + date), bank4 00C5.
    # bank7 is left exactly as IBM's: UPDTFLSH does not rewrite all of it (a real 755CX dump kept the factory
    # 03/17/95 there), so a changed bank7 could end up half old, half new.
    for o in (0x5FFF5, 0x5DEAC, 0x400C5):
        assert img[o:o + 8] == b'11/07/96', f"date copy at {o:05X} is {bytes(img[o:o + 8])!r}"
        img[o:o + 8] = d
    assert img[0x40000:0x70000].count(b'11/07/96') == 0, "another copy of IBM's date left in banks 4-6"
    bank7 = bytes(img[0x70000:0x80000])
    fl1.fix_sums(img)
    fl1.check(img)
    assert bytes(img[0x70000:0x80000]) == bank7, "bank7 changed"
    open(a.out, 'wb').write(img)


if __name__ == '__main__':
    main()
