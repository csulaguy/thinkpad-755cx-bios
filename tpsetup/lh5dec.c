/* SPDX-License-Identifier: GPL-2.0-only
 * LHA -lh5- decoder, real mode: input and output are linear addresses (< 1 MB),
 * read/written through FS. Canonical Huffman decoded bit by bit (count/symbol tables).
 */
#include "hw.h"
#include "lh5dec.h"

#define NC 510
#define NP 14
#define NT 19

static u32 in_lin;
static u32 bitbuf;      /* left-aligned */
static int bitcnt;

static void fill(void) {
    while (bitcnt <= 24) { bitbuf |= (u32)peekb(in_lin++) << (24 - bitcnt); bitcnt += 8; }
}
static unsigned getbits(int n) {
    unsigned v;
    if (!n) return 0;
    fill();
    v = bitbuf >> (32 - n);
    bitbuf <<= n; bitcnt -= n;
    return v;
}

struct huff { u16 count[17]; u16 sym[NC]; int single; };

static int build(struct huff *h, const u8 *len, int n) {
    u16 offs[17]; int i, l, left = 1;
    for (l = 0; l <= 16; l++) h->count[l] = 0;
    for (i = 0; i < n; i++) h->count[len[i]]++;
    h->count[0] = 0;
    for (l = 1; l <= 16; l++) { left <<= 1; left -= h->count[l]; if (left < 0) return -1; }
    offs[1] = 0;
    for (l = 1; l < 16; l++) offs[l + 1] = offs[l] + h->count[l];
    for (i = 0; i < n; i++) if (len[i]) h->sym[offs[len[i]]++] = i;
    h->single = -1;
    return 0;
}

static int decode(struct huff *h) {
    int code = 0, first = 0, index = 0, l;
    if (h->single >= 0) return h->single;
    for (l = 1; l <= 16; l++) {
        code |= getbits(1);
        if (code - h->count[l] < first) return h->sym[index + (code - first)];
        index += h->count[l]; first += h->count[l];
        first <<= 1; code <<= 1;
    }
    return -1;
}

static u8 lens[NC];
static struct huff ht, hc, hp;

static int read_pt(struct huff *h, int nn, int nbit, int ispecial) {
    int n = getbits(nbit), i = 0, c;
    if (n == 0) { h->single = getbits(nbit); return 0; }
    for (c = 0; c < nn; c++) lens[c] = 0;
    while (i < n) {
        c = getbits(3);
        if (c == 7) while (getbits(1)) c++;
        lens[i++] = c;
        if (i == ispecial) { c = getbits(2); while (c-- > 0) lens[i++] = 0; }
    }
    return build(h, lens, nn);
}

static int read_c(void) {
    int n = getbits(9), i = 0, c;
    if (n == 0) { hc.single = getbits(9); return 0; }
    for (c = 0; c < NC; c++) lens[c] = 0;
    while (i < n) {
        c = decode(&ht);
        if (c < 0) return -1;
        if (c <= 2) {
            if (c == 0) c = 1;
            else if (c == 1) c = getbits(4) + 3;
            else c = getbits(9) + 20;
            while (c-- > 0) lens[i++] = 0;
        } else lens[i++] = c - 2;
    }
    return build(&hc, lens, NC);
}

int lh5_decode(u32 src, u32 dst, u32 size) {
    u32 out = 0;
    in_lin = src; bitbuf = 0; bitcnt = 0;
    while (out < size) {
        unsigned bs = getbits(16);
        if (read_pt(&ht, NT, 5, 3) || read_c() || read_pt(&hp, NP, 4, -1)) return -1;
        while (bs-- && out < size) {
            int c = decode(&hc);
            if (c < 0) return -2;
            if (c < 256) pokeb(dst + out++, c);
            else {
                int ln = c - 256 + 3;
                int j = decode(&hp);
                u32 from;
                if (j < 0) return -3;
                if (j) j = (1 << (j - 1)) + getbits(j - 1);
                from = dst + out - j - 1;
                while (ln-- && out < size) pokeb(dst + out++, peekb(from++));
            }
        }
    }
    return 0;
}
