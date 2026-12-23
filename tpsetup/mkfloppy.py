#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""mkfloppy.py BOOTSECTOR PAYLOAD OUT.img [DOSDIR]

Make a 1.44 MB FAT12 floppy (readable on any PC) holding TPSETUP.BIN (the program, loaded by our
boot sector) and LOG.TXT (pre-sized, overwritten by tpsetup on each boot). Both files must be
contiguous; the boot sector gets their LBAs patched in at offset 3Eh.

With DOSDIR (a folder holding an IBM DOS boot sector BOOTSECT.BIN, IBMBIO.COM, IBMDOS.COM, CONFIG.SYS and
whatever else the DOS side needs, e.g. PS2.EXE), the floppy also boots DOS from tpsetup's menu: IBMBIO and
IBMDOS go in as the first two root entries and clusters (as IBM's boot sector wants), and the DOS boot
sector, with this disk's BPB, is stored as DOSBOOT.BIN for tpsetup to chain to.
"""
import os, struct, subprocess, sys, tempfile

LOGSIZE = 32 * 1024

boot, payload, out = sys.argv[1:4]
dosdir = sys.argv[4] if len(sys.argv) > 4 else None
if os.path.exists(out):
    os.unlink(out)
subprocess.run(['mformat', '-i', out, '-C', '-f', '1440'] + ([] if dosdir else ['-v', 'TPSETUP']) + ['::'], check=True)
if dosdir:
    subprocess.run(['mcopy', '-i', out, os.path.join(dosdir, 'IBMBIO.COM'), os.path.join(dosdir, 'IBMDOS.COM'), '::'], check=True)
    subprocess.run(['mattrib', '-i', out, '+s', '+h', '+r', '::IBMBIO.COM', '::IBMDOS.COM'], check=True)
with tempfile.TemporaryDirectory() as td:
    log = os.path.join(td, 'LOG.TXT')
    text = b'tpsetup log: not written yet (boot the floppy on the ThinkPad)\r\n'
    open(log, 'wb').write(text + b' ' * (LOGSIZE - len(text) - 2) + b'\r\n')
    subprocess.run(['mcopy', '-i', out, payload, '::TPSETUP.BIN'], check=True)
    subprocess.run(['mcopy', '-i', out, log, '::LOG.TXT'], check=True)
    cfg = os.path.join(td, 'TPSETUP.CFG')
    open(cfg, 'wb').write(b'TPCF' + bytes(508))          # color scheme etc., written by tpsetup
    subprocess.run(['mcopy', '-i', out, cfg, '::TPSETUP.CFG'], check=True)
    dump = os.path.join(td, 'OLDBIOS.BIN')
    open(dump, 'wb').write(bytes(512 * 1024))            # BIOS flash dump, written from the menu
    subprocess.run(['mcopy', '-i', out, dump, '::OLDBIOS.BIN'], check=True)
    if dosdir:
        db = os.path.join(td, 'DOSBOOT.BIN')
        open(db, 'wb').write(bytes(512))                 # filled in below
        subprocess.run(['mcopy', '-i', out, db, '::DOSBOOT.BIN'], check=True)
        rest = [os.path.join(dosdir, f) for f in sorted(os.listdir(dosdir))
                if f.upper() not in ('IBMBIO.COM', 'IBMDOS.COM', 'BOOTSECT.BIN')]
        subprocess.run(['mcopy', '-i', out] + rest + ['::'], check=True)
        subprocess.run(['mlabel', '-i', out, '::TPSETUP'], check=True)

img = bytearray(open(out, 'rb').read())
bps, spc, rsv, nfat, nroot, tot, media, spf = struct.unpack_from('<HBHBHHBH', img, 11)
root_lba = rsv + nfat * spf
data_lba = root_lba + (nroot * 32 + bps - 1) // bps
fat = img[rsv * bps:(rsv + spf) * bps]


def fat12(c):
    v = struct.unpack_from('<H', fat, c * 3 // 2)[0]
    return v >> 4 if c & 1 else v & 0xFFF


def find(name):
    for i in range(nroot):
        e = img[root_lba * bps + i * 32: root_lba * bps + i * 32 + 32]
        if e[:11] == name:
            clus, size = struct.unpack_from('<HI', e, 26)
            c, n = clus, 1
            while True:                      # check the chain is contiguous
                nxt = fat12(c)
                if nxt >= 0xFF8:
                    break
                assert nxt == c + 1, f"{name} is fragmented"
                c, n = nxt, n + 1
            return data_lba + (clus - 2) * spc, (size + bps - 1) // bps
    raise SystemExit(f"{name} not found")


p_lba, p_n = find(b'TPSETUP BIN')
l_lba, l_n = find(b'LOG     TXT')
c_lba, c_n = find(b'TPSETUP CFG')
d_lba, d_n = find(b'OLDBIOS BIN')
assert d_n == 1024
x_lba = 0
if dosdir:
    for i, n in enumerate((b'IBMBIO  COM', b'IBMDOS  COM')):
        assert img[root_lba * bps + i * 32: root_lba * bps + i * 32 + 11] == n, f"{n} is not root entry {i}"
    assert struct.unpack_from('<H', img, root_lba * bps + 26)[0] == 2, "IBMBIO.COM must start at cluster 2"
    x_lba, x_n = find(b'DOSBOOT BIN')
    ds = bytearray(open(os.path.join(dosdir, 'BOOTSECT.BIN'), 'rb').read())
    assert len(ds) == 512 and ds[510:] == b'\x55\xaa'
    ds[3:0x3E] = img[3:0x3E]                 # this disk's BPB
    img[x_lba * bps:(x_lba + 1) * bps] = ds
b = open(boot, 'rb').read()
assert len(b) == 512
img[0:3] = b[0:3]                            # jump; keep mformat's BPB at 3..3Dh
img[0x3E:0x200] = b[0x3E:0x200]
struct.pack_into('<HHHH', img, 0x3E, p_n, p_lba, l_lba, l_n)
struct.pack_into('<HHH', img, 0x47, c_lba, d_lba, x_lba)
open(out, 'wb').write(img)
print(f"{out}: TPSETUP.BIN {p_n} sectors @LBA {p_lba}, LOG.TXT {l_n} sectors @LBA {l_lba}, TPSETUP.CFG @LBA {c_lba}, OLDBIOS.BIN @LBA {d_lba}" + (f", DOSBOOT.BIN @LBA {x_lba}" if x_lba else ""))
