#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Let IBM's 7xx flasher (UPDTFLSH.EXE from sytps143, 755C/Cs + 355/360) run without a charged battery.

  patch_nobattery.py IN_UPDTFLSH.EXE OUT_UPDTFLSH.EXE

The 755C is machine type 5 (INT 15h C0h, model F8 submodel 64h). Before flashing, type 5 calls the
power check at 01BD:0B51 (unpacked linear 2721h), which uses SMAPI (INT 15h 5380h BH=7Eh for the port).
Error codes and the message each one shows (from the dialog table at DS:1890):
  BX=8001h, BH bit 0 clear        -> 3  "The system power management is disabled"
  BX=8005h, BH bit 0 clear        -> 4  "Your battery needs to be charged"
  ECX: high word 0                 -> 5  "This process requires AC power"
       low*100/high below 10       -> 6  "This process requires AC power"
With no battery pack, 8005h and the ECX test fail (or 8005h itself errors, code 7). The patch keeps
the 8001h test and skips the 8005h call and everything after it:
  277B: mov cx,000Ah  ->  jmp 27CC (return 0 = OK)
The 355/360 (submodel 63h, and the other models whose table entry sets the second flag) are type 5 too,
but call the twin check at 01BD:0C05 (linear 27D5h), same tests, same error codes:
  2830: mov cx,000Ah  ->  jmp 2860 (return 0 = OK)
It does NOT check the AC adapter for you: keep it plugged in.

760E/ED/EL flasher (UPDTFLSH.EXE of the 760 SVGA packages, unpacked DS=593Bh): its caller at unpacked 06E2 runs
three checks in turn: power management (3D8:01EC), AC adapter (3D8:028A, "This process requires AC power") and
battery (3D8:031C -> 412C on the 760, SMAPI 2100h/2101h: no pack -> "requires a charged battery", low ->
"battery needs to be charged"). Only the battery check is skipped, the AC check stays:
  06E7: jz 075A (74 71)  ->  jmp 075A (EB 71)    (the jz taken when the flag at DS:1B37 is clear)
The 760 XGA package's flasher (09/1999) has the same three checks; its battery block is 4 bytes shorter, so the
same flag test is followed by jz 6D: patched to jmp 6D.
755CE/CD/CV/CX flasher (UPDTFLSH.EXE of the 91G2006 v1.44 package, 43903 bytes; unpacked code offsets): the
battery check is a dispatcher at 3FAA that calls either 3FCE (SMAPI 8005h) or 403A (SMAPI 2100h/2101h) depending on
the flag at ES:1AE0. The power-management/AC check is a separate dispatcher at 3F18 and stays. 3FAA is made to
return 0 (OK) right after its stack check:
  3FB5: mov es,[20EC] (8E 06 EC 20)  ->  xor ax,ax / leave / retf (31 C0 C9 CB)
The file is EXEPACK-packed; the site sits in a literal run, so the bytes are patched in place.
The patch checks its context first.
"""
import sys

GROUPS = {  # flasher: [(context before, old bytes, new bytes)]
    '755C/355/360': [
        (bytes.fromhex('7508b80300ba0000eb56'), bytes.fromhex('b90a00'), bytes.fromhex('eb4f00')),   # 01BD:0B51, 755C
        (bytes.fromhex('7508b80300ba0000eb60'), bytes.fromhex('b90a00'), bytes.fromhex('eb2e00')),   # 01BD:0C05, 355/360
    ],
    '760 SVGA': [
        (bytes.fromhex('803e371b00'), bytes.fromhex('7471'), bytes.fromhex('eb71')),   # 06E2: skip the battery check
    ],
    '755CE/CD/CV/CX': [
        (b'', bytes.fromhex('8e06ec2026803ee01a0074070ee87500'), bytes.fromhex('31c0c9cb')),   # 3FAA: battery check -> OK
    ],
    '760 XGA': [
        (bytes.fromhex('803e371b00'), bytes.fromhex('746d'), bytes.fromhex('eb6d')),   # same check, 4 bytes shorter block
    ],
}


def main():
    d = bytearray(open(sys.argv[1], 'rb').read())
    hit = [g for g, ps in GROUPS.items() if all((d.count(c + o) == 1) for c, o, n in ps)]
    assert len(hit) == 1, f"not a known UPDTFLSH.EXE (matching groups: {hit})"
    print("flasher:", hit[0])
    for ctx, old, new in GROUPS[hit[0]]:
        n = d.count(ctx + old)
        assert n == 1, f"context {ctx.hex()}+{old.hex()} found {n} times: not the expected UPDTFLSH.EXE"
        i = d.find(ctx + old) + len(ctx)
        d[i:i + len(new)] = new
        print(f"file offset {i:05x}: {old.hex()} -> {new.hex()}")
    open(sys.argv[2], 'wb').write(d)


if __name__ == '__main__':
    main()
