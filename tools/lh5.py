#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""LHA -lh5- raw stream codec (no archive headers), for IBM ThinkPad 7xx BIOS blobs.

  lh5.py d IN OUT ORIGSIZE     decode raw lh5 stream
  lh5.py e IN OUT              encode file to raw lh5 stream (prints packed size)
"""
import sys, heapq

NC, NP, NT, CBIT, PBIT, TBIT = 510, 14, 19, 9, 4, 5
DICBIT = 13
MAXMATCH, THRESHOLD = 256, 3


# ---------------------------------------------------------------- decoder
class BitReader:
    def __init__(s, d): s.d, s.p, s.bit = d, 0, 0
    def peek(s, n):
        v = 0
        for i in range(n):
            byte = s.p + ((s.bit + i) >> 3)
            b = s.d[byte] if byte < len(s.d) else 0
            v = (v << 1) | ((b >> (7 - ((s.bit + i) & 7))) & 1)
        return v
    def skip(s, n):
        s.bit += n; s.p += s.bit >> 3; s.bit &= 7
    def get(s, n):
        v = s.peek(n); s.skip(n); return v


def canon(lens):
    """symbol -> (code, len) canonical as LHa make_table (shorter codes first, by index)."""
    count = [0] * 17
    for l in lens:
        if l: count[l] += 1
    start = [0] * 18
    for i in range(1, 17):
        start[i + 1] = start[i] + (count[i] << (16 - i))
    if start[17] & 0xffff or (start[17] != 0x10000 and any(lens)):
        raise ValueError("incomplete/oversubscribed huffman table")
    codes = {}
    for sym, l in enumerate(lens):
        if l:
            codes[sym] = (start[l] >> (16 - l), l)
            start[l] += 1 << (16 - l)
    return codes


def dec_table(lens):
    return {(c, l): s for s, (c, l) in canon(lens).items()}


def read_sym(br, table, single):
    if single is not None:
        return single
    code = 0
    for l in range(1, 17):
        code = (code << 1) | br.get(1)
        s = table.get((code, l))
        if s is not None:
            return s
    raise ValueError("bad code")


def read_pt_len(br, nn, nbit, ispecial):
    n = br.get(nbit)
    if n == 0:
        return None, br.get(nbit)
    lens = [0] * nn
    i = 0
    while i < n:
        c = br.get(3)
        if c == 7:
            while br.get(1):
                c += 1
        lens[i] = c; i += 1
        if i == ispecial:
            k = br.get(2)
            for _ in range(k):
                lens[i] = 0; i += 1
    return lens, None


def read_c_len(br, tlens, tsingle):
    n = br.get(CBIT)
    if n == 0:
        return None, br.get(CBIT)
    tt = dec_table(tlens) if tlens else None
    lens = [0] * NC
    i = 0
    while i < n:
        c = read_sym(br, tt, tsingle)
        if c <= 2:
            if c == 0: c = 1
            elif c == 1: c = br.get(4) + 3
            else: c = br.get(CBIT) + 20
            for _ in range(c):
                lens[i] = 0; i += 1
        else:
            lens[i] = c - 2; i += 1
    return lens, None


def decode(data, origsize):
    br = BitReader(data)
    out = bytearray()
    while len(out) < origsize:
        bs = br.get(16)
        tl, ts = read_pt_len(br, NT, TBIT, 3)
        cl, cs = read_c_len(br, tl, ts)
        pl, ps = read_pt_len(br, NP, PBIT, -1)
        ct = dec_table(cl) if cl else None
        pt = dec_table(pl) if pl else None
        for _ in range(bs):
            c = read_sym(br, ct, cs)
            if c < 256:
                out.append(c)
            else:
                ln = c - 256 + THRESHOLD
                j = read_sym(br, pt, ps)
                if j:
                    j = (1 << (j - 1)) + br.get(j - 1)
                src = len(out) - j - 1
                for k in range(ln):
                    out.append(out[src + k])
            if len(out) >= origsize:
                break
    return bytes(out[:origsize])


# ---------------------------------------------------------------- encoder
class BitWriter:
    def __init__(s): s.out, s.acc, s.n = bytearray(), 0, 0
    def put(s, v, n):
        for i in range(n - 1, -1, -1):
            s.acc = (s.acc << 1) | ((v >> i) & 1); s.n += 1
            if s.n == 8:
                s.out.append(s.acc); s.acc = s.n = 0
    def flush(s):
        if s.n:
            s.out.append(s.acc << (8 - s.n)); s.acc = s.n = 0
        return bytes(s.out)


def huff_lens(freq, maxlen=16):
    syms = [i for i, f in enumerate(freq) if f]
    lens = [0] * len(freq)
    if len(syms) <= 1:
        return lens, (syms[0] if syms else 0)
    heap = [(freq[s], i, [s]) for i, s in enumerate(syms)]
    heapq.heapify(heap)
    uid = len(heap)
    while len(heap) > 1:
        f1, _, a = heapq.heappop(heap); f2, _, b = heapq.heappop(heap)
        for s in a + b: lens[s] += 1
        heapq.heappush(heap, (f1 + f2, uid, a + b)); uid += 1
    # length limit + make the code exactly complete (LHa requires Kraft == 1)
    for s in syms:
        if lens[s] > maxlen: lens[s] = maxlen
    full = 1 << maxlen
    K = sum(1 << (maxlen - lens[s]) for s in syms)
    order = sorted(syms, key=lambda s: freq[s])          # rarest first
    while K > full:
        for s in sorted(syms, key=lambda s: (-lens[s], freq[s])):
            if lens[s] < maxlen:
                K -= 1 << (maxlen - lens[s] - 1); lens[s] += 1; break
    while K < full:
        d = full - K
        for s in sorted(syms, key=lambda s: (-lens[s], -freq[s])):
            if lens[s] > 1 and (1 << (maxlen - lens[s])) <= d:
                K += 1 << (maxlen - lens[s]); lens[s] -= 1; break
        else:
            raise ValueError("cannot complete code")
    return lens, None


def write_pt_len(bw, lens, nbit, ispecial):
    n = len(lens)
    while n > 0 and lens[n - 1] == 0: n -= 1
    bw.put(n, nbit)
    i = 0
    while i < n:
        c = lens[i]; i += 1
        if c < 7:
            bw.put(c, 3)
        else:
            bw.put(7, 3); bw.put((1 << (c - 7)) - 1, c - 7); bw.put(0, 1)
        if i == ispecial:
            k = 0
            while k < 3 and i + k < n and lens[i + k] == 0: k += 1
            bw.put(k, 2); i += k


def c_len_tokens(clen):
    n = NC
    while n > 0 and clen[n - 1] == 0: n -= 1
    toks = []  # (tsym, extra_val, extra_bits)
    i = 0
    while i < n:
        if clen[i]:
            toks.append((clen[i] + 2, 0, 0)); i += 1; continue
        r = 0
        while i + r < n and clen[i + r] == 0: r += 1
        i += r
        if r <= 2:
            toks += [(0, 0, 0)] * r
        elif r <= 18:
            toks.append((1, r - 3, 4))
        elif r == 19:
            toks.append((0, 0, 0)); toks.append((1, 15, 4))
        else:
            toks.append((2, r - 20, CBIT))
    return n, toks


def lz_parse(data):
    """greedy+lazy LZ77 with hash chains; yields ('L',byte) / ('M',len,dist-1)."""
    n = len(data); win = 1 << DICBIT
    head = {}; prev = [-1] * n
    toks = []
    def longest(i):
        if i + THRESHOLD > n: return 0, 0
        key = data[i:i + 3]; j = head.get(key, -1)
        best, bd, tries = 0, 0, 256
        lim = min(MAXMATCH, n - i)
        while j >= 0 and i - j <= win - 1 and tries:
            if data[j + best:j + best + 1] == data[i + best:i + best + 1] if best < lim else False:
                l = 0
                while l < lim and data[j + l] == data[i + l]: l += 1
                if l > best:
                    best, bd = l, i - j
                    if l == lim: break
            j = prev[j]; tries -= 1
        return best, bd
    def insert(i):
        if i + 3 <= n:
            key = data[i:i + 3]; prev[i] = head.get(key, -1); head[key] = i
    i = 0
    while i < n:
        l, d = longest(i)
        if l >= THRESHOLD and i + 1 < n:
            insert(i)
            l2, d2 = longest(i + 1)
            if l2 > l:
                toks.append(('L', data[i])); i += 1
                l, d = l2, d2
            else:
                for k in range(1, l): insert(i + k)
                toks.append(('M', l, d - 1)); i += l; continue
            for k in range(0, l): insert(i + k)
            toks.append(('M', l, d - 1)); i += l; continue
        insert(i); toks.append(('L', data[i])); i += 1
    return toks


def lz_matches(data, tries=512):
    """per position: list of (len, dist) with increasing len, dist = smallest distance giving that len."""
    n = len(data); win = 1 << DICBIT
    head = {}; prev = [-1] * n
    out = [None] * n
    for i in range(n):
        ms = []
        if i + THRESHOLD <= n:
            key = data[i:i + 3]; j = head.get(key, -1)
            best, t = THRESHOLD - 1, tries
            lim = min(MAXMATCH, n - i)
            while j >= 0 and i - j <= win - 1 and t:
                if best < lim and data[j + best] == data[i + best]:
                    l = 0
                    while l < lim and data[j + l] == data[i + l]: l += 1
                    if l > best:
                        best = l; ms.append((l, i - j))
                        if l == lim: break
                j = prev[j]; t -= 1
            prev[i] = head.get(key, -1); head[key] = i
        out[i] = ms
    return out


def lz_parse_opt(data, matches, ccost, pcost):
    """minimum-bit parse for the given code lengths (cost tables in bits)."""
    n = len(data)
    INF = float('inf')
    cost = [INF] * (n + 1); cost[0] = 0
    how = [None] * (n + 1)
    dcost = {}
    for i in range(n):
        c0 = cost[i]
        if c0 == INF: continue
        cl = c0 + ccost[data[i]]
        if cl < cost[i + 1]: cost[i + 1] = cl; how[i + 1] = ('L', data[i])
        prevl = THRESHOLD - 1
        for l, d in matches[i]:
            pc = dcost.get(d)
            if pc is None:
                s, v, nb = psym(d - 1); pc = pcost[s] + nb; dcost[d] = pc
            lens = range(prevl + 1, l + 1) if l - prevl <= 24 else list(range(prevl + 1, prevl + 17)) + [l]
            for L in lens:
                c = c0 + ccost[L - THRESHOLD + 256] + pc
                if c < cost[i + L]: cost[i + L] = c; how[i + L] = ('M', L, d - 1)
            prevl = l
    toks = []; i = n
    while i > 0:
        t = how[i]; toks.append(t); i -= 1 if t[0] == 'L' else t[1]
    toks.reverse()
    return toks


def token_costs(toks):
    cf = [0] * NC; pf = [0] * NP
    for t in toks:
        if t[0] == 'L': cf[t[1]] += 1
        else: cf[t[1] - THRESHOLD + 256] += 1; pf[psym(t[2])[0]] += 1
    cl, _ = huff_lens([f + 1 for f in cf]); pl, _ = huff_lens([f + 1 for f in pf])
    return cl, pl


def psym(j):
    return (0, 0, 0) if j == 0 else (j.bit_length(), j - (1 << (j.bit_length() - 1)), j.bit_length() - 1)


def encode(data, blocksize=None, opt=True, passes=4):
    """opt: optimal parse (iterated with the code lengths of the previous parse) and the best of a few
    block sizes; about 6% smaller than greedy on IBM Easy-Setup. blocksize = tokens per Huffman block."""
    sizes = [blocksize] if blocksize else ([0x1800, 0x2000, 0x2800, 0x4000] if opt else [0x4000])
    toks = lz_parse(data)
    best = min((encode_toks(toks, bs) for bs in sizes), key=len)
    if not opt or not data:
        return best
    matches = lz_matches(data)
    for _ in range(passes):
        cl, pl = token_costs(toks)
        toks = lz_parse_opt(data, matches, cl, pl)
        e = min((encode_toks(toks, bs) for bs in sizes), key=len)
        if len(e) < len(best): best = e
    return best


def encode_toks(toks, blocksize):
    bw = BitWriter()
    for b in range(0, len(toks), blocksize):
        blk = toks[b:b + blocksize]
        cf = [0] * NC; pf = [0] * NP
        for t in blk:
            if t[0] == 'L': cf[t[1]] += 1
            else:
                cf[t[1] - THRESHOLD + 256] += 1; pf[psym(t[2])[0]] += 1
        cl, cs = huff_lens(cf)
        bw.put(len(blk), 16)
        if cs is not None:            # single c symbol
            bw.put(0, TBIT); bw.put(0, TBIT); bw.put(0, CBIT); bw.put(cs, CBIT)
        else:
            n, ctoks = c_len_tokens(cl)
            tf = [0] * NT
            for t in ctoks: tf[t[0]] += 1
            tl, ts = huff_lens(tf)
            if ts is not None:
                bw.put(0, TBIT); bw.put(ts, TBIT)
            else:
                write_pt_len(bw, tl, TBIT, 3)
            tc = canon(tl) if ts is None else {}
            bw.put(n, CBIT)
            for s, v, nb in ctoks:
                if ts is None: bw.put(*tc[s])
                if nb: bw.put(v, nb)
        pl, ps = huff_lens(pf)
        if not any(pf): ps = 0
        if ps is not None:
            bw.put(0, PBIT); bw.put(ps, PBIT)
        else:
            write_pt_len(bw, pl, PBIT, -1)
        cc = canon(cl) if cs is None else {}
        pc = canon(pl) if ps is None else {}
        for t in blk:
            if t[0] == 'L':
                if cs is None: bw.put(*cc[t[1]])
            else:
                if cs is None: bw.put(*cc[t[1] - THRESHOLD + 256])
                s, v, nb = psym(t[2])
                if ps is None: bw.put(*pc[s])
                if nb: bw.put(v, nb)
    return bw.flush()


if __name__ == '__main__':
    if sys.argv[1] == 'd':
        d = open(sys.argv[2], 'rb').read()
        open(sys.argv[3], 'wb').write(decode(d, int(sys.argv[4], 0)))
    elif sys.argv[1] == 'e':
        d = open(sys.argv[2], 'rb').read()
        e = encode(d)
        open(sys.argv[3], 'wb').write(e)
        print(len(e))
