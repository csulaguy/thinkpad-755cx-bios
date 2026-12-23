#!/usr/bin/env python3
"""Run IBM's 755CE launcher + lh5 decoder (and fl755ce.py's run stub) in Unicorn on a built image; check that
1000:0000 receives tpsetup (stub, second entry) and IBM's Easy-Setup (F000:7A02, first entry) byte for byte.
  ce_launch_test.py IMAGE.FL1 tpsetup_romce.elf blobA_fast.bin RUN_STUB_OFFSET"""
import sys, os
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools'))
from unicorn import *
from unicorn.x86_const import *
import fl755ce

img = open(sys.argv[1], 'rb').read()
prog = fl755ce.program(sys.argv[2], 0x7A02)
fast = open(sys.argv[3], 'rb').read()
run_stub = int(sys.argv[4], 16)

def go(start, want, name):
    u = Uc(UC_ARCH_X86, UC_MODE_16)
    u.mem_map(0, 0x100000)
    st = dict(p98=0, idx=0, r200=0, r20f=0, mapped=False)
    def unmapped():
        u.mem_write(0xE0000, img[0x40000:0x50000]); u.mem_write(0xF0000, img[0x50000:0x60000])
    unmapped()
    def remap():
        on = bool(st['r20f'] & 0xC000)
        if on and not st['mapped']:
            sel = ((st['p98'] >> 2) & 1) | (((st['p98'] >> 4) & 1) << 1)
            base = {3: 0x00000, 2: 0x20000}[sel]
            u.mem_write(0xE0000, img[base:base + 0x20000]); st['mapped'] = True; st['sel'] = sel
        elif not on and st['mapped']:
            unmapped(); st['mapped'] = False
    def hin(uc, port, size, ud):
        if port == 0x98: return st['p98']
        if port == 0x26: return st['r200'] if st['idx'] == 0x200 else st['r20f'] if st['idx'] == 0x20F else 0
        return 0
    def hout(uc, port, size, val, ud):
        if port == 0x98: st['p98'] = val & 0xFF; remap()
        elif port == 0x24: st['idx'] = val
        elif port == 0x26:
            if st['idx'] == 0x200: st['r200'] = val
            if st['idx'] == 0x20F: st['r20f'] = val; remap()
    u.hook_add(UC_HOOK_INSN, hin, None, 1, 0, UC_X86_INS_IN)
    u.hook_add(UC_HOOK_INSN, hout, None, 1, 0, UC_X86_INS_OUT)
    def bad(uc, ud):
        ip = (uc.reg_read(UC_X86_REG_CS) << 4) + uc.reg_read(UC_X86_REG_IP)
        if bytes(uc.mem_read(ip, 2)) in (b'\x0f\x08', b'\x0f\x09'):   # invd / wbinvd
            uc.reg_write(UC_X86_REG_IP, uc.reg_read(UC_X86_REG_IP) + 2); return True
        return False
    u.hook_add(UC_HOOK_INSN_INVALID, bad)
    u.reg_write(UC_X86_REG_CS, 0xF000); u.reg_write(UC_X86_REG_SS, 0); u.reg_write(UC_X86_REG_SP, 0x7000)
    u.reg_write(UC_X86_REG_DS, 0x40); u.reg_write(UC_X86_REG_ES, 0)
    u.emu_start(start, 0x10000, count=500_000_000)
    got = bytes(u.mem_read(0x10000, len(want)))
    ok = got == want
    print(f"{name}: window {st.get('sel')}, {len(want)} bytes at 1000:0000 {'MATCH' if ok else 'DIFFER'}, "
          f"window restored {not st['mapped']}, F000 bank5 back {bytes(u.mem_read(0xF0000, 7)) == img[0x50000:0x50007]}")
    if not ok:
        i = next(i for i in range(len(want)) if got[i] != want[i]); print('  first diff at', hex(i))
    return ok

a = go(0xF0000 + run_stub, prog, 'tpsetup via run stub (second entry)')
b = go(0xF0000 + 0x7A02, fast, "IBM's Easy-Setup via F000:7A02 (first entry)")
sys.exit(0 if a and b else 1)
