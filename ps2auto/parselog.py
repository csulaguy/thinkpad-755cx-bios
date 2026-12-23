#!/usr/bin/env python3
"""PS2LOG.TXT -> one block per PS2 command: PS2's reply (short) and the CMOS / SMAPI changes it made."""
import sys, re
txt = open(sys.argv[1], encoding='latin-1').read().replace('\r', '')
blocks = re.split(r'\n> ps2 ', txt)
for b in blocks[1:]:
    lines = b.split('\n')
    cmd = lines[0]
    reply = [l.strip() for l in lines[1:] if l.strip() and not l.startswith('  cmos') and not l.startswith('  smapi')
             and not l.startswith('  (no change)') and not l.startswith(';') and not l.startswith('====')]
    chg = [l.strip() for l in lines[1:] if l.startswith('  cmos') or l.startswith('  smapi')]
    end = next((i for i, l in enumerate(reply) if l.startswith('CMOS 00-FF')), len(reply))
    reply = reply[:end]
    short = ' | '.join(reply)[:160]
    print(f'## {cmd}\n   {short}')
    for c in chg: print('   ' + c)
