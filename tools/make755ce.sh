#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Build a 755CE/CD/CV/CX (BIOS 91G2006) flash diskette with tpsetup in ROM.
#   make755ce.sh IBMDISK.IMG MM/DD/YY OUT.img [PREBUILT.FL1]
# IBMDISK.IMG  IBM's 755CE/CD/CV/CX BIOS update diskette image (v1.44, $0017000.FL1 dated 11/07/96)
# MM/DD/YY     BIOS date: must differ from the one in the machine (IBM's flasher refuses the same date and
#              warns "downlevel" for an older one)
# PREBUILT.FL1 put this BIOS image on the diskette instead of building one (used for the released images)
# Needs mtools, and tpsetup built first: ROMCE=1 tpsetup/build.sh (tpsetup/out/tpsetup_romce.elf).
# UPDTFLSH.EXE gets the no-battery patch (patch_nobattery.py) unless NOBATTERY=0.
set -e
T=$(cd "$(dirname "$0")" && pwd)
[ $# -ge 3 ] || { sed -n 3,10p "$0"; exit 1; }
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
export MTOOLS_SKIP_CHECK=1
mcopy -n -i "$1" '::$0017000.FL1' "$W/ibm.FL1"
if [ -n "$4" ]; then
  cp "$4" "$W/new.FL1"
else
  python3 -I "$T/fl1.py" unpack "$W/ibm.FL1" "$W" >/dev/null
  python3 -I "$T/patch_fastsetup.py" "$W/blobA.bin" "$W/blobA_fast.bin" >/dev/null
  python3 -I "$T/fl755ce.py" "$W/ibm.FL1" "$W/new.FL1" --setup "$T/../tpsetup/out/tpsetup_romce.elf" \
          --date "$2" --fast "$W/blobA_fast.bin"
fi
cp "$1" "$3"
mcopy -o -i "$3" "$W/new.FL1" '::$0017000.FL1'
mcopy -n -i "$3" '::$0017000.FL1' "$W/chk.FL1"
cmp "$W/chk.FL1" "$W/new.FL1"
if [ "${NOBATTERY:-1}" = 1 ]; then
  mcopy -n -i "$3" ::UPDTFLSH.EXE "$W/updt"
  python3 -I "$T/patch_nobattery.py" "$W/updt" "$W/updt2"
  mcopy -o -i "$3" "$W/updt2" ::UPDTFLSH.EXE
fi
# keep IBM's directory timestamps on the replaced files
python3 -I - "$1" "$3" <<'PY'
import sys
o = open(sys.argv[1], 'rb').read(); n = bytearray(open(sys.argv[2], 'rb').read())
root = 0x2600                                     # 1.44 MB FAT12: boot + 2 x 9 FAT sectors
for e in range(224):
    a = root + e * 32
    if n[a] == 0: break
    for b in range(224):
        oa = root + b * 32
        if o[oa] and o[oa:oa + 11] == n[a:a + 11]:
            n[a + 13:a + 20] = o[oa + 13:oa + 20]; n[a + 22:a + 26] = o[oa + 22:oa + 26]
open(sys.argv[2], 'wb').write(n)
PY
cp "$W/new.FL1" "$3.FL1"
sha256sum "$3" "$3.FL1"
