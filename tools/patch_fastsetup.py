#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Speed up IBM Easy-Setup (runs at 1000:0000) by removing animation delays.

  patch_fastsetup.py IN_setup.bin OUT_setup.bin

Works on the 755C/Cs Easy-Setup (0015000_e1), the 355/360 one (0014000_e1) and one other 7xx build: the
build is picked by where the delay routine sits. The delay routine (AX x ~48 ms, timed by port 61h refresh
toggles) is 1000:C787 on the 755C, 1000:C447 on the 360 (1000:C819 on the other build).
AX=0 would loop 65536 times, so the calls are replaced with NOPs instead.
Every patch checks the original bytes first.
"""
import sys

E8 = 0xE8
CE_PATCHES = [
    # (offset of CALL C819, description)
    (0xCB3D, "icon animation (door, ambulance...): 3 frames x 0.5 s"),
    (0x089C, "pause after every icon action: 0.5 s"),
    (0x2D09, "start-up device icon sequence, frame A: 0.7 s"),
    (0x2D38, "start-up device icon sequence, frame B: 0.7 s"),
    (0x2D72, "start-up device icon sequence, frame C: 0.7 s"),
    (0x2DAA, "start-up device icon sequence, end: 0.7 s"),
]
C_PATCHES = [
    (0xCAC8, "icon animation (door, ambulance...): 3 frames x 0.5 s"),
    (0x098C, "pause after every icon action: 0.5 s"),
    (0x2D0A, "start-up device icon sequence, frame A: 0.7 s"),
    (0x2D39, "start-up device icon sequence, frame B: 0.7 s"),
    (0x2D73, "start-up device icon sequence, frame C: 0.7 s"),
    (0x2DAB, "start-up device icon sequence, end: 0.7 s"),
]
T_PATCHES = [   # 355/360 (0014000_e1): same code, one start-up frame fewer
    (0xC78E, "icon animation (door, ambulance...): 3 frames x 0.5 s"),
    (0x096C, "pause after every icon action: 0.5 s"),
    (0x2953, "start-up device icon sequence, frame A: 0.7 s"),
    (0x298D, "start-up device icon sequence, frame B: 0.7 s"),
    (0x29BC, "start-up device icon sequence, end: 0.7 s"),
]
V_PATCHES = [   # 750/750C/750P (000E000_e1): the 755C's six calls, matched by the code around them
    (0xCDC8, "icon animation (door, ambulance...): 3 frames x 0.5 s"),
    (0x08BC, "pause after every icon action: 0.5 s"),
    (0x2C69, "start-up device icon sequence, frame A: 0.7 s"),
    (0x2C98, "start-up device icon sequence, frame B: 0.7 s"),
    (0x2CD2, "start-up device icon sequence, frame C: 0.7 s"),
    (0x2D0A, "start-up device icon sequence, end: 0.7 s"),
]
S_PATCHES = [   # 760E/ED/EL (blob A of $001D000/$001E000/$0022000, identical in all three; delay routine 1000:CB0C)
    (0xCE28, "icon animation (door, ambulance...): 3 frames x 0.5 s"),
    (0x0A9C, "pause after every icon action: 0.5 s"),
    (0x3465, "start-up device icon sequence, every frame (one routine, 345B): 0.7 s each"),
    (0x3432, "start-up device icon sequence, end: 0.7 s"),
    (0xD12A, "start-up icon list (D103: up to 21 icons drawn one by one): 0.5 s after each"),
    (0xD719, "pause after an item's action (D6E6): 1 s"),
]
DELAY_SIG = bytes.fromhex('60b93200e807004875f761c3')
DELAY_SIG_760 = bytes.fromhex('60b93200e805004875f761c3')   # same routine, its inner call 2 bytes shorter
MODELS = {0xC819: CE_PATCHES, 0xC787: C_PATCHES, 0xC447: T_PATCHES, 0xCACC: V_PATCHES, 0xCB0C: S_PATCHES}


def main():
    d = bytearray(open(sys.argv[1], 'rb').read())
    DELAY = next(a for a in MODELS if d[a:a + len(DELAY_SIG)] in (DELAY_SIG, DELAY_SIG_760))
    for off, desc in MODELS[DELAY]:
        assert d[off] == E8, f"{off:#x}: not a CALL"
        tgt = (off + 3 + int.from_bytes(d[off + 1:off + 3], 'little', signed=True)) & 0xFFFF
        assert tgt == DELAY, f"{off:#x}: calls {tgt:#x}, expected {DELAY:#x}"
        d[off:off + 3] = b'\x90\x90\x90'
        print(f"1000:{off:04X}  NOP delay  ({desc})")
    open(sys.argv[2], 'wb').write(d)


if __name__ == '__main__':
    main()
