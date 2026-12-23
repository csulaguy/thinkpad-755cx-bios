/* SPDX-License-Identifier: GPL-2.0-only
 * tpsetup: text-mode BIOS setup for IBM ThinkPad 7xx machines (755C/Cs and others), in the style of a 486-era AMI Hi-Flex
 * setup. It replaces the entry point of IBM's Easy-Setup (blob A); IBM's graphical Easy-Setup is
 * kept inside as an lh5 payload and is launched from the "EASY-SETUP" item.
 *
 * Settings that IBM only exposed through PS2.EXE are read and written through the BIOS's own
 * SMAPI interface (EAX=5380h, OUT to the port in CMOS 7Eh/7Fh), with the same register layouts
 * PS2.EXE uses (decoded from PS2.EXE, ThinkPad Utilities diskette, 1996).
 */
#include "hw.h"
#define TPSETUP_VER "1.31"          /* shown in the setup header and on the POST screen */
#include "lh5dec.h"

extern u32 payload_len, payload_unp, in_ebx, in_edi;
extern char payload_pn[8];
extern u16 in_es;
void tp_return_to_bios(void) __attribute__((noreturn));
void tp_chain_ibm(void) __attribute__((noreturn));
void tp_goto_7000(void) __attribute__((noreturn));
void tp_boot_hdd(void) __attribute__((noreturn));

#ifdef FLOPPY
static int log_status = -99;          /* LOG.TXT write: 0 ok, -99 not tried, else BIOS error */
#endif
#define PAYLOAD_LIN 0x50000u
#define IBM_LIN     0x10000u

/* ---------------------------------------------------------------- color schemes (F2/F3) */
struct scheme { const char *name; u8 n, hi, title, bar, val, help, dis; };
static const struct scheme schemes[] = {
    /*  name              text  bright title bar   value help  n/a */
    { "Blue",             0x1F, 0x1E, 0x1F, 0x4F, 0x1B, 0x1F, 0x18 },   /* white on blue, yellow items, red bar, cyan values */
    { "Blue/yellow",      0x1F, 0x1F, 0x1E, 0xE0, 0x1B, 0x17, 0x18 },   /* white on blue, yellow bar (tpsetup 1.30 default) */
    { "Black",            0x0F, 0x0F, 0x0E, 0x30, 0x0B, 0x07, 0x08 },   /* white/yellow/cyan on black */
    { "Black/cyan",       0x03, 0x0E, 0x0E, 0x30, 0x0E, 0x03, 0x08 },   /* cyan text, bright yellow bold, black on cyan bar */
    { "Classic blue",     0x17, 0x1F, 0x1F, 0x71, 0x1F, 0x17, 0x18 },
    { "Cyan",             0x30, 0x3F, 0x3F, 0x1F, 0x3F, 0x31, 0x38 },
    { "Grey",             0x70, 0x7F, 0x71, 0x1F, 0x71, 0x78, 0x78 },
    { "Monochrome",       0x07, 0x0F, 0x0F, 0x70, 0x0F, 0x07, 0x08 },
};
#define NSCHEMES (int)(sizeof(schemes) / sizeof(schemes[0]))
static int scheme_no;
#define C (&schemes[scheme_no])

/* ---------------------------------------------------------------- screen */
static void vput(int x, int y, char c, u8 a) {
    u32 p = 0xB8000u + (y * 80 + x) * 2;
    pokeb(p, c); pokeb(p + 1, a);
}
static void vstr(int x, int y, const char *s, u8 a) { while (*s && x < 80) vput(x++, y, *s++, a); }
static void vrect(int x0, int y0, int x1, int y1, char c, u8 a) {
    int x, y;
    for (y = y0; y <= y1; y++) for (x = x0; x <= x1; x++) vput(x, y, c, a);
}
static void vfill(int y0, int y1, u8 a) { vrect(0, y0, 79, y1, ' ', a); }
static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void vcenter(int y, const char *s, u8 a) { vstr(40 - slen(s) / 2, y, s, a); }
/* CP437 box: double (dbl=1) or single line */
static void vbox(int x0, int y0, int x1, int y1, int dbl, u8 a) {
    char h = dbl ? '\xCD' : '\xC4', v = dbl ? '\xBA' : '\xB3';
    int x, y;
    vput(x0, y0, dbl ? '\xC9' : '\xDA', a); vput(x1, y0, dbl ? '\xBB' : '\xBF', a);
    vput(x0, y1, dbl ? '\xC8' : '\xC0', a); vput(x1, y1, dbl ? '\xBC' : '\xD9', a);
    for (x = x0 + 1; x < x1; x++) { vput(x, y0, h, a); vput(x, y1, h, a); }
    for (y = y0 + 1; y < y1; y++) { vput(x0, y, v, a); vput(x1, y, v, a); }
}
static void cursor_off(void) { struct regs r = {0}; r.eax = 0x0100; r.ecx = 0x2000; bios_int(0x10, &r); }
static void set_text_mode(void) {
    struct regs r = {0};
    r.eax = 0x0003; bios_int(0x10, &r);
    r = (struct regs){0}; r.eax = 0x1003; r.ebx = 0; bios_int(0x10, &r);   /* bit 7 = bright background, not blink */
    cursor_off();
}
static u16 getkey(void) { struct regs r = {0}; r.eax = 0; bios_int(0x16, &r); return r.eax & 0xFFFF; }
static int key_waiting(void) { struct regs r = {0}; r.eax = 0x0100; bios_int(0x16, &r); return !(r.flags & 0x40); }

/* tiny formatter: %s %u %d %x, width with zero pad, %c */
static char *fmt_u(char *o, u32 v, int base, int w, char pad) {
    char t[12]; int n = 0;
    do { int d = v % base; t[n++] = d < 10 ? '0' + d : 'A' + d - 10; v /= base; } while (v);
    while (n < w) t[n++] = pad;
    while (n) *o++ = t[--n];
    return o;
}
static void sfmt(char *o, const char *f, const u32 *a) {
    while (*f) {
        if (*f != '%') { *o++ = *f++; continue; }
        f++;
        { char pad = ' '; int w = 0, left = 0;
          if (*f == '-') { left = 1; f++; }
          if (*f == '0') { pad = '0'; f++; }
          while (*f >= '0' && *f <= '9') w = w * 10 + *f++ - '0';
          switch (*f++) {
          case 'u': case 'd': o = fmt_u(o, *a++, 10, w, pad); break;
          case 'x': o = fmt_u(o, *a++, 16, w, pad); break;
          case 'X': { char *p0 = o; o = fmt_u(o, *a++, 16, w, pad); for (; p0 < o; p0++) if (*p0 >= 'a' && *p0 <= 'f') *p0 -= 32; break; }
          case 'c': *o++ = (char)*a++; break;
          case 's': { const char *s = (const char *)*a++; int n = 0;
                      if (!left) { int l = slen(s); while (l++ < w) *o++ = ' '; }
                      while (s[n]) *o++ = s[n++];
                      if (left) while (n++ < w) *o++ = ' ';
                      break; }
          }
        }
    }
    *o = 0;
}
#define LINE(x, y, a, f, ...) do { char _b[100]; u32 _v[] = { 0, ##__VA_ARGS__ }; sfmt(_b, f, _v + 1); vstr(x, y, _b, a); } while (0)
#define SFMT(buf, f, ...) do { u32 _v[] = { 0, ##__VA_ARGS__ }; sfmt(buf, f, _v + 1); } while (0)

/* which ThinkPad: picked by the BIOS part number at F000:0000.
 * kind: MK_CE = 512 KB-chip models (91G2006, window sel 3 -> 00000 .. 0 -> 60000, chipset idx 20Fh too);
 *       MK_C  = 755C and 355/360 (256 KB chip, sel 0 -> 00000, sel 1 -> 20000, idx 200h only, as their BIOS does);
 *       MK_SL  = 750/750C/750P (486SL): CMOS settings like the 755C, own map and second checksum (see v_read);
 *       MK_UNK = anything else (750Ce: no settings yet). */
enum { MK_UNK, MK_CE, MK_C, MK_SL };
#ifdef NO_C    /* 760 ROM build: the 755C/360 CMOS code left out (room in the 760's flash is short too) */
#define IS_C 0
#else
#define IS_C (M->kind == MK_C)
#endif
#ifdef NO_SL   /* 755C/360 ROM build: the 750 code left out (the 360's flash has no room for it) */
#define IS_SL 0
#else
#define IS_SL (M->kind == MK_SL)
#endif
#ifndef NAME_91G2006
#define NAME_91G2006 "91G2006"      /* name of the 512 KB-chip model, set by the build that supports it */
#endif
struct machine { const char *pn, *name; int kind; u8 model, rw; };   /* model = byte at F000:FFFE; rw = settings writes checked on hardware */
static const struct machine machines[] = {
    { "91G2006", NAME_91G2006,     MK_CE,  0xFC, 1 },
    { "91G1533", "755C/755Cs",     MK_C,   0xF8, 1 },
    { "91G1534", "355/360",        MK_C,   0xF8, 1 },   /* CMOS map = 755C's, checked with PS2 on a 360CSE */
    { "91G1719", "750/750C/750P",  MK_SL,  0xF8, 1 },   /* CMOS map from PS2.EXE on a 750 (59G3970) */
    { "59G3970", "750/750C/750P",  MK_SL,  0xF8, 1 },   /* the 750's original 12/20/93 BIOS, same board and map */
    { "91G1720", "750Ce",          MK_UNK, 0xF8, 0 },
    { "xxxxxxx", "760E/ED/EL",     MK_CE,  0xFC, 1 },   /* IBM's 760 BIOS (1999) leaves the part number as "xxxxxxx" */
    { 0,         "(unknown model)", MK_UNK, 0, 0 },
};
static const struct machine *M = &machines[0];
static int same_pn(const char *a, const char *b) { int i; for (i = 0; i < 7; i++) if (a[i] != b[i]) return 0; return 1; }
static int is_360(void) { return M->pn && same_pn(M->pn, "91G1534"); }
static int is_760(void) { return M->pn && same_pn(M->pn, "xxxxxxx"); }
static int c_sums_ok = 1;   /* 755C/360: both CMOS checksums matched our formulas at start-up */
static int settings_ro(void) { return !M->rw || ((IS_C || IS_SL) && !c_sums_ok); }

/* ---------------------------------------------------------------- CPU */
static int cpu_is_486(void) {
    u32 a, b;      /* AC flag (bit 18) can be toggled only on 486+ */
    __asm__ volatile(
        "pushfl\n\tpopl %0\n\tmovl %0,%1\n\txorl $0x40000,%0\n\tpushl %0\n\tpopfl\n\t"
        "pushfl\n\tpopl %0\n\tpushl %1\n\tpopfl" : "=&r"(a), "=&r"(b));
    return ((a ^ b) & 0x40000) != 0;
}
static int has_cpuid(void) {
    u32 a, b;
    __asm__ volatile(
        "pushfl\n\tpopl %0\n\tmovl %0,%1\n\txorl $0x200000,%0\n\tpushl %0\n\tpopfl\n\t"
        "pushfl\n\tpopl %0\n\tpushl %1\n\tpopfl" : "=&r"(a), "=&r"(b));
    return ((a ^ b) & 0x200000) != 0;
}
static void cpuid(u32 leaf, u32 *a, u32 *b, u32 *c, u32 *d) {
    __asm__ volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(leaf));
}
static u32 cpu_sig(void) { u32 a = 0, b, c, d; if (has_cpuid()) cpuid(1, &a, &b, &c, &d); return a; }
static int cpu_has_tsc(void) { u32 a, b, c, d; if (!has_cpuid()) return 0; cpuid(1, &a, &b, &c, &d); return (d >> 4) & 1; }
static u32 rdtsc_lo(void) { u32 lo, hi; __asm__ volatile(".byte 0x0f,0x31" : "=a"(lo), "=d"(hi)); return lo; }

/* CPU clock over a 50 ms PIT channel 2 window: TSC on the Pentium, LOOP count on the 486
 * (a taken LOOP is 7 clocks on the 486). These machines came with a 486DX4 or a Pentium. */
static u32 cpu_mhz_raw(void) {
    u32 n = 0, t0 = 0, t1 = 0; u16 cnt = 59659;
    int tsc = cpu_has_tsc();
    u8 p61 = inb(0x61);
    cli();
    outb(0x61, (p61 & ~0x02) | 0x01);
    outb(0x43, 0xB0);
    outb(0x42, cnt & 0xFF); outb(0x42, cnt >> 8);
    outb(0x61, p61 & ~0x03); outb(0x61, (p61 & ~0x02) | 0x01);
    if (tsc) {
        t0 = rdtsc_lo();
        while (!(inb(0x61) & 0x20)) ;
        t1 = rdtsc_lo();
    } else do {
        u32 k = 1000;
        __asm__ volatile("1: loop 1b" : "+c"(k));
        n++;
    } while (!(inb(0x61) & 0x20));
    outb(0x61, p61);
    sti();
    if (tsc) return (t1 - t0) / 50000u;
    return (n * 1000u * 7u) / 50000u;
}
/* raw 486 timing counts for the log: inner loops of 1000 over the 50 ms PIT window */
static u32 cpu_count(int dec) {
    u32 n = 0; u16 cnt = 59659;
    u8 p61 = inb(0x61);
    cli();
    outb(0x61, (p61 & ~0x02) | 0x01);
    outb(0x43, 0xB0);
    outb(0x42, cnt & 0xFF); outb(0x42, cnt >> 8);
    outb(0x61, p61 & ~0x03); outb(0x61, (p61 & ~0x02) | 0x01);
    do {
        u32 k = 1000;
        if (dec) __asm__ volatile("1: decl %0\n\tjnz 1b" : "+r"(k));
        else __asm__ volatile("1: loop 1b" : "+c"(k));
        n++;
    } while (!(inb(0x61) & 0x20));
    outb(0x61, p61);
    sti();
    return n;
}
static u32 mhz_cache;
static u32 cpu_mhz(void) {
    if (!mhz_cache) {
        u32 m = cpu_mhz_raw();
        static const u16 std[] = { 25, 33, 50, 66, 75, 90, 100, 120, 133, 150, 166, 200 };   /* round to the rated speed if close */
        int i;
        for (i = 0; i < (int)(sizeof(std) / 2); i++) if (m + 4 >= std[i] && m <= std[i] + 4u) m = std[i];
        mhz_cache = m;
    }
    return mhz_cache;
}
static const char *cpu_name(void) {
    u32 s = cpu_sig(), fam = (s >> 8) & 15, model = (s >> 4) & 15;
    if (!cpu_is_486()) return "386";
    if (!s) return "486 (no CPUID)";
    if (fam == 5) { u32 a, b, c, d; cpuid(1, &a, &b, &c, &d); return (d >> 23) & 1 ? "Pentium MMX" : "Pentium"; }
    if (fam == 4 && model == 8) return "486DX4";
    if (fam == 4 && model == 3) return "486DX2";
    if (fam == 4) return "486";
    return "Unknown";
}

/* ---------------------------------------------------------------- disks */
struct ata {
    char model[41];
    u16 cyl, heads, spt;          /* default geometry, words 1/3/6 */
    u16 ccyl, cheads, cspt;       /* current geometry, words 54-56 */
    int cur_valid, lba;
    u32 sectors;
};
static int ata_identify(u16 base, int slave, struct ata *a) {
    int i; u32 t;
    u16 w[256];
    if (inb(base + 7) == 0xFF) return 0;
    outb(base + 6, slave ? 0xB0 : 0xA0);
    for (t = 0; t < 100000 && (inb(base + 7) & 0x80); t++) ;
    if (slave && !(inb(base + 7) & 0x40)) return 0;
    outb(base + 7, 0xEC);
    for (t = 0; t < 1000000; t++) {
        u8 s = inb(base + 7);
        if (s == 0 || s == 0xFF) return 0;
        if (s & 0x01) return 0;
        if (!(s & 0x80) && (s & 0x08)) break;
    }
    if (t == 1000000) return 0;
    for (i = 0; i < 256; i++) w[i] = inw(base);
    for (i = 0; i < 20; i++) { a->model[i * 2] = w[27 + i] >> 8; a->model[i * 2 + 1] = w[27 + i] & 0xFF; }
    a->model[40] = 0;
    for (i = 39; i >= 0 && a->model[i] == ' '; i--) a->model[i] = 0;
    a->cyl = w[1]; a->heads = w[3]; a->spt = w[6];
    a->cur_valid = w[53] & 1;
    a->ccyl = w[54]; a->cheads = w[55]; a->cspt = w[56];
    a->lba = (w[49] >> 9) & 1;
    a->sectors = a->lba ? (w[60] | ((u32)w[61] << 16)) : (u32)w[1] * w[3] * w[6];
    return 1;
}
static int bios_geom(u8 drv, u32 *c, u32 *h, u32 *s) {
    struct regs r = {0};
    r.eax = 0x0800; r.edx = drv;
    bios_int(0x13, &r);
    if ((r.flags & 1) || ((r.eax >> 8) & 0xFF)) return 0;
    *c = (((r.ecx >> 8) & 0xFF) | ((r.ecx & 0xC0) << 2)) + 1;
    *s = r.ecx & 0x3F;
    *h = ((r.edx >> 8) & 0xFF) + 1;
    return 1;
}
static struct ata disk[2];
static int disk_ok[2], disks_probed;
static void probe_disks(void) {
    int n;
    if (disks_probed) return;
    for (n = 0; n < 2; n++) disk_ok[n] = ata_identify(0x1F0, n, &disk[n]);
    disks_probed = 1;
}

/* ---------------------------------------------------------------- SMAPI */
struct smreq { u32 eax, ebx, ecx, edx, esi, edi, cf; };
int smapi_call(struct smreq *r);   /* bios.S; returns AH */
static u16 smi_port;
static int smi_dead;          /* stays busy every time: stop asking (else startup crawls) */
/* 750 (486SL): PS2.EXE (machine class 1, model F861) takes the SMI port from bytes 7Eh/7Fh of the 82360SL's
 * second NVRAM bank (index port 74h, data 76h) and uses the old 8xxxh SMAPI functions; errors come back as CF only */
static u8 nv2_read(u8 i) {
    u8 v;
    __asm__ volatile("pushf; cli; outb %1, $0x74; outb %1, $0x4f; inb $0x76, %0; outb %0, $0x4f; popf" : "=a"(v) : "a"(i));
    return v;
}
static int sm_sl(struct smreq *r, u16 bx) {
    if (bx != 0x8600 && bx != 0x8601) return 0x86;   /* only the calls tpsetup has traced in PS2 (device state get/set) */
    if (!smi_port) smi_port = nv2_read(0x7E) | (nv2_read(0x7F) << 8);
    if (!smi_port || smi_port == 0xFFFF) return 0x86;
    r->eax = 0x5380; r->ebx = bx; r->edx = smi_port; r->cf = 1;
    smapi_call(r);
    return r->cf ? 0x91 : 0;
}
static int sm(struct smreq *r, u16 bx) {
    int i, ah = 0x86;
    if (IS_SL) return sm_sl(r, bx);
    if (M->kind == MK_UNK) return 0x86;  /* unknown machine: never poke a port we are not sure of */
    /* MK_CE models: SMI port from CMOS 7E/7Fh. 755C and 360: their POST fixes the SMI trap at 15EEh
       (chipset idx 103h, F000:0E1F in 91G1533) and PS2.EXE calls 15EEh directly; CMOS 7E/7Fh means something else there */
    if (!smi_port) smi_port = IS_C ? 0x15EE : (cmos_read(0x7E) | (cmos_read(0x7F) << 8));
    if (!smi_port || smi_port == 0xFFFF || smi_dead) return 0x86;
    for (i = 0; i < 20; i++) {
        r->eax = 0x5380; r->ebx = bx; r->edx = smi_port;
        ah = smapi_call(r);
        if (ah != 0x53) break;                   /* 'S' = busy: retry like PS2.EXE does */
        { u16 t = peekw(0x46C); u32 spin = 0; while ((u16)(peekw(0x46C) - t) < 2 && ++spin < 3000000u) ; }
    }
    if (ah == 0x53) smi_dead = 1;
    return ah;
}
/* a get: fresh struct with CL/CH (and SI) preset */
static int smget(struct smreq *r, u16 bx, u16 cx) {
    *r = (struct smreq){0};
    r->ecx = cx;
    return sm(r, bx);
}
static int on_ac(void) { struct smreq r; if (smget(&r, 0x0007, 0)) return 1; return (r.ecx >> 8) & 4 ? 1 : 0; }

/* ---------------------------------------------------------------- settings */
enum { K_HDR, K_LIST, K_MIN, K_DATE, K_TIME, K_INFO };
enum {
    S_DATE, S_TIME,
    S_PM_AC, S_PM_BAT, S_SUS_AC, S_SUS_BAT, S_LCD_AC, S_LCD_BAT, S_HDD_AC, S_HDD_BAT, S_STB_AC, S_STB_BAT,
    S_TIMER, S_COVER, S_HSW, S_LBAT, S_S2H, S_SAFE, S_RI,
    S_DISP, S_EXP, S_MODE3X, S_BRIGHT,
    S_LPT_EN, S_LPT_ADDR, S_LPT_MODE, S_LPT_DMA, S_SER, S_IR, S_CARD, S_BEEP, S_FN,
    /* 755CE/CD/CV/CX Mwave: CMOS 27h DSP, 28h modem, 29h MIDI, 2Ah SoundBlaster (PS2 on a 755CX + SMAPIWIN.DLL) */
    S_MW_DSP, S_MW_ADDR, S_MW_IRQ, S_MW_DMA, S_MW_SB, S_MW_SBADDR, S_MW_SBIRQ, S_MW_SBDMA,
    S_MW_MIDI, S_MW_MIDIADDR, S_MW_MIDIIRQ, S_MW_MODEM, S_MW_MODEMPORT,
    /* 755CE infrared and serial port resources: CMOS 24h-26h, 21h (PS2 + SMAPIWIN.DLL rows 10-12, 02) */
    S_CE_SERADDR, S_CE_IR, S_CE_IRCOM, S_CE_IRIRQ, S_CE_IRFIR, S_CE_IRDMA, S_CE_IRWIN, S_CE_IRMODE,
    /* 20h bit5 TrackPoint off, bit1 joystick on; 2Ch bit0 enhanced video on, bits1-4 its IRQ (SMAPIWIN.DLL) */
    S_CE_TPOINT, S_CE_JOY, S_CE_EVID, S_CE_EVIRQ,
    /* 755C/360 only (CMOS, mapped with PS2.EXE on a 755C). Per-mode blocks are High, Medium, Low, AC like CMOS 50h.. */
    S_C_VEXP, S_C_STBY, S_C_LOWB, S_C_SLED, S_C_KRATE, S_C_TPOINT, S_C_AUDIO, S_C_AIRQ, S_C_VOL,
    S_C_SPD0, S_C_SPD1, S_C_SPD2, S_C_SPD3, S_C_HDD0, S_C_HDD1, S_C_HDD2, S_C_HDD3,
    S_C_LCD0, S_C_LCD1, S_C_LCD2, S_C_LCD3, S_C_SUS0, S_C_SUS1, S_C_SUS2, S_C_SUS3, S_C_DDC,
    /* not stored: the profile picker and four rows that show/edit the picked profile's S_C_SPDx/SUSx/LCDx/HDDx */
    S_C_SUMT,      /* tpsetup's own: boot summary delay, CMOS 76h (see boot_delay) */
    S_C_PROF, S_C_PSPD, S_C_PSUS, S_C_PLCD, S_C_PHDD,
    S_NONE
};
#ifndef C_ONLY
static const char *const o_pm[] = { "High Performance", "Automatic", "Customized" };
#endif
static const char *const o_ed[] = { "Disabled", "Enabled" };
static const char *const o_sh[] = { "Suspend", "Hibernation" };
#ifndef C_ONLY
static const char *const o_s2h[] = { "Disabled", "30 Min", "60 Min", "90 Min" };
#endif
static const char *const o_disp[] = { "LCD", "CRT", "LCD + CRT" };
#ifndef C_ONLY
static const char *const o_exp[] = { "Off", "Vertical", "Horiz + Vertical" };
static const char *const o_bri[] = { "Economy", "Normal" };
#endif
static const char *const o_addr[] = { "3BCh LPT1 IRQ7", "378h LPT2 IRQ7", "278h LPT3 IRQ5" };
static const char *const o_mode[] = { "Output only", "Bi-directional", "EPP" };
static const char *const o_onoff[] = { "Off", "On" };
#ifndef C_ONLY
static const char *const o_mwaddr[] = { "4E30h", "8E30h", "CE30h" };
static const char *const o_mwirq[] = { "IRQ 5", "IRQ 7", "IRQ 10", "IRQ 11", "IRQ 15" };
static const char *const o_sbirq[] = { "IRQ 5", "IRQ 7", "IRQ 10", "IRQ 11" };
static const char *const o_midiaddr[] = { "330h", "300h" };
static const char *const o_midiirq[] = { "None", "IRQ 5", "IRQ 7", "IRQ 10", "IRQ 11" };
static const char *const o_mdmport[] = { "COM1 3F8h IRQ 4", "COM2 2F8h IRQ 3", "COM3 3E8h IRQ 4", "COM4 2E8h IRQ 3" };
static const char *const o_ircom[] = { "3F8h", "2F8h", "3E8h", "2E8h" };
static const char *const o_irirq[] = { "IRQ 3", "IRQ 4", "IRQ 5", "IRQ 10", "IRQ 11", "IRQ 15" };
static const char *const o_irfir[] = { "1A0h", "1B0h", "1C0h", "1D0h" };
static const char *const o_irwin[] = { "Front", "Rear", "Both" };
static const char *const o_irmode[] = { "ThinkPad/IrDA", "Sharp" };
#ifndef FLOPPY
static const char *const o_evirq[] = { "IRQ 5", "IRQ 7", "IRQ 9", "IRQ 10", "IRQ 11", "IRQ 15" };
static const u8 evirq[] = { 5, 7, 9, 10, 11, 15 };
#endif
static const char *const o_mwdma[] = { "DMA 1", "DMA 6", "DMA 7" };
static const char *const o_sbaddr[] = { "220h", "240h" };
static const char *const o_sbdma[] = { "DMA 0", "DMA 1", "DMA 6", "DMA 7" };
#endif
static const char *const o_spd[] = { "Fast", "Medium", "Slow" };
static const char *const o_kr[] = { "Normal", "Fast" };
static const char *const o_irq[] = { "IRQ 5", "IRQ 10", "IRQ 11", "IRQ 15", "Disabled" };
static const char *const o_sumt[] = { "2 s", "3 s", "5 s", "10 s", "15 s", "20 s", "30 s" };
static const u8 sumt_s[] = { 2, 3, 5, 10, 15, 20, 30 };
static const char *const o_prof[] = { "AC", "Battery High", "Battery Medium", "Battery Low" };
static const char *const o_vol[] = { "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10" };

struct setting {
    const char *name; u8 kind, id, nopt, max;
    const char *const *opt;
    const char *help;
};
#define L(n, id, o, h) { n, K_LIST, id, sizeof(o) / sizeof(o[0]), 0, o, h }
#define M(n, id, mx, h) { n, K_MIN, id, 0, mx, 0, h }
#define HDR(n, h) { n, K_HDR, S_NONE, 0, 0, 0, h }
static const struct setting set[] = {
    HDR("Date and Time", "Set the date and the time of the real-time clock"),
    { "Date (mm/dd/yyyy)", K_DATE, S_DATE, 0, 0, 0, "Press Enter to change the date. It is written to the clock at once." },
    { "Time (hh:mm:ss)", K_TIME, S_TIME, 0, 0, 0, "Press Enter to change the time. It is written to the clock at once." },
    HDR("Power Management", "Power modes, suspend, hibernation and the idle timers"),
#ifndef C_ONLY
    L("Power Mode on AC", S_PM_AC, o_pm, "High Performance and Automatic use IBM's fixed timers. Customized uses the timers below."),
    L("Power Mode on Battery", S_PM_BAT, o_pm, "Same choice for battery operation."),
    M("Suspend Timer, AC", S_SUS_AC, 60, "Minutes idle before suspend (or hibernation, see Timer Action) in Customized mode. 0 = never."),
    M("Suspend Timer, Battery", S_SUS_BAT, 60, "Minutes idle before suspend on battery in Customized mode. 0 = never."),
    M("Screen Off Timer, AC", S_LCD_AC, 60, "Minutes without input before the LCD turns off, Customized mode. 0 = never."),
    M("Screen Off Timer, Battery", S_LCD_BAT, 60, "Minutes without input before the LCD turns off on battery. 0 = never."),
    M("Hard Disk Timer, AC", S_HDD_AC, 20, "Minutes idle before the hard disk spins down, Customized mode. 0 = never."),
    M("Hard Disk Timer, Battery", S_HDD_BAT, 20, "Minutes idle before the hard disk spins down on battery. 0 = never."),
    M("Standby Timer, AC", S_STB_AC, 15, "Minutes idle before standby (disk off, screen off, CPU slowed). 0 = never."),
    M("Standby Timer, Battery", S_STB_BAT, 15, "Minutes idle before standby on battery. 0 = never."),
    L("Timer Action", S_TIMER, o_sh, "What the suspend timer does. Hibernation needs a hibernation file."),
#endif
    L("Suspend When Lid Closed", S_COVER, o_ed, "Disabled = closing the lid never suspends the computer."),
#ifndef C_ONLY
    L("Power Switch Hibernates", S_HSW, o_ed, "Enabled = the power switch puts the computer into hibernation."),
#endif
    L("Low Battery Action", S_LBAT, o_sh, "What happens when the battery runs low."),
#ifndef C_ONLY
    L("Suspend to Hibernation", S_S2H, o_s2h, "Go from suspend to hibernation after this long. Needs a hibernation file."),
    L("RediSafe Suspend", S_SAFE, o_ed, "Save memory to the hibernation file on every suspend. Needs a hibernation file."),
#endif
    L("Resume on Modem Ring", S_RI, o_ed, "Wake from suspend on an incoming call."),
    L("Auto Standby", S_C_STBY, o_ed, "Go to standby (disk and screen off, CPU slowed) when the computer is idle."),
    L("Power Profile", S_C_PROF, o_prof, "Pick the profile the four rows below show and change: AC, or battery High/Medium/Low (Fn+F11 picks the battery one)."),
    L("  CPU Speed", S_C_PSPD, o_spd, ""),
    M("  Suspend Timer", S_C_PSUS, 60, ""),
    M("  Screen Off Timer", S_C_PLCD, 60, ""),
    M("  Hard Disk Timer", S_C_PHDD, 20, ""),
    L("CPU Speed, AC", S_C_SPD3, o_spd, "Processor speed on AC power."),
    L("CPU Speed, Batt High", S_C_SPD0, o_spd, "Processor speed in battery High power mode."),
    L("CPU Speed, Batt Med", S_C_SPD1, o_spd, "Processor speed in battery Medium power mode."),
    L("CPU Speed, Batt Low", S_C_SPD2, o_spd, "Processor speed in battery Low power mode."),
    M("Suspend Timer, AC", S_C_SUS3, 60, "Minutes idle before suspend on AC power. 0 = never."),
    M("Suspend Timer, Batt High", S_C_SUS0, 60, "Minutes idle before suspend, battery High mode. 0 = never."),
    M("Suspend Timer, Batt Med", S_C_SUS1, 60, "Minutes idle before suspend, battery Medium mode. 0 = never."),
    M("Suspend Timer, Batt Low", S_C_SUS2, 60, "Minutes idle before suspend, battery Low mode. 0 = never."),
    M("Screen Off Timer, AC", S_C_LCD3, 60, "Minutes without input before the screen turns off on AC power. 0 = never."),
    M("Screen Off, Batt High", S_C_LCD0, 60, "Minutes without input before the screen turns off, battery High mode. 0 = never."),
    M("Screen Off, Batt Med", S_C_LCD1, 60, "Minutes without input before the screen turns off, battery Medium mode. 0 = never."),
    M("Screen Off, Batt Low", S_C_LCD2, 60, "Minutes without input before the screen turns off, battery Low mode. 0 = never."),
    M("Hard Disk Timer, AC", S_C_HDD3, 20, "Minutes idle before the hard disk spins down on AC power. 0 = never."),
    M("Hard Disk, Batt High", S_C_HDD0, 20, "Minutes idle before the hard disk spins down, battery High mode. 0 = never."),
    M("Hard Disk, Batt Med", S_C_HDD1, 20, "Minutes idle before the hard disk spins down, battery Medium mode. 0 = never."),
    M("Hard Disk, Batt Low", S_C_HDD2, 20, "Minutes idle before the hard disk spins down, battery Low mode. 0 = never."),
    HDR("Display", "LCD and external monitor, screen expansion, text mode"),
    L("Display Device", S_DISP, o_disp, "Where video goes at power-on: internal LCD, external CRT, or both."),
#ifndef C_ONLY
    L("Screen Expansion", S_EXP, o_exp, "Stretch text and low-resolution modes to fill the LCD. Read-only for now: set it in Easy Setup."),
#endif
    L("Screen Expansion ", S_C_VEXP, o_onoff, "Stretch text and low-resolution modes to fill the LCD."),
#ifndef C_ONLY
    L("100x37 Text Mode (Mode 3)", S_MODE3X, o_onoff, "Use a 100 by 37 character DOS text mode. Some DOS programs do not like it."),
    L("LCD Brightness", S_BRIGHT, o_bri, "Economy dims the backlight to save battery."),
#endif
    HDR("Ports and Devices", "Serial, parallel and infrared ports, PC Cards, beeps, keyboard, audio"),
    L("Parallel Port", S_LPT_EN, o_ed, "Turn the parallel port on or off."),
    L("Parallel Port Address", S_LPT_ADDR, o_addr, "I/O address and IRQ of the parallel port. EPP cannot be used at 3BCh."),
    L("Parallel Port Mode", S_LPT_MODE, o_mode, "Output only (SPP), bi-directional (PS/2) or EPP (no ECP on these machines). Takes effect after restart."),
    L("Serial Port", S_SER, o_ed, "Turn the serial port on or off."),
#ifndef C_ONLY
    L("Serial Port Address", S_CE_SERADDR, o_mdmport, ""),
#endif
#ifndef C_ONLY
    L("Infrared Power", S_IR, o_ed, "Power to the infrared port."),
    L("Infrared Port", S_CE_IR, o_ed, ""),
    L("Infrared Address", S_CE_IRCOM, o_ircom, ""),
    L("Infrared IRQ", S_CE_IRIRQ, o_irirq, ""),
    L("Infrared Fast IR", S_CE_IRFIR, o_irfir, ""),
    L("Infrared DMA 0/3", S_CE_IRDMA, o_ed, ""),
    L("Infrared Window", S_CE_IRWIN, o_irwin, ""),
    L("Infrared Mode", S_CE_IRMODE, o_irmode, ""),
    L("PC Card Slots", S_CARD, o_ed, "Power to the PC Card (PCMCIA) slots."),
#endif
    L("System Beeps", S_BEEP, o_ed, "Power management, warning and alarm beeps."),
#ifndef C_ONLY
    L("Sticky Fn Key", S_FN, o_ed, "Use Fn without holding it down."),
#endif
#ifndef C_ONLY
    HDR("Mwave", "Mwave DSP, SoundBlaster, MIDI and modem. Restart to apply."),
    L("Mwave DSP", S_MW_DSP, o_ed, ""),
    L("DSP Address", S_MW_ADDR, o_mwaddr, ""),
    L("DSP IRQ", S_MW_IRQ, o_mwirq, ""),
    L("DSP DMA", S_MW_DMA, o_mwdma, ""),
    L("SoundBlaster", S_MW_SB, o_ed, ""),
    L("SoundBlaster Address", S_MW_SBADDR, o_sbaddr, ""),
    L("SoundBlaster IRQ", S_MW_SBIRQ, o_sbirq, ""),
    L("SoundBlaster DMA", S_MW_SBDMA, o_sbdma, ""),
    L("MIDI (MPU-401)", S_MW_MIDI, o_ed, ""),
    L("MIDI Address", S_MW_MIDIADDR, o_midiaddr, ""),
    L("MIDI IRQ", S_MW_MIDIIRQ, o_midiirq, ""),
    L("Modem", S_MW_MODEM, o_ed, ""),
    L("Modem Port", S_MW_MODEMPORT, o_mdmport, ""),
#ifndef FLOPPY                  /* ROM only: the all-models floppy build is at its 64 KB limit */
    L("TrackPoint", S_CE_TPOINT, o_ed, ""),
    HDR("755CD Only", "Joystick port and enhanced video (video in/out). Restart to apply."),
    L("Joystick Port", S_CE_JOY, o_ed, ""),
    L("Enhanced Video", S_CE_EVID, o_ed, ""),
    L("Enhanced Video IRQ", S_CE_EVIRQ, o_evirq, ""),
#endif
#endif
    L("Low Battery Beeps", S_C_LOWB, o_ed, "Beep when the battery indicator turns orange."),
    L("Speaker Indicator", S_C_SLED, o_ed, "Blink the speaker icon on the indicator panel when the speaker sounds."),
    L("Speaker Volume", S_C_VOL, o_vol, "Speaker volume, 0 to 10. Fn+F5/F6 change it too."),
    L("Keyboard Repeat Rate", S_C_KRATE, o_kr, "Typematic rate."),
    L("TrackPoint", S_C_TPOINT, o_ed, "Turn the TrackPoint on or off. Takes effect after restart."),
    L("Audio", S_C_AUDIO, o_ed, "Built-in audio on or off."),
    L("UltraBay Serial Device", S_C_DDC, o_ed, "Turn the serial device in the diskette drive bay (UltraBay) on or off."),
    L("Audio IRQ", S_C_AIRQ, o_irq, "Interrupt for the built-in audio. IRQ 15 can conflict with the PC Card slots under OS/2."),
    HDR("Boot", "How long the boot summary waits for F1"),
    L("Boot Summary Delay", S_C_SUMT, o_sumt, "How long the summary screen at power-on waits for F1 (setup) before booting. Enter boots at once."),
};
#define NSET (int)(sizeof(set) / sizeof(set[0]))
static int val[S_NONE], orig[S_NONE];
static u8 avail[S_NONE];
static u8 smerr[S_NONE];

/* standard AT CMOS checksum: 16-bit sum of 10h-2Dh, high byte at 2Eh, low at 2Fh */
static void cmos_fix_checksum(void) {
    u16 sum = 0; int i;
    for (i = 0x10; i <= 0x2D; i++) sum += cmos_read(i);
    cmos_write(0x2E, sum >> 8);
    cmos_write(0x2F, sum & 0xFF);
}

#ifndef C_ONLY   /* 755C/360-only ROM builds: no SMAPI settings of the 512 KB models */
static int timer_get(u16 bx, int battery, int si) {
    struct smreq r;
    if (smget(&r, bx, ((battery ? 2 : 1) << 8))) return -1;
    return si ? (int)(r.esi & 0xFF) : (int)(r.ecx & 0xFF);
}
#endif

/* ---- 755C/360: settings live in CMOS, guarded by two checksums (found on a 755C, see docs/755c.md):
 *  32h/33h = CRC-16/CCITT (poly 1021h, init FFFFh) over 10h-31h, high byte at 32h
 *  40h     = makes the 8-bit sum of 40h-63h zero */
static u16 crc_cmos(int lo, int hi) {
    u16 c = 0xFFFF; int i, b;
    for (i = lo; i <= hi; i++) {
        c ^= (u16)cmos_read(i) << 8;
        for (b = 0; b < 8; b++) c = (c & 0x8000) ? (c << 1) ^ 0x1021 : c << 1;
    }
    return c;
}
static u16 c_crc(void) { return crc_cmos(0x10, 0x31); }
/* 750 (MK_SL): 32h/33h as above; 40h/41h = the same CRC over 42h-5Ch, high byte at 40h (no 8-bit sum). Both
 * formulas checked against 8 CMOS states PS2.EXE wrote on a 750 */
static u16 v_crc(void) { return crc_cmos(0x42, 0x5C); }
static u8 c_sum(void) { u8 s = 0; int i; for (i = 0x41; i <= 0x63; i++) s += cmos_read(i); return -s; }
static int v_check(void) {
#ifdef FAKE_MACHINE   /* QEMU keeps the century in 32h (see c_check) */
    return (c_crc() & 0xFF) == cmos_read(0x33) && v_crc() == ((cmos_read(0x40) << 8) | cmos_read(0x41));
#else
    return c_crc() == ((cmos_read(0x32) << 8) | cmos_read(0x33)) && v_crc() == ((cmos_read(0x40) << 8) | cmos_read(0x41));
#endif
}
static void v_fix(void) {
    u16 c = c_crc(), v;
    cmos_write(0x32, c >> 8); cmos_write(0x33, c & 0xFF);
    v = v_crc(); cmos_write(0x40, v >> 8); cmos_write(0x41, v & 0xFF);
}
#ifdef FAKE_MACHINE   /* QEMU's BIOS keeps the century in 32h: compare only the CRC's low byte there */
static int c_check(void) { return (c_crc() & 0xFF) == cmos_read(0x33) && c_sum() == cmos_read(0x40); }
#else
static int c_check(void) { return c_crc() == ((cmos_read(0x32) << 8) | cmos_read(0x33)) && c_sum() == cmos_read(0x40); }
#endif
static void c_fix(void) { u16 c = c_crc(); cmos_write(0x32, c >> 8); cmos_write(0x33, c & 0xFF); cmos_write(0x40, c_sum()); }
static void c_rmw(u8 reg, u8 mask, u8 v) { cmos_write(reg, (cmos_read(reg) & ~mask) | (v & mask)); }
static int c_bit(u8 reg, u8 mask) { return (cmos_read(reg) & mask) != 0; }
/* boot summary delay in seconds, fixed when the ROM is built (build.sh BOOT_DELAY=n). NOT kept in CMOS:
 * 7Dh looked unused but belongs to IBM's startup sequence (writing it gave POST error 185). */
#ifndef BOOT_DELAY
#define BOOT_DELAY 5
#endif
/* setup's Boot Summary Delay: CMOS 76h, 10xsssss (bit 7 set, bits 5-6 clear, seconds 2-30). 76h is outside both
 * checksums, reads 00 on a real 755C, and no IBM code (POST, runtime, Easy-Setup, flasher) names it. Anything else
 * there (00 = never set) falls back to the build's default. */
static int boot_delay(void) {
    u8 c = IS_SL ? 0 : cmos_read(0x76);   /* the 750 uses 76h itself (32h there) */
    int t = c & 0x1F;
    if ((c & 0xE0) == 0x80 && t >= 2 && t <= 30) return t;
    return BOOT_DELAY < 1 ? 1 : BOOT_DELAY > 60 ? 60 : BOOT_DELAY;
}
static int c_read(int id) {
    u8 c;
    if (id >= S_C_SPD0 && id <= S_C_SPD3) { c = cmos_read(0x50 + id - S_C_SPD0); return c >= 3 && c <= 5 ? c - 3 : -1; }
    if (id >= S_C_HDD0 && id <= S_C_SUS3) {
        static const u8 base[] = { 0x54, 0x58, 0x60 }, mx[] = { 20, 60, 60 };
        int b = (id - S_C_HDD0) / 4;
        c = cmos_read(base[b] + (id - S_C_HDD0) % 4);
        if (c == 0xFF) return -1;
        c = (c + 2) / 4;
        return c > mx[b] ? mx[b] : c;
    }
    switch (id) {
    case S_DISP: c = cmos_read(0x70) & 6; return c == 2 ? 1 : c == 6 ? 2 : 0;     /* bit2 LCD, bit1 CRT */
    case S_C_VEXP: return c_bit(0x70, 0x60);
    case S_LPT_EN: return (cmos_read(0x1D) & 3) != 0;
    case S_LPT_ADDR: c = cmos_read(0x1D) & 3; return c ? c - 1 : 0;              /* 1/2/3 = LPT1/2/3 = 3BC/378/278 */
    case S_LPT_MODE: c = cmos_read(0x1D); return (c & 8) ? 2 : (c & 4) ? 1 : 0;
    case S_SER: return !c_bit(0x47, 1);
    case S_BEEP: return !c_bit(0x48, 1);
    case S_C_LOWB: return !c_bit(0x48, 2);
    case S_C_STBY: return c_bit(0x46, 4);
    case S_C_SLED: if (is_360()) return -1;   /* 360: PS2 has no SLed */
        return !c_bit(0x24, 8);
    case S_C_KRATE: return c_bit(0x13, 0x10);
    case S_C_TPOINT: return !c_bit(0x20, 0x20);
    case S_C_AUDIO: return !c_bit(0x47, 4);
    case S_C_AIRQ: c = cmos_read(0x24); return (c & 0x81) ? (c >> 4) & 3 : 4;
    case S_C_VOL: c = cmos_read(0x6D) & 0x1F; c = (c * 10 + 15) / 31; return c > 10 ? 10 : c;
    case S_COVER: return !c_bit(0x45, 1);
    case S_RI: return (cmos_read(0x43) & 7) == 0;
    case S_LBAT: return c_bit(0x42, 8);
    case S_C_DDC: return !c_bit(0x47, 2);
    case S_C_SUMT: if (M->kind != MK_C) return -1;
        { int i, s = boot_delay(); for (i = 0; i < 6 && sumt_s[i] < s; i++) ; return i; }
    case S_C_PROF: return 0;
    case S_C_PSPD: return c_read(S_C_SPD3) < 0 ? -1 : 0;
    case S_C_PSUS: case S_C_PLCD: case S_C_PHDD: return c_read(S_C_HDD3) < 0 ? -1 : 0;
    }
    return -1;
}
static int c_write(int id) {
    int v = val[id];
    if (id >= S_C_SPD0 && id <= S_C_SPD3) cmos_write(0x50 + id - S_C_SPD0, 3 + v);
    else if (id >= S_C_HDD0 && id <= S_C_SUS3) {
        static const u8 base[] = { 0x54, 0x58, 0x60 };
        cmos_write(base[(id - S_C_HDD0) / 4] + (id - S_C_HDD0) % 4, v * 4);
    } else switch (id) {
    case S_DISP: c_rmw(0x70, 6, v == 0 ? 4 : v == 1 ? 2 : 6); break;
    case S_C_VEXP: c_rmw(0x70, 0x60, v ? 0x60 : 0); break;
    case S_LPT_EN: case S_LPT_ADDR: case S_LPT_MODE: {
        u8 c = 0;
        if (val[S_LPT_EN]) c = (val[S_LPT_ADDR] + 1) | (val[S_LPT_MODE] == 1 ? 4 : val[S_LPT_MODE] == 2 ? 0x0C : 0);
        c_rmw(0x1D, 0x0F, c); break;
    }
    case S_SER: c_rmw(0x47, 1, v ? 0 : 1); break;
    case S_BEEP: c_rmw(0x48, 1, v ? 0 : 1); break;
    case S_C_LOWB: c_rmw(0x48, 2, v ? 0 : 2); break;
    case S_C_STBY: c_rmw(0x46, 4, v ? 4 : 0); break;
    case S_C_SLED: c_rmw(0x24, 8, v ? 0 : 8); break;
    case S_C_KRATE: c_rmw(0x13, 0x10, v ? 0x10 : 0); break;
    case S_C_TPOINT: c_rmw(0x20, 0x20, v ? 0 : 0x20); break;
    case S_C_AUDIO: c_rmw(0x47, 4, v ? 0 : 4); break;
    case S_C_AIRQ: { u8 c = cmos_read(0x24); c = v == 4 ? c & ~0xB1 : (c & ~0x30) | 0x81 | (v << 4); cmos_write(0x24, c); break; }
    case S_C_VOL: c_rmw(0x6D, 0x1F, (v * 31 + 5) / 10); break;
    case S_COVER: c_rmw(0x45, 1, v ? 0 : 1); break;
    case S_RI: c_rmw(0x43, 7, v ? 0 : 7); break;
    case S_LBAT: c_rmw(0x42, 8, v ? 8 : 0); break;
    case S_C_DDC: c_rmw(0x47, 2, v ? 0 : 2); break;
    case S_C_SUMT: cmos_write(0x76, 0x80 | sumt_s[v]); break;
    default: return 0x86;
    }
    c_fix();
    return c_check() ? 0 : 0x90;
}

/* 750/750C/750P (MK_SL): CMOS map from PS2.EXE on a 750 (every command, CMOS dumped after each, 12/19/2026).
 *  70h bits 1/2 CRT/LCD, bits 5-6 screen expansion (as the 755C); 72h: PS2 sets it to 01 when the display changes
 *  13h bit 4 keyboard repeat fast (under 32h/33h)                74h bits 0-4 speaker volume (as 755C 6Dh)
 *  49h bit 3 speaker indicator off, bit 4 audio IRQ 10 (0 = 5)   5Ah bits 0-1 parallel port 0 off / 1-3 = LPT1-3,
 *  5Bh bit 0 TrackPoint off                                          bit 2 bi-directional (no EPP)
 *  Speed, timers, standby, ring resume, low battery, beeps, serial and audio on/off changed no CMOS byte. */
static int v_read(int id) {
    u8 c;
    switch (id) {
    case S_DISP: case S_C_VEXP: case S_C_KRATE: return c_read(id);
    case S_C_VOL: c = cmos_read(0x74) & 0x1F; c = (c * 10 + 15) / 31; return c > 10 ? 10 : c;
    case S_LPT_EN: return (cmos_read(0x5A) & 3) != 0;
    case S_LPT_ADDR: c = cmos_read(0x5A) & 3; return c ? c - 1 : 0;
    case S_LPT_MODE: return c_bit(0x5A, 4);
    case S_C_TPOINT: return !c_bit(0x5B, 1);
    case S_C_SLED: return !c_bit(0x49, 8);
    case S_C_AIRQ: return c_bit(0x49, 0x10);       /* list index 0 = IRQ 5, 1 = IRQ 10 */
    case S_C_AUDIO: { struct smreq r; if (smget(&r, 0x8600, 6)) return -1; return !((r.ecx >> 8) & 4); }
    }
    return -1;
}
/* 750 audio: SMAPI 8600h/8601h, CL = 6 (audio), CH bit 2 = off (PS2 AUdio: OFf sets it; its ON never clears it) */
static int v_audio(int on) {
    struct smreq r;
    if (smget(&r, 0x8600, 6)) return 0x86;
    r.ecx = 6 | ((((r.ecx >> 8) & ~4) | (on ? 0 : 4)) << 8);
    if (sm(&r, 0x8601)) return 0x86;
    if (smget(&r, 0x8600, 6) || !((r.ecx >> 8) & 4) != !!on) return 0x90;
    return 0;
}
static int v_write(int id) {
    int v = val[id];
    switch (id) {
    case S_DISP: if (v != orig[id]) cmos_write(0x72, 1);   /* what PS2 SCreen does */
        c_rmw(0x70, 6, v == 0 ? 4 : v == 1 ? 2 : 6); break;
    case S_C_VEXP: c_rmw(0x70, 0x60, v ? 0x60 : 0); break;
    case S_C_KRATE: c_rmw(0x13, 0x10, v ? 0x10 : 0); break;
    case S_C_VOL: c_rmw(0x74, 0x1F, (v * 31 + 5) / 10); break;
    case S_LPT_EN: case S_LPT_ADDR: case S_LPT_MODE:
        c_rmw(0x5A, 7, (val[S_LPT_EN] ? val[S_LPT_ADDR] + 1 : 0) | (val[S_LPT_MODE] ? 4 : 0)); break;
    case S_C_TPOINT: c_rmw(0x5B, 1, v ? 0 : 1); break;
    case S_C_SLED: c_rmw(0x49, 8, v ? 0 : 8); break;
    case S_C_AIRQ: c_rmw(0x49, 0x10, v ? 0x10 : 0); break;
    case S_C_AUDIO: return v_audio(v);
    default: return 0x86;
    }
    v_fix();
    return v_check() ? 0 : 0x90;
}

#ifndef C_ONLY
/* 755CE Mwave, standard CMOS (checksum 2E/2F). Mapped with PS2 on a 755CX and from IBM's SMAPIWIN.DLL (ThinkPad
   Features for Windows: per-machine CMOS index table at data 10EAh, rows 0C-0F = 27/28/29/2A on the Mwave models).
   IRQ code in bits 3-5 everywhere: 2=5 3=7 4=10 5=11 6=15, 7 = none (MIDI).
   27h DSP: bit0 on, bits1-2 address 1=4E30 2=8E30 3=CE30, IRQ, bits6-7 DMA 1=1 2=6 3=7.
   28h modem: bit0 on, bits1-2 port 0=3F8/4 1=2F8/3 2=3E8/4 3=2E8/3.
   29h MIDI: bit0 on, bit1 address 0=330 1=300, IRQ (7 = none).
   2Ah SoundBlaster: bit0 on, bit1 address 0=220 1=240, IRQ, bits6-7 DMA 0/1/6/7.
   A code outside these tables hides the row. */
static const u8 mw_irq[] = { 2, 3, 4, 5, 6 };          /* DSP: 5 7 10 11 15 */
static const u8 mw_midiirq[] = { 7, 2, 3, 4, 5 };      /* MIDI: none 5 7 10 11 */
static int mw_code(const u8 *t, int n, u8 c) { int i; for (i = 0; i < n; i++) if (t[i] == c) return i; return -1; }
static int mw_read(int id) {
    u8 d = cmos_read(0x27), b = cmos_read(0x2A), m = cmos_read(0x29), i;
    switch (id) {
    case S_MW_DSP:       return d & 1;
    case S_MW_ADDR:      i = (d >> 1) & 3; return i ? i - 1 : -1;
    case S_MW_IRQ:       return mw_code(mw_irq, 5, (d >> 3) & 7);
    case S_MW_DMA:       i = d >> 6; return i ? i - 1 : -1;
    case S_MW_SB:        return b & 1;
    case S_MW_SBADDR:    return (b >> 1) & 1;
    case S_MW_SBIRQ:     return mw_code(mw_irq, 4, (b >> 3) & 7);
    case S_MW_SBDMA:     return b >> 6;
    case S_MW_MIDI:      return m & 1;
    case S_MW_MIDIADDR:  return (m >> 1) & 1;
    case S_MW_MIDIIRQ:   return mw_code(mw_midiirq, 5, (m >> 3) & 7);
    case S_MW_MODEM:     return cmos_read(0x28) & 1;
    case S_MW_MODEMPORT: return (cmos_read(0x28) >> 1) & 3;
    }
    return -1;
}
static void mw_rmw(u8 reg, u8 mask, u8 bits) { cmos_write(reg, (cmos_read(reg) & ~mask) | bits); }
static int mw_write(int id) {
    int v = val[id], dsp = val[S_MW_DSP];
    switch (id) {
    case S_MW_DSP:
        mw_rmw(0x27, 1, v);
        if (!v) { mw_rmw(0x2A, 1, 0); mw_rmw(0x29, 1, 0); mw_rmw(0x28, 1, 0); }   /* as PS2 DSP Disable */
        break;
    case S_MW_ADDR:      mw_rmw(0x27, 0x06, (v + 1) << 1); break;
    case S_MW_IRQ:       mw_rmw(0x27, 0x38, mw_irq[v] << 3); break;
    case S_MW_DMA:       mw_rmw(0x27, 0xC0, (v + 1) << 6); break;
    case S_MW_SB:        mw_rmw(0x2A, 1, v && dsp); break;
    case S_MW_SBADDR:    mw_rmw(0x2A, 0x02, v << 1); break;
    case S_MW_SBIRQ:     mw_rmw(0x2A, 0x38, mw_irq[v] << 3); break;
    case S_MW_SBDMA:     mw_rmw(0x2A, 0xC0, v << 6); break;
    case S_MW_MIDI:      mw_rmw(0x29, 1, v && dsp); break;
    case S_MW_MIDIADDR:  mw_rmw(0x29, 0x02, v << 1); break;
    case S_MW_MIDIIRQ:   mw_rmw(0x29, 0x38, mw_midiirq[v] << 3); break;
    case S_MW_MODEM:     mw_rmw(0x28, 1, v && dsp); break;
    case S_MW_MODEMPORT: mw_rmw(0x28, 0x06, v << 1); break;
    default: return 0x86;
    }
    cmos_fix_checksum();
    return 0;
}
/* 21h serial: bit0 on, bits1-2 COM1-4, bit4 IRQ 4 (COM1/3) else IRQ 3.
   24h IR: bit0 on, IRQ code in bits1-3 and again in bits4-6 (0=3 1=4 2=5 3=10 4=11 5=15).
   25h IR: bit3 front window, bit4 rear; bit2 ThinkPad mode (with bits 6-7), bit0 Sharp mode.
   26h IR: bits0-1 COM 3F8/2F8/3E8/2E8, bits2-3 fast IR 1A0-1D0, bits4-6 = 7 when DMA 0/3 are on. */
static int ir_read(int id) {
    u8 a = cmos_read(0x24), w = cmos_read(0x25), c = cmos_read(0x26), i;
    switch (id) {
    case S_CE_SERADDR: return (cmos_read(0x21) >> 1) & 3;
    case S_CE_IR:      return a & 1;
    case S_CE_IRCOM:   return c & 3;
    case S_CE_IRIRQ:   i = (a >> 1) & 7; return i < 6 ? i : -1;
    case S_CE_IRFIR:   return (c >> 2) & 3;
    case S_CE_IRDMA:   return (c & 0x70) == 0x70;
    case S_CE_IRWIN:   i = (w >> 3) & 3; return i ? i - 1 : -1;
    case S_CE_IRMODE:  return (w & 5) == 1 ? 1 : (w & 5) == 4 ? 0 : -1;
#ifndef FLOPPY
    case S_CE_TPOINT:  return !(cmos_read(0x20) & 0x20);
    case S_CE_JOY:     return (cmos_read(0x20) >> 1) & 1;
    case S_CE_EVID:    return cmos_read(0x2C) & 1;
    case S_CE_EVIRQ:   c = (cmos_read(0x2C) >> 1) & 15;
                       for (i = 0; i < sizeof(evirq); i++) if (evirq[i] == c) return i;
                       return -1;
#endif
    }
    return -1;
}
static int ir_write(int id) {
    int v = val[id];
    switch (id) {
    case S_CE_SERADDR: mw_rmw(0x21, 0x16, (v << 1) | (v & 1 ? 0 : 0x10)); break;
    case S_CE_IR:      mw_rmw(0x24, 1, v); break;
    case S_CE_IRCOM:   mw_rmw(0x26, 3, v); break;
    case S_CE_IRIRQ:   mw_rmw(0x24, 0x7E, (v << 1) | (v << 4)); break;
    case S_CE_IRFIR:   mw_rmw(0x26, 0x0C, v << 2); break;
    case S_CE_IRDMA:   mw_rmw(0x26, 0x70, v ? 0x70 : 0); break;
    case S_CE_IRWIN:   mw_rmw(0x25, 0x18, (v + 1) << 3); break;
    case S_CE_IRMODE:  mw_rmw(0x25, 0xC5, v ? 0x01 : 0xC4); break;
#ifndef FLOPPY
    case S_CE_TPOINT:  mw_rmw(0x20, 0x20, v ? 0 : 0x20); break;
    case S_CE_JOY:     mw_rmw(0x20, 0x02, v << 1); break;
    case S_CE_EVID:    mw_rmw(0x2C, 0x01, v); break;
    case S_CE_EVIRQ:   mw_rmw(0x2C, 0x1E, evirq[v] << 1); break;
#endif   /* PS2 MOde Sharp: FC>39, TP: 39>FC */
    default: return 0x86;
    }
    cmos_fix_checksum();
    return 0;
}
static int is_755ce(void) { return M->kind == MK_CE && !is_760(); }
#endif

/* read one setting from the BIOS: returns -1 if the BIOS refuses (not available) */
static int read_setting(int id) {
#ifdef C_ONLY
    return IS_C ? c_read(id) : IS_SL ? v_read(id) : -1;
}
#else
    struct smreq r;
    if (IS_C) return c_read(id);
    if (IS_SL) return v_read(id);
    /* 755CE/CD/CV/CX: vertical expansion is CMOS 67h bits 5-6 (both set = on; mapped with PS2 VEXP on a 755CX,
       no checksum covers it, takes effect at once). The SMAPI 1002 row is the 760's. */
    if (id == S_C_VEXP) return is_755ce() ? (cmos_read(0x67) & 0x60) == 0x60 : -1;
    if (id >= S_MW_DSP && id <= S_MW_MODEMPORT) return is_755ce() ? mw_read(id) : -1;
    if (id >= S_CE_SERADDR && id <= S_CE_EVIRQ) return is_755ce() ? ir_read(id) : -1;
    if (id >= S_C_VEXP) return -1;
    switch (id) {
    case S_PM_AC: case S_PM_BAT:
        if (smget(&r, 0x2200, 0)) return -1;
        { int v = id == S_PM_AC ? r.ecx & 0xFF : (r.ecx >> 8) & 0xFF; return v > 2 ? 2 : v; }
    case S_SUS_AC: case S_SUS_BAT: return timer_get(0x3202, id == S_SUS_BAT, 0);
    case S_LCD_AC: case S_LCD_BAT: return timer_get(0x4100, id == S_LCD_BAT, 1);
    case S_HDD_AC: case S_HDD_BAT: { int v = timer_get(0x4200, id == S_HDD_BAT, 1); return v == 0xFF ? 0 : v; }
    case S_STB_AC: case S_STB_BAT: return timer_get(0x3204, id == S_STB_BAT, 0);
    case S_TIMER: if (smget(&r, 0x3200, 0)) return -1; return (r.ecx & 0x40) ? 1 : 0;
    case S_COVER: if (smget(&r, 0x3100, 0)) return -1; return (r.edi & 0x1010) == 0x1010;
    case S_HSW:   if (smget(&r, 0x3100, 0)) return -1; return (r.esi & 0x4040) == 0x4040;
    case S_LBAT:  if (smget(&r, 0x3300, 0)) return -1; return (r.ecx & 0x4040) == 0x4040;
    case S_S2H:   if (smget(&r, 0x3206, 0)) return -1; { int v = (r.ecx & 0xFF) / 30; return v > 3 ? 3 : v; }
    case S_SAFE:  if (smget(&r, 0x3000, 0)) return -1; return r.ecx & 1;
    case S_RI:    if (smget(&r, 0x3400, 0)) return -1; return (r.ecx >> 3) & 1;
    case S_DISP:  if (smget(&r, 0x1000, 0)) return -1; { int v = ((r.ecx >> 8) & 3) - 1; return v < 0 ? 0 : v; }
    case S_EXP:   if (is_755ce() || smget(&r, 0x1002, 0)) return -1;
                  return (r.ecx & 0x60) ? 2 : (r.ecx & 0x18) ? 1 : 0;
    case S_MODE3X: if (smget(&r, 0x100C, 0)) return -1; return r.ecx & 1;
    case S_BRIGHT: if (smget(&r, 0x4102, 0)) return -1; return r.ecx & 1;
    case S_LPT_EN: case S_LPT_ADDR: case S_LPT_MODE: {
        /* MK_CE models: CMOS 23h (PS2.EXE does the same): bit0 enable, bits1-3 address 08=3BC 0A=378 04=278,
           bits4-5 mode 00 output only, 10 bi-directional, 30 EPP */
        u8 c, a, m;
        if (M->kind != MK_CE) return -1;
        if (is_760()) {   /* 760: CMOS 22h (mapped with PS2 4.15a on a 760EL): bit0 enable, bits1-2 address
                             00=3BC 01=378 10=278, bit3 bi-directional, bits3-4 11 = EPP; bit7 always set */
            c = cmos_read(0x22);
            if (id == S_LPT_EN) return c & 1;
            if (id == S_LPT_ADDR) { a = (c >> 1) & 3; return a == 3 ? -1 : a; }
            return (c & 0x10) ? 2 : (c & 0x08) ? 1 : 0;
        }
        c = cmos_read(0x23); a = c & 0x0E; m = c & 0x30;
        if (id == S_LPT_EN) return c & 1;
        if (id == S_LPT_ADDR) return a == 0x08 ? 0 : a == 0x0A ? 1 : a == 0x04 ? 2 : -1;
        return m == 0x00 ? 0 : m == 0x10 ? 1 : m == 0x30 ? 2 : -1;
    }
    case S_SER:  if (smget(&r, 0x4400, 0)) return -1; return r.esi & 1;
    case S_IR:   if (smget(&r, 0x4800, 0)) return -1; return r.esi & 1;
    case S_CARD: if (smget(&r, 0x4600, 0)) return -1; return r.esi & 1;
    case S_BEEP: if (smget(&r, 0x2002, 0)) return -1; return (r.ecx & 7) != 0;
    case S_FN:   if (smget(&r, 0x1302, 0)) return -1; return (r.ecx & 3) != 0;
    }
    return -1;
}
#endif

#ifndef C_ONLY
static int timer_set(u16 bx, int battery, int si, int v) {
    struct smreq r;
    int e = smget(&r, bx - 1 + 0, ((battery ? 2 : 1) << 8));   /* the get (bx-1) keeps the other fields */
    if (e) return e;
    r.ecx = ((battery ? 2 : 1) << 8) | (si ? 0 : (v & 0xFF));
    if (si) r.esi = v & 0xFF;
    return sm(&r, bx);
}
#endif

/* write one setting: read-modify-write of the BIOS's own reply, like PS2.EXE. Returns AH. */
static int write_setting(int id) {
#ifdef C_ONLY
    return IS_C ? c_write(id) : IS_SL ? v_write(id) : -1;
}
#else
    struct smreq r;
    int v = val[id], e;
    if (IS_C) return c_write(id);
    if (IS_SL) return v_write(id);
    if (id >= S_MW_DSP && id <= S_MW_MODEMPORT) return mw_write(id);
    if (id >= S_CE_SERADDR && id <= S_CE_EVIRQ) return ir_write(id);
    switch (id) {
    case S_C_VEXP: {
        u8 c = cmos_read(0x67);
        cmos_write(0x67, v ? (c | 0x60) : (c & ~0x60));
        return 0;
    }
    case S_PM_AC: case S_PM_BAT:
        if ((e = smget(&r, 0x2200, 0))) return e;
        if (id == S_PM_AC) r.ecx = (r.ecx & 0xFF00) | v; else r.ecx = (r.ecx & 0x00FF) | (v << 8);
        r.ecx &= 0xFFFF;
        return sm(&r, 0x2201);
    case S_SUS_AC: case S_SUS_BAT: return timer_set(0x3203, id == S_SUS_BAT, 0, v);
    case S_LCD_AC: case S_LCD_BAT: return timer_set(0x4101, id == S_LCD_BAT, 1, v);
    case S_HDD_AC: case S_HDD_BAT: return timer_set(0x4201, id == S_HDD_BAT, 1, v);
    case S_STB_AC: case S_STB_BAT: return timer_set(0x3205, id == S_STB_BAT, 0, v);
    case S_TIMER:
        if ((e = smget(&r, 0x3200, 0))) return e;
        r.ecx &= ~0x40u; r.ecx |= v ? 0x40 : 0x10;
        return sm(&r, 0x3201);
    case S_COVER:
        if ((e = smget(&r, 0x3100, 0))) return e;
        r.edi &= ~0x10u; if (v) r.edi |= 0x1010;
        return sm(&r, 0x3101);
    case S_HSW:
        if ((e = smget(&r, 0x3100, 0))) return e;
        r.esi = (r.esi & ~0xC0u) | (v ? 0x40 : 0x80);
        return sm(&r, 0x3101);
    case S_LBAT:
        if ((e = smget(&r, 0x3300, 0))) return e;
        r.ecx &= ~0x40u; if (v) r.ecx |= 0x40;
        return sm(&r, 0x3301);
    case S_S2H:
        if ((e = smget(&r, 0x3206, 0))) return e;
        r.ecx = (r.ecx & ~0xFFu) | (v * 30);
        return sm(&r, 0x3207);
    case S_SAFE:
        if ((e = smget(&r, 0x3000, 0))) return e;
        r.ecx = (r.ecx & ~1u) | v;
        return sm(&r, 0x3001);
    case S_RI:
        if ((e = smget(&r, 0x3400, 0))) return e;
        r.ecx = (r.ecx & ~8u) | (v << 3);
        return sm(&r, 0x3401);
    case S_DISP:
        if ((e = smget(&r, 0x1000, 0))) return e;
        r.ecx = (r.ecx & 0x7CFF) | 0x8000 | ((v + 1) << 8);
        return sm(&r, 0x1001);
    case S_EXP: {
        u8 cl;
        if ((e = smget(&r, 0x1002, 0))) return e;
        cl = r.ecx & 0xFF;
        cl = v == 0 ? (cl & ~0x78) : v == 1 ? ((cl & ~0x78) | 0x18) : (cl | 0x78);
        r.ecx = (r.ecx & 0xFF) | (cl << 8);          /* the new value goes in CH */
        return sm(&r, 0x1003);
    }
    case S_MODE3X:
        if ((e = smget(&r, 0x100C, 0))) return e;
        r.ecx = v;
        return sm(&r, 0x100D);
    case S_BRIGHT:
        if ((e = smget(&r, 0x4102, 0))) return e;
        r.ecx = (r.ecx & ~1u) | v;
        return sm(&r, 0x4103);
    case S_LPT_EN: case S_LPT_ADDR: case S_LPT_MODE: {
        static const u8 addr[] = { 0x08, 0x0A, 0x04 }, mode[] = { 0x00, 0x10, 0x30 };
        u8 c;
        if (is_760()) {
            static const u8 mode760[] = { 0x00, 0x08, 0x18 };
            c = (cmos_read(0x22) & 0xE0) | (val[S_LPT_EN] ? 1 : 0) | (u8)(val[S_LPT_ADDR] << 1) | mode760[val[S_LPT_MODE]];
            cmos_write(0x22, c);
            cmos_fix_checksum();
            return cmos_read(0x22) == c ? 0 : 0x90;
        }
        c = (cmos_read(0x23) & 0xC0) | (val[S_LPT_EN] ? 1 : 0) | addr[val[S_LPT_ADDR]] | mode[val[S_LPT_MODE]];
        cmos_write(0x23, c);
        cmos_fix_checksum();
        return cmos_read(0x23) == c ? 0 : 0x90;
    }
    case S_SER: case S_IR: case S_CARD: {
        u16 bx = id == S_SER ? 0x4400 : id == S_IR ? 0x4800 : 0x4600;
        if ((e = smget(&r, bx, 0))) return e;
        r.esi = (r.esi & ~1u) | v; r.ecx = 0;
        return sm(&r, bx + 1);
    }
    case S_BEEP: {
        u8 ch, mask;
        if ((e = smget(&r, 0x2002, 0))) return e;
        ch = (r.ecx >> 8) & 0xFF;
        mask = (ch & 8) ? 0x0F : 0x07;
        r.ecx = (r.ecx & 0xFF) | (((r.ecx & 0xFF & ~mask) | (v ? mask : 0)) << 8);
        return sm(&r, 0x2003);
    }
    case S_FN:
        if ((e = smget(&r, 0x1302, 0))) return e;
        r.ecx = (r.ecx & ~3u) | (v ? 3 : 0);
        return sm(&r, 0x1303);
    }
    return 0x86;
}
#endif

/* profile rows: the set[] index of the real per-mode setting they stand for (UI order AC, High, Medium, Low) */
static int setidx(int id) { int i; for (i = 0; i < NSET; i++) if (set[i].id == id && set[i].kind != K_HDR) return i; return 0; }
static int resolve(int i) {
    static const u8 mode[] = { 3, 0, 1, 2 };
    int id = set[i].id;
    if (id < S_C_PSPD || id > S_C_PHDD) return i;
    return setidx((id == S_C_PSPD ? S_C_SPD0 : id == S_C_PSUS ? S_C_SUS0 : id == S_C_PLCD ? S_C_LCD0 : S_C_HDD0) + mode[val[S_C_PROF] & 3]);
}
static int per_mode(int id) { return id >= S_C_SPD0 && id <= S_C_SUS3; }
static u8 vis[NSET]; static int nvis;   /* rows shown on the advanced page: settings this model has, and their headers */
static void load_settings(void) {
    int i, h = -1;
    /* 12/18/99 test build wrote 8xh to CMOS 7Dh; IBM uses only bits 0 (power) and 1 (error 185 pending) there */
    if (IS_C && M->rw && (cmos_read(0x7D) & 0xFC)) cmos_write(0x7D, cmos_read(0x7D) & 0x03);
#ifdef FAKE_MACHINE
    {   /* QEMU: load a real 755C CMOS (10h-7Fh, from PS2LOG.TXT) so the 755C page has real data */
        static const u8 c755[] = { 0x40, 0x00, 0x00, 0x00, 0x03, 0x80, 0x02, 0x00, 0x8C, 0x08, 0x44, 0x01, 0x00, 0x15, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x99, 0x30, 0x4E, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xEC, 0xB2, 0x10, 0x00, 0x8C, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x94, 0x44, 0x00, 0x40, 0x02, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0xFF, 0xFF, 0xFF, 0x03, 0x04, 0x05, 0x03, 0x50, 0x28, 0x0C, 0x00, 0xF0, 0x14, 0x0C, 0x00, 0xFF, 0xFF, 0xFF, 0x00, 0xF0, 0x3C, 0x14, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0x1F, 0x00, 0x00, 0x00, 0x00, 0x1F, 0x32, 0x32, 0x7F, 0x50, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00 };
        static int seeded; int i;
        if (!seeded && IS_C && !c_check()) { seeded = 1; for (i = 0; i < 0x70; i++) cmos_write(0x10 + i, c755[i]); }
        /* 750: CMOS 10h-7Fh of a real 750 (59G3970) after the PS2 run (tpsetup LOG.TXT, 12/19/2026) */
        static const u8 c750[] = { 0x40, 0x00, 0x00, 0x00, 0x03, 0x80, 0x02, 0xC0, 0x0C, 0xFC, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0xC4, 0x58, 0x10, 0xC0, 0x0C, 0x19, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0xC5, 0xAF, 0x1A, 0x02, 0x06, 0x01, 0x82, 0x15, 0x05, 0x89, 0x30, 0x4E, 0x80, 0x00, 0x00, 0x00,
            0x81, 0xE0, 0x03, 0x81, 0xE2, 0x03, 0x58, 0x00, 0x01, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x7F, 0x50, 0x01, 0x00, 0x1F, 0x02, 0x32, 0x32, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
        if (!seeded && IS_SL && !v_check()) { seeded = 1; for (i = 0; i < 0x70; i++) cmos_write(0x10 + i, c750[i]); }
    }
#endif
    if (IS_C) c_sums_ok = c_check();
    if (IS_SL) c_sums_ok = v_check();
    nvis = 0;
    for (i = 0; i < NSET; i++) {
        int id = set[i].id, v;
        if (set[i].kind == K_HDR) { h = i; continue; }
        if (set[i].kind == K_LIST || set[i].kind == K_MIN) {
            v = read_setting(id);
            avail[id] = v >= 0;
            val[id] = orig[id] = v < 0 ? 0 : v;
            if (v < 0 || (per_mode(id) && avail[S_C_PROF])) continue;   /* per-mode rows hide behind the profile picker */
        }
        if (h >= 0) { vis[nvis++] = h; h = -1; }
        vis[nvis++] = i;
    }
}
static int settings_dirty(void) {
    int i;
    for (i = 0; i < NSET; i++) { int id = set[i].id; if (id < S_C_PROF && avail[id] && val[id] != orig[id]) return 1; }
    return 0;
}
/* apply changed settings; returns number of failures (smerr[] holds AH per setting) */
static int save_settings(void) {
    int i, fails = 0, lpt_done = 0;
    if (settings_ro()) return 0;
    for (i = 0; i < NSET; i++) {
        int id = set[i].id, e;
        if (id >= S_C_PROF || id == S_EXP || !avail[id] || val[id] == orig[id]) continue;
        if (id >= S_LPT_EN && id <= S_LPT_MODE) { if (lpt_done) continue; lpt_done = 1; }
        e = write_setting(id);
        smerr[id] = e;
        if (e) fails++; else orig[id] = val[id];
    }
    return fails;
}

/* ---------------------------------------------------------------- floppy config (color scheme) */
#ifdef FLOPPY
static int floppy_rw(int write, u16 lba, u32 buf_lin) {
    u8 drv = peekb(0x7C46);
    int tries;
    for (tries = 0; tries < 3; tries++) {
        struct regs r = {0};
        r.eax = (write ? 0x0300 : 0x0200) | 1; r.ebx = buf_lin & 0xF; r.es = buf_lin >> 4;
        r.ecx = ((lba / 36) << 8) | (lba % 18 + 1); r.edx = (((lba / 18) & 1) << 8) | drv;
        bios_int(0x13, &r);
        if (!(r.flags & 1)) return 0;
        r = (struct regs){0}; r.edx = drv; bios_int(0x13, &r);
    }
    return -1;
}
static int cfg_saved = -1;
static void cfg_load(void) {
    u16 lba = peekw(0x7C47);
    if (lba && floppy_rw(0, lba, 0x8000) == 0 && peekb(0x8000) == 'T' && peekb(0x8003) == 'F') {
        int s = peekb(0x8004);
        if (s < NSCHEMES) scheme_no = s;
    }
    cfg_saved = scheme_no;
}
static void cfg_save(void) {
    u16 lba = peekw(0x7C47);
    int i;
    if (!lba || cfg_saved == scheme_no) return;
    for (i = 0; i < 512; i++) pokeb(0x8000 + i, 0);
    pokeb(0x8000, 'T'); pokeb(0x8001, 'P'); pokeb(0x8002, 'C'); pokeb(0x8003, 'F'); pokeb(0x8004, scheme_no);
    if (floppy_rw(1, lba, 0x8000) == 0) cfg_saved = scheme_no;
}
#else
static void cfg_load(void) {}
static void cfg_save(void) {}
#endif

/* ---------------------------------------------------------------- common screen parts */
static char bios_pn[8], bios_date[9];
#ifdef FLOPPY
/* board submodel from the BIOS configuration table (INT 15h C0h) when the model byte is F8h, else 0 */
static u8 board_sub(void) {
    struct regs r = {0};
    if (peekb(0xFFFFE) != 0xF8) return 0;
    r.eax = 0xC000; bios_int(0x15, &r);
    return (r.flags & 1) ? 0 : peekb(((u32)r.es << 4) + (r.ebx & 0xFFFF) + 3);
}
#endif
static void bios_id(void) {
    int i, ok = 1;
    for (i = 0; i < 7; i++) { bios_pn[i] = peekb(0xF0000u + i); if (bios_pn[i] < ' ' || bios_pn[i] > 'z') ok = 0; }
    bios_pn[7] = 0;
    if (!ok) { bios_pn[0] = '?'; bios_pn[1] = 0; }
    for (i = 0; i < 8; i++) bios_date[i] = peekb(0xFFFF5u + i);
    bios_date[8] = 0;
    for (i = 0; machines[i].pn; i++) {
        const char *a = machines[i].pn; int j;
        for (j = 0; j < 7 && a[j] == bios_pn[j]; j++) ;
        if (j == 7) break;
    }
    M = &machines[i];
#ifdef FLOPPY
    /* an older BIOS revision with another part number: go by the board instead (INT 15h C0h, model F8h:
       submodel 64h = 755C/755Cs, 63h = 355/360). Settings stay read-only unless the CMOS checksums match ours. */
    if (!M->pn) {
        u8 sub = board_sub();
        if (sub == 0x64) M = &machines[1];
        if (sub == 0x63) M = &machines[2];
    }
#endif
#ifdef FAKE_MACHINE
    M = &machines[FAKE_MACHINE];         /* QEMU test builds only */
#endif
#ifndef C_ONLY
    /* 760: IBM left the placeholder "xxxxxxx" at F000:0000. Show the FRU part number IBM's update readme gives for
       the BIOS on this file (display only, the ROM is not changed): $001D000 (system ID 11h) = 97H4087,
       $001E000 (18h) = 97H4088. */
    if (is_760()) {
        struct smreq q = {0}; const char *f = 0;
        if (smget(&q, 0x0000, 0) == 0) f = (q.ebx & 0xFF) == 0x11 ? "97H4087" : (q.ebx & 0xFF) == 0x18 ? "97H4088" : 0;
        if (f) for (i = 0; i < 8; i++) bios_pn[i] = f[i];
    }
#endif
}
static void header(const char *sub) {
    char b[80];
    vfill(0, 24, C->n);
    SFMT(b, "IBM ThinkPad %s BIOS SETUP UTILITIES", (u32)M->name);
    vcenter(0, b, C->title);
    SFMT(b, "BIOS %s %s  -  tpsetup " TPSETUP_VER ", GPL-2.0", (u32)bios_pn, (u32)bios_date);
    vcenter(1, b, C->n);
    if (sub) vcenter(2, sub, C->title);
}
static void keyline(const char *s) { vrect(0, 24, 79, 24, ' ', C->n); vstr(1, 24, s, C->hi); }
static void cycle_scheme(int d) { scheme_no = (scheme_no + NSCHEMES + d) % NSCHEMES; }

/* AMI-style Y/N box; returns 1 for yes */
static int confirm(const char *q, int def) {
    int w = slen(q) + 15, x0 = 40 - w / 2, yes = def;
    for (;;) {
        u16 k;
        vrect(x0, 10, x0 + w, 14, ' ', C->bar);
        vbox(x0, 10, x0 + w, 14, 1, C->bar);
        LINE(x0 + 3, 12, C->bar, "%s (Y/N)? %c", (u32)q, (u32)(yes ? 'Y' : 'N'));
        k = getkey();
        if ((k & 0xDF) == 'Y') return 1;
        if ((k & 0xDF) == 'N' || (k & 0xFF) == 0x1B) return 0;
        if ((k & 0xFF) == 0x0D) return yes;
        if ((k >> 8) == 0x4B || (k >> 8) == 0x4D || (k & 0xFF) == ' ') yes = !yes;
    }
}
static void message(const char *l1, const char *l2) {
    int w = slen(l1) > slen(l2) ? slen(l1) : slen(l2);
    int x0 = 40 - (w + 6) / 2;
    vrect(x0, 9, x0 + w + 6, 15, ' ', C->bar);
    vbox(x0, 9, x0 + w + 6, 15, 1, C->bar);
    vstr(x0 + 3, 11, l1, C->bar);
    vstr(x0 + 3, 12, l2, C->bar);
    vstr(x0 + 3, 14, "Press any key", C->bar);
    getkey();
}

/* ---------------------------------------------------------------- date / time editor */
static u8 bcd2(u8 b) { return (b >> 4) * 10 + (b & 15); }
static u8 tobcd(u8 v) { return ((v / 10) << 4) | (v % 10); }
static void rtc_read(u32 *v, u32 *cent) {
    struct regs r = {0};
    r.eax = 0x0400; bios_int(0x1A, &r);
    *cent = bcd2((r.ecx >> 8) & 0xFF); v[0] = bcd2(r.ecx & 0xFF); v[1] = bcd2((r.edx >> 8) & 0xFF); v[2] = bcd2(r.edx & 0xFF);
    r = (struct regs){0}; r.eax = 0x0200; bios_int(0x1A, &r);
    v[3] = bcd2((r.ecx >> 8) & 0xFF); v[4] = bcd2(r.ecx & 0xFF); v[5] = bcd2((r.edx >> 8) & 0xFF);
    if (*cent < 19 || *cent > 20) *cent = v[0] < 80 ? 20 : 19;
}
/* edit date (time=0) or time (time=1) in a box; Enter writes the clock */
static void edit_datetime(int time) {
    static const u8 lo[] = { 0, 1, 1, 0, 0, 0 }, hi[] = { 99, 12, 31, 23, 59, 59 };
    u32 v[6], cent;
    int f0 = time ? 3 : 0, sel = 0;
    rtc_read(v, &cent);
    for (;;) {
        int i; u16 k;
        vrect(22, 9, 58, 15, ' ', C->bar);
        vbox(22, 9, 58, 15, 1, C->bar);
        vstr(25, 10, time ? "Set Time (hh:mm:ss)" : "Set Date (mm/dd/yyyy)", C->bar);
        for (i = 0; i < 3; i++) {
            static const u8 xs[] = { 25, 28, 31 };
            int fi = time ? 3 + i : (i == 0 ? 1 : i == 1 ? 2 : 0);
            u8 a = (i == sel) ? C->hi : C->bar;
            if (!time && fi == 0) LINE(xs[i], 12, a, "%02u%02u", cent, v[0]);
            else LINE(xs[i], 12, a, "%02u", v[fi]);
            if (i < 2) vput(xs[i] + 2, 12, time ? ':' : '/', C->bar);
        }
        vstr(25, 14, "\x1B\x1A field  PgUp/PgDn +/- change", C->bar);
        k = getkey();
        if ((k & 0xFF) == 0x1B) return;
        if ((k & 0xFF) == 0x0D) {
            struct regs r = {0};
            if (!time) { r.eax = 0x0500; r.ecx = (tobcd(cent) << 8) | tobcd(v[0]); r.edx = (tobcd(v[1]) << 8) | tobcd(v[2]); }
            else { r.eax = 0x0300; r.ecx = (tobcd(v[3]) << 8) | tobcd(v[4]); r.edx = tobcd(v[5]) << 8; }
            bios_int(0x1A, &r);
            return;
        }
        {   int fi = time ? 3 + sel : (sel == 0 ? 1 : sel == 1 ? 2 : 0), d = 0;
            (void)f0;
            if ((k >> 8) == 0x4B) sel = (sel + 2) % 3;
            else if ((k >> 8) == 0x4D || (k & 0xFF) == 0x09) sel = (sel + 1) % 3;
            else if ((k >> 8) == 0x49 || (k & 0xFF) == '+' || (k >> 8) == 0x48) d = 1;
            else if ((k >> 8) == 0x51 || (k & 0xFF) == '-' || (k >> 8) == 0x50) d = -1;
            if (d > 0) { if (fi == 0 && v[0] == 99) { v[0] = 0; cent = cent == 19 ? 20 : 19; } else v[fi] = v[fi] >= hi[fi] ? lo[fi] : v[fi] + 1; }
            if (d < 0) { if (fi == 0 && v[0] == 0) { v[0] = 99; cent = cent == 20 ? 19 : 20; } else v[fi] = v[fi] <= lo[fi] ? hi[fi] : v[fi] - 1; }
        }
    }
}

/* ---------------------------------------------------------------- advanced setup page */
#define LIST_Y0 4
#define LIST_ROWS 17
/* options a list really has on this machine: the 360's and 750's parallel port has no EPP (PS2 refuses epp2);
 * the 750's audio IRQ is 5 or 10 only */
static int lpt_modes(const struct setting *s) {
    if (s->id == S_LPT_MODE && (is_360() || IS_SL)) return 2;
    if (s->id == S_C_AIRQ && IS_SL) return 2;
    return s->nopt;
}
static void value_text(char *b, const struct setting *s) {
    if (s->kind == K_DATE || s->kind == K_TIME) {
        u32 v[6], cent; rtc_read(v, &cent);
        if (s->kind == K_DATE) SFMT(b, "%02u/%02u/%02u%02u", v[1], v[2], cent, v[0]);
        else SFMT(b, "%02u:%02u:%02u", v[3], v[4], v[5]);
        return;
    }
    if (!avail[s->id]) { SFMT(b, "N/A"); return; }
    if (s->kind == K_MIN) { if (val[s->id]) SFMT(b, "%u Min", (u32)val[s->id]); else SFMT(b, "Disabled"); return; }
    SFMT(b, "%s", (u32)s->opt[val[s->id]]);
}
/* wait for a key; meanwhile redraw the visible Date/Time rows whenever the RTC second changes (like AMI/Award) */
static u8 *pg; static int npg;   /* the group page's rows: a run of vis[] behind its header */
static u16 wait_key_clock(int top, int sel) {
    u8 last = 0xFF; char b[24]; int row;
    for (;;) {
        u8 sec;
        if (key_waiting()) return getkey();
        if (cmos_read(0x0A) & 0x80) continue;           /* update in progress: values not stable */
        sec = cmos_read(0x00);
        if (sec == last) continue;
        last = sec;
        for (row = 0; row < LIST_ROWS && top + row < npg; row++) {
            const struct setting *s = &set[pg[top + row]];
            if (s->kind != K_DATE && s->kind != K_TIME) continue;
            value_text(b, s);
            LINE(29, LIST_Y0 + row, top + row == sel ? C->bar : C->val, " %-20s", (u32)b);
        }
    }
}
static int selectable(int i) {
    const struct setting *s = &set[i];
    if (s->kind == K_HDR || s->id == S_EXP) return 0;
    if (s->kind == K_DATE || s->kind == K_TIME) return 1;
    return avail[s->id];
}
static void wrap(int x, int y, int w, int rows, const char *t, u8 a) {
    while (*t && rows--) {
        int n = slen(t), cut = n;
        char b[80]; int i;
        if (n > w) { cut = w; while (cut > 0 && t[cut] != ' ') cut--; if (!cut) cut = w; }
        for (i = 0; i < cut; i++) b[i] = t[i];
        b[cut] = 0;
        vstr(x, y++, b, a);
        t += cut; while (*t == ' ') t++;
    }
}
static void change(int i, int d) {
    const struct setting *s = &set[i];
    int id = s->id;
    if (settings_ro()) {
        message("Settings are view-only on this model for now.", "Send LOG.TXT so they can be checked first.");
        return;
    }
    if (s->kind == K_LIST) { int n = lpt_modes(s); val[id] = (val[id] + n + d) % n; }
    else if (s->kind == K_MIN) { val[id] += d; if (val[id] < 0) val[id] = s->max; if (val[id] > s->max) val[id] = 0; }
}
static int step(int sel, int d) { int t = npg; do sel = (sel + npg + d) % npg; while (!selectable(pg[sel]) && --t); return sel; }
/* one settings group (hv = vis[] index of its header): list on the left, options and help on the right */
static void page_advanced(int hv) {
    int sel = 0, top = 0;
    pg = &vis[hv + 1];
    for (npg = 0; hv + 1 + npg < nvis && set[pg[npg]].kind != K_HDR; npg++) ;
    if (!selectable(pg[0])) sel = step(0, 1);
    for (;;) {
        int i, row, e; u16 k;
        char b[80];
        const struct setting *cur;
        header(set[vis[hv]].name);
        vbox(0, 3, 79, 22, 1, C->n);
        for (i = 4; i < 22; i++) vput(52, i, '\xB3', C->n);
        vput(52, 3, '\xD1', C->n); vput(52, 22, '\xCF', C->n);
        if (sel < top) top = sel;
        if (sel >= top + LIST_ROWS) top = sel - LIST_ROWS + 1;
        for (row = 0; row < LIST_ROWS && top + row < npg; row++) {
            int y = LIST_Y0 + row, ok = selectable(pg[top + row]);
            value_text(b, &set[resolve(pg[top + row])]);
            LINE(2, y, ok ? C->n : C->dis, "%-26s", (u32)set[pg[top + row]].name);
            LINE(29, y, top + row == sel ? C->bar : (ok ? C->val : C->dis), " %-20s", (u32)b);
        }
        if (top > 0) vput(50, LIST_Y0, '\x18', C->hi);
        if (top + LIST_ROWS < npg) vput(50, LIST_Y0 + LIST_ROWS - 1, '\x19', C->hi);
        cur = &set[resolve(pg[sel])];
        {   int y = 5;
            vstr(54, 4, "Available Options:", C->title);
            if (cur->kind == K_LIST)
                for (i = 0; i < lpt_modes(cur) && y < 12; i++, y++)
                    LINE(55, y, i == val[cur->id] ? C->bar : C->n, "%c %-20s", (u32)(i == val[cur->id] ? '\x10' : ' '), (u32)cur->opt[i]);
            else if (cur->kind == K_MIN) LINE(55, y, C->n, "Disabled, 1 - %u Min", (u32)cur->max);
            else vstr(55, y, "Press Enter to edit", C->n);
            wrap(54, 13, 24, 8, cur->help, C->help);
        }
        keyline("ESC:Back  \x18\x19:Select  PgUp/PgDn:Modify  Enter:Edit  F2/F3:Color  F10:Save");
        k = wait_key_clock(top, sel);
        e = cur->kind == K_DATE || cur->kind == K_TIME;
        if ((k & 0xFF) == 0x1B) return;
        if ((k >> 8) == 0x44) { if (confirm("Save current settings and restart", 1)) { void save_and_restart(void); save_and_restart(); } continue; }
        if ((k >> 8) == 0x3C) { cycle_scheme(1); continue; }
        if ((k >> 8) == 0x3D) { cycle_scheme(-1); continue; }
        if ((k >> 8) == 0x48) sel = step(sel, -1);
        else if ((k >> 8) == 0x50) sel = step(sel, 1);
        else if (!selectable(pg[sel])) continue;
        else if ((k >> 8) == 0x49 || (k & 0xFF) == '+' || (k & 0xFF) == 0x0D) { if (e) edit_datetime(cur->kind == K_TIME); else change(resolve(pg[sel]), 1); }
        else if ((k >> 8) == 0x51 || (k & 0xFF) == '-') { if (e) edit_datetime(cur->kind == K_TIME); else change(resolve(pg[sel]), -1); }
        if (val[S_LPT_MODE] == 2 && val[S_LPT_ADDR] == 0 && avail[S_LPT_MODE]) {
            message("EPP mode cannot be used at address 3BCh.", "The address was changed to 378h.");
            val[S_LPT_ADDR] = 1;
        }
    }
}

/* ---------------------------------------------------------------- system information */
/* extended memory in KB: ask the BIOS (E801h, then 88h); CMOS 30h/31h only as a last resort
 * (the 755C does not keep its memory size there) */
static u32 ext_cache;
static u32 ext_kb(void) {
    struct regs r = {0};
    u32 v = 0;
    if (ext_cache) return ext_cache;
    r.eax = 0xE801; bios_int(0x15, &r);
    if (!(r.flags & 1) && ((r.eax >> 8) & 0xFF) != 0x86) {
        u32 lo = r.eax & 0xFFFF, hi = r.ebx & 0xFFFF;
        if (!lo && !hi) { lo = r.ecx & 0xFFFF; hi = r.edx & 0xFFFF; }
        v = lo + hi * 64;
    }
    if (!v) { r = (struct regs){0}; r.eax = 0x8800; bios_int(0x15, &r); if (!(r.flags & 1)) v = r.eax & 0xFFFF; }
    if (!v) v = cmos_read(0x30) | (cmos_read(0x31) << 8);
#ifndef C_ONLY
    /* 760: E801h fails and 88h/CMOS 30h stop at 64 MB. IBM's own E820h/C7h code (bank5 F000:87F0-88D4) takes the
       memory above 16 MB from CMOS 36h/37h in 64 KB units (72 MB machine: 0380h = 56 MB + 16 MB). */
    if (is_760() && v >= 15360) {
        u32 hi = cmos_read(0x36) | (cmos_read(0x37) << 8);
        if (hi && hi < 0x4000) v = 15360 + hi * 64;
    }
#endif
    return ext_cache = v;
}
static void sysinfo_lines(int y, u8 a) {
    char b[80];
    struct regs r = {0};
    u32 base, ext, c, h, s, sig = cpu_sig();
    int n;
    LINE(3, y++, a, "Processor        : Intel %s, %u MHz   (CPUID %x)", (u32)cpu_name(), cpu_mhz(), sig);
    bios_int(0x12, &r); base = r.eax & 0xFFFF;
    ext = ext_kb();
    LINE(3, y++, a, "Memory           : %u KB total (%u KB base, %u KB extended)", ext + 1024, base, ext);
    {   static const char *fd[] = { "None", "360 KB 5.25\"", "1.2 MB 5.25\"", "720 KB 3.5\"", "1.44 MB 3.5\"", "2.88 MB 3.5\"" };
        u8 t = cmos_read(0x10) >> 4;
        LINE(3, y++, a, "Diskette Drive A : %s", (u32)(t < 6 ? fd[t] : "?"));
    }
    probe_disks();
    for (n = 0; n < 2; n++) {
        if (!disk_ok[n]) { if (n == 0) LINE(3, y++, a, "Hard Disk %u      : None", (u32)n); continue; }
        LINE(3, y++, a, "Hard Disk %u      : %s, %u MB", (u32)n, (u32)disk[n].model, disk[n].sectors / 2048);
        LINE(3, y++, a, "  Drive reports  : C/H/S %u/%u/%u, LBA %s", disk[n].cyl, disk[n].heads, disk[n].spt, (u32)(disk[n].lba ? "yes" : "no"));
        if (bios_geom(0x80 + n, &c, &h, &s))
            LINE(3, y++, a, "  BIOS uses      : C/H/S %u/%u/%u = %u MB usable by DOS", c, h, s, c * h * s / 2048);
        {   u32 cc = disk[n].cyl, hh = disk[n].heads;
            while (cc > 1024) { cc >>= 1; hh <<= 1; }
            if (hh > 255) LINE(3, y++, C->title, "  ! IBM translation needs %u heads: this BIOS cannot use the drive", hh);
        }
    }
    {   int i; char *o = b;
        for (i = 0; i < 4; i++) { u16 p = peekw(0x400 + i * 2); if (p) { SFMT(o, "COM%u %03xh  ", (u32)(i + 1), (u32)p); while (*o) o++; } }
        for (i = 0; i < 3; i++) { u16 p = peekw(0x408 + i * 2); if (p) { SFMT(o, "LPT%u %03xh  ", (u32)(i + 1), (u32)p); while (*o) o++; } }
        if (o == b) SFMT(b, "None");
        LINE(3, y++, a, "Ports            : %s", (u32)b);
    }
    {   struct smreq q;
        if (smget(&q, 0x0000, 0) == 0)
            LINE(3, y++, a, "System ID        : %04x, SMAPI BIOS %x.%02x, SMI port %04xh", q.ebx & 0xFFFF, (q.edi >> 8) & 0xFF, q.edi & 0xFF, (u32)smi_port);
        LINE(3, y++, a, "Power Source     : %s", (u32)(on_ac() ? "AC adapter" : "Battery"));
    }
}
static void page_sysinfo(void) {
    for (;;) {
        u16 k;
        header("SYSTEM INFORMATION");
        vbox(0, 3, 79, 22, 1, C->n);
        sysinfo_lines(5, C->n);
        keyline("ESC:Exit  F2/F3:Color");
        k = getkey();
        if ((k & 0xFF) == 0x1B || (k & 0xFF) == 0x0D) return;
        if ((k >> 8) == 0x3C) cycle_scheme(1);
        if ((k >> 8) == 0x3D) cycle_scheme(-1);
    }
}

/* ---------------------------------------------------------------- POST errors */
static const struct { u16 code; const char *what; } post_msgs[] = {
    { 161, "Dead CMOS battery" },
    { 163, "Time and date not set" },
    { 173, "Configuration data lost" },
    { 174, "Configuration error (device changed)" },
    { 175, "EEPROM checksum error" },
    { 177, "Supervisor password checksum error" },
    { 184, "Power-on password checksum error" },
    { 190, "Critically low battery" },
};
static int nerr;
static u16 errs[5];
/* POST error log: INT 15h AX=2100h -> BX = count, ES:DI = list of words (755C F000:8F81: EBDA:0018) */
static void read_post_errors(void) {
    struct regs r = {0};
    u32 i, n;
    r.eax = 0x2100; bios_int(0x15, &r);
    n = (r.flags & 1) || (r.eax & 0xFF00) ? 0 : r.ebx & 0xFFFF;
    if (n > 5) n = 5;
    for (i = 0; i < n; i++) {
        u16 w = peekw((r.es << 4) + (r.edi & 0xFFFF) + i * 2);
        errs[i] = (w >> 8) * 100 + (w & 0xFF);
    }
    nerr = n;
}
static int has_err(u16 c) { int i; for (i = 0; i < nerr; i++) if (errs[i] == c) return 1; return 0; }
static void page_errors(void) {
    int i, j;
    header("POWER-ON SELF TEST ERRORS");
    vbox(0, 3, 79, 22, 1, C->n);
    for (i = 0; i < nerr; i++) {
        const char *m = "(see the hardware maintenance manual)";
        for (j = 0; j < (int)(sizeof(post_msgs) / sizeof(post_msgs[0])); j++)
            if (post_msgs[j].code == errs[i]) m = post_msgs[j].what;
        LINE(6, 6 + i * 2, C->hi, "%03u  %s", errs[i], (u32)m);
    }
    keyline("Press any key to continue");
    getkey();
}

/* ---------------------------------------------------------------- IBM Easy-Setup */
void tp_ibm_stage2(void) {
    if (lh5_decode(PAYLOAD_LIN, IBM_LIN, payload_unp) == 0) {
        u32 i;
        for (i = PAYLOAD_LIN; i < 0x70000u; i++) pokeb(i, 0);
        tp_chain_ibm();
    }
    tp_return_to_bios();
}
#ifdef CHAIN_ROM
#define HAVE_IBM 1         /* 760: Easy-Setup stays in flash; IBM's launcher at F000:CHAIN_ROM runs it */
#else
#define HAVE_IBM (payload_len != 0)
#endif
static void launch_ibm(void) {
    u32 i;
#ifdef CHAIN_ROM
    cfg_save();
    tp_chain_ibm();
#endif
    if (!payload_len) return;
#ifdef FLOPPY
    if (!same_pn(bios_pn, payload_pn)) return;      /* Easy Setup is tied to its BIOS revision (older 755C BIOSes) */
#endif
    cfg_save();
    for (i = 0; i < 0x10000u; i++) pokeb(0x70000u + i, peekb(0x10000u + i));
    tp_goto_7000();
}
static void restart(void) {
    cfg_save();
    outb(0x64, 0xFE);
    for (;;) __asm__ volatile("hlt");
}
static void continue_boot(void) {
    cfg_save();
    set_text_mode();
#ifdef FLOPPY
    tp_boot_hdd();
#endif
}
void save_and_restart(void) {
    int f = save_settings();
    if (f) {
        char b[60]; int i, first = -1;
        for (i = 0; i < S_NONE; i++) if (smerr[i] && first < 0) first = i;
        for (i = 0; i < NSET; i++) if (set[i].id == first) break;
        SFMT(b, "%u setting(s) refused by the BIOS, e.g. %s (%02xh)", (u32)f, (u32)(i < NSET ? set[i].name : "?"), (u32)smerr[first]);
        message(b, "The other settings were saved.");
    }
    restart();
}

/* ---------------------------------------------------------------- main menu */
struct item { const char *name, *help; };
#ifdef MINI
static void summary_box(void);
/* 750 ROM build: what works without Advanced Setup (its settings are not mapped yet) */
static const struct item menu[] = {
    { "EASY SETUP",                 "IBM's graphical setup: configuration, date/time, password, startup, tests" },
    { "SYSTEM INFORMATION",         "Processor, memory, hard disk geometry, ports" },
    { "RESTART",                    "Restart the computer" },
    { "EXIT AND CONTINUE BOOTING",  "Start the operating system" },
};
#define NMENU (int)(sizeof(menu) / sizeof(menu[0]))
static void main_menu(void) {
    int sel = 0;
    for (;;) {
        int i; u16 k;
        header(0);
        vbox(14, 3, 65, 5 + NMENU * 2, 1, C->n);
        for (i = 0; i < NMENU; i++) {
            vrect(16, 5 + i * 2, 63, 5 + i * 2, ' ', i == sel ? C->bar : C->n);
            vcenter(5 + i * 2, menu[i].name, i == sel ? C->bar : C->hi);
        }
        vbox(2, 19, 77, 21, 0, C->n);
        vcenter(20, menu[sel].help, C->help);
        keyline("ESC:Exit  \x18\x19:Sel  Enter:Select");
        k = getkey();
        if ((k >> 8) == 0x48) sel = (sel + NMENU - 1) % NMENU;
        else if ((k >> 8) == 0x50) sel = (sel + 1) % NMENU;
        else if ((k & 0xFF) == 0x1B) { continue_boot(); return; }
        else if ((k & 0xFF) == 0x0D) {
            if (sel == 0) launch_ibm();
            else if (sel == 1) {            /* the boot summary box: the full page does not fit in the 750's flash */
                header("SYSTEM INFORMATION");
                summary_box();
                keyline("Press any key to return to the menu");
                getkey();
            }
            else if (sel == 2) { if (confirm("Restart", 1)) restart(); }
            else { continue_boot(); return; }
        }
    }
}
#else
/* two-column main menu: settings groups on the left, exits on the right, key legend and help line below */
enum { A_EASY = 100, A_INFO, A_SAVE, A_NOSAVE, A_BOOT, A_DUMP, A_DOS, A_SOUND };
static const struct item right[] = {
    { "Save Settings and Restart",  "Write the changed settings and restart the computer" },
    { "Restart Without Saving",     "Forget the changes and restart the computer" },
    { "Continue Booting",           "Forget the changes and start the operating system" },
#ifdef FLOPPY
    { "Dump BIOS to Floppy",        "Test disk only: read the BIOS flash chip into OLDBIOS.BIN (read only)" },
    { "PS2 Command Shell (DOS)",    "Test disk only: boot the DOS on this floppy and run IBM's PS2.EXE" },
    { "Sound Test",                 "Test disk only: speaker beep, sound chip check, tone" },
#endif
};
static const u8 right_act[] = { A_SAVE, A_NOSAVE, A_BOOT, A_DUMP, A_DOS, A_SOUND };
#define NRIGHT (int)(sizeof(right) / sizeof(right[0]))

#ifdef FLOPPY
static void dump_bios(void);
static void dos_shell(void);
static void sound_test(void);
#endif
static void menu_item(int x, int y, const char *s, int on) {
    vrect(x, y, x + 34, y, ' ', on ? C->bar : C->n);
    vstr(x + 2, y, s, on ? C->bar : C->hi);
}
static void easy_setup(void) {
#ifdef FLOPPY
    if (!same_pn(bios_pn, payload_pn)) {
#else
    if (!M->pn || !same_pn(M->pn, payload_pn)) {
#endif
        char t[70]; int i; const char *n = "another model";
        for (i = 0; machines[i].pn; i++) if (same_pn(machines[i].pn, payload_pn)) n = machines[i].name;
        SFMT(t, "This copy of tpsetup carries the Easy Setup of the %s.", (u32)n);
        message(t, "On this model: restart and press F1 at power-on.");
    }
    else if (!settings_dirty() || confirm("Discard changes and start Easy Setup", 0)) launch_ibm();
}
static void main_menu(void) {
    static char gname[8][32];
    const char *ln[9], *lh[9]; u8 la[9];
    int nl = 0, i, col = 0, row = 0;
    ln[nl] = "IBM Easy Setup"; lh[nl] = "IBM's graphical setup: configuration, password, startup sequence, tests"; la[nl++] = A_EASY;
    for (i = 0; i < nvis && nl < 7; i++) if (set[vis[i]].kind == K_HDR) {
        SFMT(gname[nl], "%s Setup", (u32)set[vis[i]].name);
        ln[nl] = gname[nl]; lh[nl] = set[vis[i]].help; la[nl++] = i;
    }
    ln[nl] = "System Information"; lh[nl] = "Processor, memory, hard disk geometry, ports"; la[nl++] = A_INFO;
    for (;;) {
        int n = col ? NRIGHT : nl, act; u16 k;
        if (row >= n) row = n - 1;
        header(0);
        vbox(1, 3, 78, 18, 1, C->n);
        for (i = 4; i < 18; i++) vput(40, i, '\xBA', C->n);
        vput(40, 3, '\xCB', C->n); vput(40, 18, '\xCA', C->n);
        for (i = 0; i < nl; i++) menu_item(3, 5 + i * 2, ln[i], !col && i == row);
        for (i = 0; i < NRIGHT; i++) menu_item(42, 5 + i * 2, right[i].name, col && i == row);
        vbox(1, 19, 78, 22, 0, C->n);
        vstr(3, 20, "ESC : Quit", C->n);
        vstr(27, 20, "\x18\x19\x1A\x1B : Select Item", C->n);
        vstr(55, 20, "F2/F3 : Change Color", C->n);
        vstr(3, 21, "Enter : Select", C->n);
        vstr(27, 21, "F10 : Save & Restart", C->n);
        LINE(55, 21, C->dis, "Color: %s", (u32)C->name);
        vrect(0, 23, 79, 23, ' ', C->title);
        vcenter(23, col ? right[row].help : lh[row], C->title);
#ifdef FLOPPY
        if (log_status == 0) vstr(2, 24, "LOG.TXT written to the floppy", C->dis);
        else if (log_status == -99) vstr(2, 24, "LOG.TXT not written (not reached)", C->hi);
        else LINE(2, 24, C->hi, "LOG.TXT NOT written: error %02x", (u32)(log_status & 0xFF));
#endif
        k = getkey();
        if ((k >> 8) == 0x48) row = (row + n - 1) % n;
        else if ((k >> 8) == 0x50) row = (row + 1) % n;
        else if ((k >> 8) == 0x4B || (k >> 8) == 0x4D || (k & 0xFF) == 0x09) col = !col;
        else if ((k >> 8) == 0x3C) cycle_scheme(1);
        else if ((k >> 8) == 0x3D) cycle_scheme(-1);
        else if ((k >> 8) == 0x44) { if (confirm("Save current settings and restart", 1)) save_and_restart(); }
        else if ((k & 0xFF) == 0x1B) {
            if (!settings_dirty() || confirm("Quit without saving", 0)) { continue_boot(); return; }
        }
        else if ((k & 0xFF) == 0x0D) {
            act = col ? right_act[row] : la[row];
            if (act < A_EASY) { page_advanced(act); continue; }
            switch (act) {
            case A_EASY: easy_setup(); break;
            case A_INFO: page_sysinfo(); break;
            case A_SAVE: if (confirm("Save current settings and restart", 1)) save_and_restart(); break;
            case A_NOSAVE: if (confirm("Restart without saving", 0)) restart(); break;
            case A_BOOT: if (!settings_dirty() || confirm("Quit without saving", 0)) { continue_boot(); return; } break;
#ifdef FLOPPY
            case A_DUMP: dump_bios(); break;
            case A_DOS: dos_shell(); break;
            case A_SOUND: sound_test(); break;
#endif
            }
        }
    }
}
#endif /* MINI */

static u32 mem_bad = 0xFFFFFFFFu;   /* KB address of the first bad block, 0 = all OK, ~0 = not run */
#ifdef FLOPPY
/* ---------------------------------------------------------------- debug log -> LOG.TXT */
static void lput(const char *t);
/* keyboard: send cmd, collect up to 3 reply bytes by polling (IRQ1 masked so the BIOS doesn't eat them) */
static int kbd_cmd(u8 cmd, u8 *rep) {
    int n = 0; u32 t;
    for (t = 0; t < 200000 && (inb(0x64) & 2); t++) ;
    outb(0x60, cmd);
    while (n < 3) {
        for (t = 0; t < 400000 && !(inb(0x64) & 1); t++) ;
        if (!(inb(0x64) & 1)) break;
        rep[n++] = inb(0x60);
    }
    return n;
}
static void kbd_id_log(void) {
    u8 m = inb(0x21), a[3], b[3]; int na, nb, i; char t[80], *o;
    cli(); outb(0x21, m | 2); sti();
    while (inb(0x64) & 1) inb(0x60);
    na = kbd_cmd(0xF2, a);                         /* read ID: FA AB 83 / AB 84 ... */
    nb = kbd_cmd(0xEC, b);                         /* IBM: keyboard layout ID, Easy-Setup's keyboard test uses it */
    cli(); outb(0x21, m); sti();
    o = t; SFMT(o, "\r\nKeyboard ID (F2):"); while (*o) o++;
    for (i = 0; i < na; i++) { SFMT(o, " %02x", (u32)a[i]); while (*o) o++; }
    SFMT(o, "   layout (ECh):"); while (*o) o++;
    for (i = 0; i < nb; i++) { SFMT(o, " %02x", (u32)b[i]); while (*o) o++; }
    SFMT(o, "\r\n"); lput(t);
}
#define LOGMAX 30000
#define LOGBUF 0x80000u                  /* free RAM before the OS loads */
static u32 logn;
static void lput(const char *t) { while (*t && logn < LOGMAX - 2) pokeb(LOGBUF + logn++, *t++); }
#define LOGF(f, ...) do { char _b[120]; u32 _v[] = { 0, ##__VA_ARGS__ }; sfmt(_b, f, _v + 1); lput(_b); } while (0)
static void lhex(const char *title, u32 lin, u32 n, int bytes_from_cmos) {
    u32 i;
    LOGF("\r\n%s\r\n", (u32)title);
    for (i = 0; i < n; i++) {
        u8 v = bytes_from_cmos ? cmos_read(i) : peekb(lin + i);
        if (i % 16 == 0) LOGF("%04x:", i);
        LOGF(" %02x", v);
        if (i % 16 == 15) lput("\r\n");
    }
}
/* write nsec sectors from linear src to the floppy at lba, a track at a time through 0800:0000 */
static int floppy_write_far(u16 lba, u32 nsec, u32 src) {
    u8 drv = peekb(0x7C46);
    u32 done = 0;
    while (done < nsec) {
        u32 l = lba + done, cnt, k, tries;
        u32 trk = l / 18, sec = l % 18;
        struct regs r;
        cnt = 18 - sec; if (cnt > nsec - done) cnt = nsec - done;
        for (k = 0; k < cnt * 512; k++) pokeb(0x8000u + k, peekb(src + done * 512 + k));
        for (tries = 0; tries < 3; tries++) {
            r = (struct regs){0};
            r.eax = 0x0300 | cnt; r.ebx = 0; r.es = 0x0800;
            r.ecx = ((trk / 2) << 8) | (sec + 1); r.edx = ((trk & 1) << 8) | drv;
            bios_int(0x13, &r);
            if (!(r.flags & 1)) break;
            r = (struct regs){0}; r.edx = drv; bios_int(0x13, &r);
        }
        if (tries == 3) return (r.eax >> 8) & 0xFF ? (int)((r.eax >> 8) & 0xFF) : -2;
        done += cnt;
    }
    return 0;
}
/* chain to the IBM DOS boot sector stored on this floppy (DOSBOOT.BIN, LBA at 0:7C4Bh): settings are not saved */
/* ---------------------------------------------------------------- sound test (test disk only)
 * 1. PC speaker: PIT channel 2 through port 61h.
 * 2. Look for the Windows Sound System codec (CS4248, AD1848 family): index, data, status and PIO data ports at
 *    base+0..3. Tried at 534/608/E84/F44 (on WSS cards the codec sits at base+4) and at 530/604/E80/F40.
 * 3. A tone through the codec by DMA (IRQ off, so no IRQ setting can get in the way), trying channels 1, 0 and 3.
 *    8 kHz, 8-bit mono: 500 Hz, then 1 kHz. */
static void snd_wait(u16 n) { u16 t0 = peekw(0x46C); u32 sp = 0; while ((u16)(peekw(0x46C) - t0) < n && ++sp < 30000000u) ; }
static void pc_beep(u16 hz, u16 ticks) {
    u16 div = (u16)(1193182u / hz);
    outb(0x43, 0xB6); outb(0x42, div & 0xFF); outb(0x42, div >> 8);
    outb(0x61, inb(0x61) | 3);
    snd_wait(ticks);
    outb(0x61, inb(0x61) & 0xFC);
}
static u16 cb;
static u8 cx_rd(u8 i) { outb(cb, i); return inb(cb + 1); }
static void cx_wr(u8 i, u8 v) { outb(cb, i); outb(cb + 1, v); }
static int cx_ready(void) { u32 n = 0; while ((inb(cb) & 0x80) && ++n < 300000u) ; return !(inb(cb) & 0x80); }
static int cx_probe(u16 b) {
    u8 s0, s1;
    cb = b;
    if (inb(b) == 0xFF && inb(b + 1) == 0xFF && inb(b + 2) == 0xFF) return 0;
    if (!cx_ready()) return 0;
    s0 = cx_rd(0); s1 = cx_rd(1);                    /* input gain registers: write, read back, restore */
    cx_wr(0, 0xA5); cx_wr(1, 0x5A);
    if ((cx_rd(0) & 0xEF) != 0xA5 || (cx_rd(1) & 0xEF) != 0x4A) { cx_wr(0, s0); cx_wr(1, s1); return 0; }
    cx_wr(0, s0); cx_wr(1, s1);
    return 1;
}
static const u8 sine16[16] = { 128, 177, 218, 246, 255, 246, 218, 177, 128, 79, 38, 10, 1, 10, 38, 79 };
#define SNDBUF 0x60000u                  /* 16000 bytes in one 64 KB DMA page, free before the OS loads */
static const u8 dmapage[4] = { 0x87, 0x83, 0x81, 0x82 };
static u16 dma_left(int ch) { u8 lo; outb(0x0C, 0); lo = inb(ch * 2 + 1); return lo | (inb(ch * 2 + 1) << 8); }
/* play SNDBUF (1 s of 500 Hz, 1 s of 1 kHz, auto-init) on DMA channels 1, 0, 3 in turn, IRQ off: the one whose
 * count moves is the chip's. Returns that channel, or -1. */
static int cx_play(void) {
    static const u8 chs[3] = { 1, 0, 3 };
    u8 o6 = cx_rd(6), o7 = cx_rd(7), o8 = cx_rd(8), o9 = cx_rd(9), o10 = cx_rd(10);
    u32 n, sp; int got = -1;
    for (n = 0; n < 16000u; n++) pokeb(SNDBUF + n, sine16[(n < 8000u ? n : n * 2) & 15]);
    cx_wr(10, o10 & 0xFD);                          /* no interrupt */
    cx_wr(0x40 | 9, 0x00);
    cx_wr(0x40 | 8, 0x00);                          /* 8 kHz (24.576 MHz / 3072), 8-bit unsigned, mono */
    cx_ready();
    cx_wr(0x40 | 9, 0x0C);                          /* DMA playback, one channel, autocalibrate */
    outb(cb, 9);
    cx_ready();
    for (sp = 0; (cx_rd(11) & 0x20) && sp < 500000u; sp++) ;
    cx_wr(15, 0xFF); cx_wr(14, 0xFF);
    cx_wr(6, 0x00); cx_wr(7, 0x00);                 /* DAC outputs: unmuted, 0 dB */
    for (n = 0; n < 3 && got < 0; n++) {
        int ch = chs[n]; u16 c0;
        outb(0x0A, 4 | ch); outb(0x0C, 0); outb(0x0B, 0x58 | ch);   /* single, auto-init, memory -> device */
        outb(ch * 2, 0); outb(ch * 2, 0);
        outb(ch * 2 + 1, (16000 - 1) & 0xFF); outb(ch * 2 + 1, (16000 - 1) >> 8);
        outb(dmapage[ch], SNDBUF >> 16);
        outb(0x0A, ch);
        cx_wr(9, 0x0D);
        c0 = dma_left(ch);
        snd_wait(3);
        if (dma_left(ch) != c0) { got = ch; snd_wait(70); }
        cx_wr(9, 0x0C);
        outb(0x0A, 4 | ch);
    }
    cx_wr(6, o6); cx_wr(7, o7); cx_wr(10, o10);
    cx_wr(0x40 | 8, o8); cx_ready();
    cx_wr(0x40 | 9, o9 & 0xFE); outb(cb, 9); cx_ready();
    cx_wr(9, o9);
    return got;
}
static void sound_test(void) {
    static const u16 ports[] = { 0x534, 0x608, 0xE84, 0xF44, 0x530, 0x604, 0xE80, 0xF40 };
    for (;;) {
        int a = read_setting(S_C_AUDIO), v = read_setting(S_C_VOL), i, r;
        u16 k, found = 0;
        char vb[12];
        header("Sound Test");
        vbox(3, 3, 76, 22, 1, C->n);
        if (v < 0) SFMT(vb, "n/a"); else SFMT(vb, "%u of 10", (u32)v);
        LINE(6, 5, C->n, "Audio %s   Speaker Volume %s",
             (u32)(a < 0 ? "n/a" : a ? "Enabled" : "DISABLED"), (u32)vb);
        vstr(6, 8, "1. PC speaker beep ...", C->n);
        pc_beep(1000, 36);
        vstr(30, 8, "done", C->hi);
        vstr(6, 10, "2. Sound chip (CS4248) ...", C->n);
        for (i = 0; i < 8 && !found; i++) if (cx_probe(ports[i])) found = ports[i];
        if (!found) {
            vstr(9, 11, "Not found: switched off (Audio setting) or dead.", C->hi);
        } else {
            cb = found;
            LINE(9, 11, C->n, "Found at %Xh, ID %02X", (u32)found, (u32)cx_rd(12));
            vstr(6, 13, "3. Tone through the chip ...", C->n);
            r = cx_play();
            if (r >= 0) LINE(9, 14, C->hi, "Played on DMA %u. Silent? Amp, speaker, cable or volume.", (u32)r);
            else vstr(9, 14, "No data taken on DMA 0, 1 or 3: chip not running.", C->hi);
        }
        keyline("Enter: test again    Esc: back");
        do k = getkey(); while ((k & 0xFF) != 0x0D && (k & 0xFF) != 0x1B);
        if ((k & 0xFF) == 0x1B) return;
    }
}
static void dos_shell(void) {
    u16 lba = peekw(0x7C4B);
    u8 drv = peekb(0x7C46);
    int tries;
    struct regs r;
    if (!lba) { message("This floppy has no DOS on it.", "Build the test disk with the DOS files (build.sh, IBM/dos)."); return; }
    if (settings_dirty() && !confirm("Discard Advanced Setup changes and boot DOS", 0)) return;
    cfg_save();
    for (tries = 0; tries < 3; tries++) {
        r = (struct regs){0};
        r.eax = 0x0201; r.ebx = 0; r.es = 0x0800;     /* es = 0 would mean "keep ES" in bios_int */
        r.ecx = ((lba / 36) << 8) | (lba % 18 + 1); r.edx = (((lba / 18) & 1) << 8) | drv;
        bios_int(0x13, &r);
        if (!(r.flags & 1) && peekw(0x81FE) == 0xAA55) break;
        r = (struct regs){0}; r.edx = drv; bios_int(0x13, &r);
    }
    if (tries == 3) { message("Could not read DOSBOOT.BIN.", "Check the floppy."); return; }
    set_text_mode();
    { int k; for (k = 0; k < 512; k++) pokeb(0x7C00 + k, peekb(0x8000 + k)); }
    __asm__ volatile("cli\n\txorw %%ax,%%ax\n\tmovw %%ax,%%ds\n\tmovw %%ax,%%es\n\tmovw %%ax,%%ss\n\t"
                     "movw $0x7C00,%%sp\n\tsti\n\tljmp $0,$0x7C00" : : "d"((u16)drv) : "ax", "memory");
}
void flash_grab(u32 sel, u32 dst_lin, u32 ce_chipset);
u32 flash_grab_sl(u32 sel, u32 dst_lin);       /* flash750.S: 750/750C/750P (486SL) */
u32 flash_grab_750ce(u32 sel, u32 dst_lin);    /* flash750.S: 750Ce */
u32 flash_grab_760(u32 sel, u32 dst_lin);      /* flash760.S: 760E/ED/EL (Intel PCI chipset) */
#define DUMPBUF 0x60000u                 /* 128 KB, free before the OS loads */
static void dump_bios(void) {
    u16 lba = peekw(0x7C49);
    int w, bad = 0, err = 0, ce = M->kind == MK_CE;
    int m750 = 0;
    u32 i;
    if (M->kind == MK_UNK || IS_SL) {               /* 750 family by board, any BIOS revision */
        u8 sub = board_sub();
        m750 = sub == 0x61 ? 1 : sub == 0x62 ? 2 : 0;    /* 61: 750/750C/750P (486SL), 62: 750Ce */
    }
    if (!lba) { message("This floppy has no OLDBIOS.BIN.", "Rebuild the test disk."); return; }
    if (((M->kind == MK_UNK || IS_SL) && !m750) || peekb(0xFFFFE) != (m750 ? 0xF8 : M->model)) {
        message("Dumping is not supported on this model.", "Known: 750 family, 755C/Cs, 355/360, 760, 512 KB models.");
        return;
    }
    header("Dump BIOS flash to OLDBIOS.BIN");
    vbox(4, 4, 75, 20, 1, C->n);
    if (ce) {
        vstr(7, 6, "Reads the whole 512 KB flash chip, 128 KB at a time, the same", C->n);
        vstr(7, 7, "way IBM's BIOS does it. Nothing is written to the chip.", C->n);
    } else {
        vstr(7, 6, "Reads the 256 KB flash chip (sel 0 = 00000, sel 1 = 20000), then", C->n);
        vstr(7, 7, "sel 2 and 3 as a mirror check. Nothing is written to the chip.", C->n);
    }
    for (w = 0; w < 4; w++) {
        u32 sel = ce ? 3 - w : w, sum[2] = {0, 0};
        u32 off = ce ? (u32)w * 0x20000u : (u32)(w & 1) * 0x20000u;   /* chip address shown */
        LINE(9, 10 + w * 2, C->n, "sel %u  flash %05x-%05x  reading...              ", sel, off, off + 0x1FFFF);
        if (m750 == 1 && flash_grab_sl(sel & 1, DUMPBUF)) {
            LINE(9, 10 + w * 2, C->hi, "sel %u  486SL registers would not unlock: nothing read", sel);
            err = 1; break;
        }
        if (m750 == 2) flash_grab_750ce(sel & 1, DUMPBUF);
        if (!m750 && is_760() && flash_grab_760(sel, DUMPBUF)) {
            LINE(9, 10 + w * 2, C->hi, "sel %u  not the Intel chipset IBM's 760 BIOS expects: nothing read", sel);
            err = 1; break;
        }
        if (!m750 && !is_760()) flash_grab(sel, DUMPBUF, ce);
        for (i = 0; i < 0x20000u; i++) sum[i >> 16] += peekb(DUMPBUF + i);
        LINE(9, 10 + w * 2, C->n, "sel %u  flash %05x-%05x  writing...              ", sel, off, off + 0x1FFFF);
        err = floppy_write_far(lba + w * 256, 256, DUMPBUF);
        if (err) { LINE(9, 10 + w * 2, C->hi, "sel %u  flash %05x-%05x  floppy write error %02x", sel, off, off + 0x1FFFF, (u32)(err & 0xFF)); break; }
        if ((ce && w < 2) || (!ce && (w & 1))) {   /* compressed area: one 128 KB sum */
            u8 s8 = (u8)(sum[0] + sum[1]);
            if (s8) bad++;
            LINE(9, 10 + w * 2, s8 ? C->hi : C->n, "sel %u  flash %05x-%05x  checksum %02x %s         ", sel, off, off + 0x1FFFF, (u32)s8, (u32)(s8 ? "BAD" : "ok"));
        } else {                                   /* two 64 KB banks */
            u8 a = (u8)sum[0], b = (u8)sum[1];
            if (a || b) bad++;
            LINE(9, 10 + w * 2, (a || b) ? C->hi : C->n, "sel %u  flash %05x-%05x  checksums %02x %02x %s  ", sel, off, off + 0x1FFFF, (u32)a, (u32)b, (u32)((a || b) ? "BAD" : "ok"));
        }
    }
    if (err) vstr(7, 18, "OLDBIOS.BIN not complete: floppy write error (write-protected?)", C->hi);
    else if (bad) vstr(7, 18, "OLDBIOS.BIN written, but some checksums are not 00 - send it anyway", C->hi);
    else if (ce) vstr(7, 18, "OLDBIOS.BIN written: 524288 bytes, all checksums 00. Copy it off.", C->hi);
    else vstr(7, 18, "OLDBIOS.BIN written: chip twice (2 x 256 KB), all sums 00. Copy it off.", C->hi);
    keyline("Press any key to return to the menu");
    getkey();
}
static int write_log(void) {
    u16 lba = peekw(0x7C42), nsec = peekw(0x7C44);
    u8 drv = peekb(0x7C46);
    u32 done = 0, total, i;
    if (!nsec) return -1;
    total = (logn + 511) / 512;
    if (total > nsec) total = nsec;
    for (i = logn; i < total * 512; i++) pokeb(LOGBUF + i, ' ');
    if (total * 512 >= 2) { pokeb(LOGBUF + total * 512 - 2, '\r'); pokeb(LOGBUF + total * 512 - 1, '\n'); }
    while (done < total) {
        u32 l = lba + done, cnt, k, tries;
        u32 trk = l / 18, sec = l % 18;
        struct regs r;
        cnt = 18 - sec; if (cnt > total - done) cnt = total - done;
        for (k = 0; k < cnt * 512; k++) pokeb(0x8000u + k, peekb(LOGBUF + done * 512 + k));
        for (tries = 0; tries < 3; tries++) {
            r = (struct regs){0};
            r.eax = 0x0300 | cnt; r.ebx = 0; r.es = 0x0800;
            r.ecx = ((trk / 2) << 8) | (sec + 1); r.edx = ((trk & 1) << 8) | drv;
            bios_int(0x13, &r);
            if (!(r.flags & 1)) break;
            r = (struct regs){0}; r.edx = drv; bios_int(0x13, &r);
        }
        if (tries == 3) return (r.eax >> 8) & 0xFF ? (int)((r.eax >> 8) & 0xFF) : -2;
        done += cnt;
    }
    return 0;
}
/* every SMAPI "get" this setup uses (even function numbers only: gets never change anything) */
static const u16 probe[][2] = {
    {0x0000,0},{0x0001,0},{0x0002,0},{0x0007,0},{0x1000,0},{0x1002,0},{0x1008,0},{0x100C,0},{0x1200,0},
    {0x1302,0},{0x1402,0},{0x1404,0},{0x1502,0x100},{0x1602,0},{0x1700,0},{0x1900,0},{0x2002,0},
    {0x2200,0},{0x3000,0},{0x3100,0},{0x3200,0},{0x3202,0xF300},{0x3202,0xF400},{0x3202,0x100},
    {0x3202,0x200},{0x3204,0x100},{0x3204,0x200},{0x3206,0},{0x3300,0},{0x3400,0},{0x3402,0},
    {0x3500,0},{0x4000,0x100},{0x4000,0x200},{0x4100,0x100},{0x4100,0x200},{0x4102,0},{0x4200,0x100},
    {0x4200,0x200},{0x4400,0},{0x4600,0},{0x4800,0},{0x4900,0x100},{0x4A00,0},
};
static void build_log(void) {
    struct regs r;
    int d, i;
    logn = 0;
    {   r = (struct regs){0}; r.eax = 0x0400; bios_int(0x1A, &r);
        u32 dt = r.ecx, dd = r.edx;
        r = (struct regs){0}; r.eax = 0x0200; bios_int(0x1A, &r);
        LOGF("tpsetup boot-floppy log v2  %02x%02x-%02x-%02x %02x:%02x:%02x\r\n", (dt >> 8) & 0xFF, dt & 0xFF,
             (dd >> 8) & 0xFF, dd & 0xFF, (r.ecx >> 8) & 0xFF, r.ecx & 0xFF, (r.edx >> 8) & 0xFF);
    }
    lput("Read-only probe: nothing here writes to CMOS, flash or the hard disk.\r\n");
    {   char t[33];
        for (i = 0; i < 32; i++) { u8 c = peekb(0xF0000u + i); t[i] = (c >= ' ' && c < 127) ? c : '.'; }
        t[32] = 0;
        LOGF("\r\nF000:0000  %s\r\n", (u32)t);
        LOGF("Machine: ThinkPad %s (kind %u)\r\n", (u32)M->name, (u32)M->kind);
    }
    lhex("F000:FFF0 (reset vector, date, model byte)", 0xFFFF0u, 16, 0);
    r = (struct regs){0}; r.eax = 0xC000; bios_int(0x15, &r);
    if (!(r.flags & 1)) lhex("INT 15h C0h configuration table", ((u32)r.es << 4) + (r.ebx & 0xFFFF), 16, 0);
    lhex("CMOS 00h-7Fh", 0, 128, 1);
    lhex("BIOS data area 0040:0000", 0x400, 256, 0);
    kbd_id_log();
    {   u16 ebda = peekw(0x40E);
        LOGF("\r\nEBDA segment %04x\r\n", ebda);
        if (ebda) lhex("EBDA first 256 bytes", (u32)ebda << 4, 256, 0);
    }
    r = (struct regs){0}; r.eax = 0x8800; bios_int(0x15, &r);
    LOGF("\r\nINT 15h 88h extended memory %u KB\r\n", r.eax & 0xFFFF);
    LOGF("CMOS 17/18h %u KB, 30/31h %u KB, 36/37h %u x 64 KB\r\n", cmos_read(0x17) | (cmos_read(0x18) << 8),
         cmos_read(0x30) | (cmos_read(0x31) << 8), cmos_read(0x36) | (cmos_read(0x37) << 8));
    r = (struct regs){0}; r.eax = 0xE801; bios_int(0x15, &r);
    LOGF("INT 15h E801h CF=%u AX=%04x BX=%04x CX=%04x DX=%04x -> using %u KB extended\r\n", r.flags & 1,
         r.eax & 0xFFFF, r.ebx & 0xFFFF, r.ecx & 0xFFFF, r.edx & 0xFFFF, ext_kb());
    {   u32 cr0; __asm__ volatile("movl %%cr0,%0" : "=r"(cr0));
        LOGF("CR0 %08x (CD=%u NW=%u)  CPU loop counts: LOOP %u, DEC/JNZ %u per 50 ms\r\n", cr0, (cr0 >> 30) & 1, (cr0 >> 29) & 1,
             cpu_count(0), cpu_count(1));
    }
    if (mem_bad == 0) lput("Memory test: OK\r\n"); else if (mem_bad != 0xFFFFFFFFu) LOGF("Memory test: error near %u KB\r\n", mem_bad);
    LOGF("CPU %s %u MHz, CPUID %08x, TSC %u\r\n", (u32)cpu_name(), cpu_mhz(), cpu_sig(), (u32)cpu_has_tsc());
    LOGF("SMI port %04x (CMOS 7E/7F %04x)%s\r\n\r\nSMAPI gets (BX CX -> AH  EBX ECX EDX ESI EDI)\r\n", (u32)smi_port, cmos_read(0x7E) | (cmos_read(0x7F) << 8), (u32)(smi_dead ? "  (always busy: given up)" : ""));
    for (i = 0; i < (int)(sizeof(probe) / sizeof(probe[0])); i++) {
        struct smreq q;
        int ah = smget(&q, probe[i][0], probe[i][1]);
        LOGF("%04x %04x -> %02x  %08x %08x %08x %08x %08x\r\n", (u32)probe[i][0], (u32)probe[i][1], (u32)ah,
             q.ebx, q.ecx, q.edx, q.esi, q.edi);
    }
    if (is_760()) {   /* PCI chipset: which Intel parts, and the shadow (PAM) state IBM's flash launcher changes */
        static const u8 dv[] = { 0, 8, 0x10, 0x38, 0x48, 0x50, 0x58, 0x60 };
        struct smreq q;
        lput("\r\n760 PCI bus 0 (vendor:device class)\r\n");
        for (i = 0; i < (int)sizeof(dv); i++) {
            u32 a = 0x80000000u | ((u32)dv[i] << 8), id, cl;
            outl(0xCF8, a); id = inl(0xCFC);
            if ((id & 0xFFFF) == 0xFFFF) continue;
            outl(0xCF8, a | 8); cl = inl(0xCFC);
            LOGF("  dev %u fn %u  %04x:%04x  class %06x\r\n", (u32)(dv[i] >> 3), (u32)(dv[i] & 7), id & 0xFFFF, id >> 16, cl >> 8);
        }
        outl(0xCF8, 0x80000058u); LOGF("  PAM 58h-5Bh %08x", inl(0xCFC));
        outl(0xCF8, 0x8000005Cu); LOGF("  5Ch-5Fh %08x", inl(0xCFC));
        outl(0xCF8, 0x8000084Cu); LOGF("  PIIX 4Ch-4Fh %08x  port 98h %02x\r\n", inl(0xCFC), (u32)inb(0x98));
        if (!smget(&q, 0, 0)) LOGF("  SMAPI system ID %02x -> IBM flasher file $00%02X000.FL1\r\n", q.ebx & 0xFF,
            (u32)((q.ebx & 0xFF) == 0x11 ? 0x1D : (q.ebx & 0xFF) == 0x18 ? 0x1E : (q.ebx & 0xFF) == 0x21 ? 0x22 : 0));
    }
    if (IS_SL) {   /* 82360SL second NVRAM bank (74h/76h): PS2 keeps the SMI port at 7E/7Fh there */
        struct smreq q; int ah;
        lput("\r\n750 NVRAM bank 2 (ports 74h/76h)\r\n");
        for (i = 0; i < 0x80; i++) LOGF("%s%02x%s", (u32)(i % 16 ? "" : "  "), nv2_read(i), (u32)(i % 16 == 15 ? "\r\n" : " "));
        ah = smget(&q, 0x8600, 6);
        LOGF("SMAPI 8600h CL=06 (audio) -> %02x CF=%u  ECX %08x  (CH bit 2 = audio off)\r\n", (u32)ah, q.cf, q.ecx);
    }
    if (IS_SL) LOGF("\r\n750 CMOS checksums: CRC 32/33h %04x (computed %04x), CRC 40/41h %04x (computed %04x) -> %s\r\n",
        (cmos_read(0x32) << 8) | cmos_read(0x33), (u32)c_crc(), (cmos_read(0x40) << 8) | cmos_read(0x41), (u32)v_crc(),
        (u32)(v_check() ? "OK, settings writable" : "MISMATCH, settings view-only"));
    if (IS_C) LOGF("\r\n755C CMOS checksums: CRC 32/33h %04x (computed %04x), sum 40h %02x (computed %02x) -> %s\r\n",
        (cmos_read(0x32) << 8) | cmos_read(0x33), (u32)c_crc(), cmos_read(0x40), (u32)c_sum(), (u32)(c_check() ? "OK, settings writable" : "MISMATCH, settings view-only"));
    lput("\r\nSettings as tpsetup reads them\r\n");
    for (i = 0; i < NSET; i++) {
        char b[40];
        if (set[i].kind != K_LIST && set[i].kind != K_MIN) continue;
        value_text(b, &set[resolve(i)]);
        LOGF("  %-28s %s\r\n", (u32)set[i].name, (u32)b);
    }
    probe_disks();
    for (d = 0; d < 2; d++) {
        u32 c, h, sct;
        LOGF("\r\n--- hard disk %u ---\r\n", d);
        if (bios_geom(0x80 + d, &c, &h, &sct)) LOGF("INT 13h 08h: C/H/S %u/%u/%u\r\n", c, h, sct);
        if (disk_ok[d]) {
            struct ata *a = &disk[d];
            LOGF("IDENTIFY: %s\r\n  default C/H/S %u/%u/%u, current %u/%u/%u (valid %u), LBA %u, sectors %u\r\n",
                 (u32)a->model, a->cyl, a->heads, a->spt, a->ccyl, a->cheads, a->cspt, a->cur_valid, a->lba, a->sectors);
        } else lput("IDENTIFY: no drive\r\n");
    }
    lput("\r\nend of log\r\n");
}

#endif /* FLOPPY: log */

/* ---------------------------------------------------------------- AMI-style POST summary
 * Floppy build: every boot of the tpsetup floppy. ROM build: the BIOS calls us at the end of POST
 * (0:04F0 = "TPBS", see docs/755c.md) with F1 not pressed and no POST errors. */
#ifdef FLOPPY
#endif
static void summary_box(void) {
    char b[40];
    u32 base, ext;
    struct regs r = {0};
    int y = 3, n;
    static const char *fd[] = { "None", "360 KB 5\xAC\"", "1.2 MB 5\xAC\"", "720 KB 3\xAB\"", "1.44 MB 3\xAB\"", "2.88 MB 3\xAB\"" };
    u8 ft = cmos_read(0x10);
    vbox(1, 5, 78, 16, 1, 0x0F);           /* below the memory count, AMI style */
    vrect(2, 6, 77, 6, ' ', 0x0F);
    {   char t[70]; SFMT(t, "System Configuration  -  IBM ThinkPad %s", (u32)M->name); vcenter(6, t, 0x0F); }
    vput(1, 7, '\xCC', 0x0F); vput(78, 7, '\xB9', 0x0F);
    for (n = 2; n < 78; n++) vput(n, 7, '\xCD', 0x0F);
    vput(40, 7, '\xD1', 0x0F); vput(40, 16, '\xCF', 0x0F);
    for (n = 8; n < 16; n++) vput(40, n, '\xB3', 0x0F);
    bios_int(0x12, &r); base = r.eax & 0xFFFF;
    ext = ext_kb();
    y = 8;
    LINE(3, y++, 0x07, "Main Processor     : %s", (u32)cpu_name());
    LINE(3, y++, 0x07, "Numeric Processor  : %s", (u32)"Built-In");
    LINE(3, y++, 0x07, "Processor Clock    : %u MHz", cpu_mhz());
    LINE(3, y++, 0x07, "Floppy Drive A:    : %s", (u32)((ft >> 4) < 6 ? fd[ft >> 4] : "?"));
    LINE(3, y++, 0x07, "Display Type       : %s", (u32)"VGA / LCD");
    LINE(3, y++, 0x07, "BIOS Part Number   : %s", (u32)bios_pn);
    LINE(3, y++, 0x07, "BIOS Date          : %s", (u32)bios_date);
    y = 8;
    LINE(42, y++, 0x07, "Base Memory   : %u KB", base);
    LINE(42, y++, 0x07, "Ext. Memory   : %u KB %s", ext, (u32)(mem_bad == 0 ? "OK" : mem_bad == 0xFFFFFFFFu ? "" : "ERROR"));
    probe_disks();
    for (n = 0; n < 2; n++) {
        if (disk_ok[n]) SFMT(b, "%u MB %s", disk[n].sectors / 2048, (u32)(disk[n].lba ? "LBA" : "CHS"));
        else SFMT(b, "None");
        LINE(42, y++, 0x07, "Hard Disk %c:  : %s", (u32)(n ? 'D' : 'C'), (u32)b);
    }
    {   int i; char *o = b; *o = 0;
        for (i = 0; i < 4; i++) { u16 p = peekw(0x400 + i * 2); if (p) { SFMT(o, "COM%u %03X ", (u32)(i + 1), (u32)p); while (*o) o++; } }
        if (o == b) SFMT(b, "None");
        LINE(42, y++, 0x07, "Serial Ports  : %s", (u32)b);
        o = b; *o = 0;
        for (i = 0; i < 3; i++) { u16 p = peekw(0x408 + i * 2); if (p) { SFMT(o, "LPT%u %03X ", (u32)(i + 1), (u32)p); while (*o) o++; } }
        if (o == b) SFMT(b, "None");
        LINE(42, y++, 0x07, "Parallel Ports: %s", (u32)b);
    }
    LINE(42, y++, 0x07, "Power Source  : %s", (u32)(on_ac() ? "AC" : "Battery"));
    /* hard disk geometry under the box */
    y = 18;
    for (n = 0; n < 2; n++) {
        u32 c, h, s;
        if (!disk_ok[n]) continue;
        LINE(2, y++, 0x07, "Hard Disk %c: %s", (u32)(n ? 'D' : 'C'), (u32)disk[n].model);
        LINE(2, y, 0x07, "  Drive reports C/H/S %u/%u/%u", disk[n].cyl, disk[n].heads, disk[n].spt);
        if (bios_geom(0x80 + n, &c, &h, &s)) LINE(40, y, 0x07, "BIOS uses C/H/S %u/%u/%u", c, h, s);
        y++;
        {   u32 cc = disk[n].cyl, hh = disk[n].heads;
            while (cc > 1024) { cc >>= 1; hh <<= 1; }
            if (hh > 255) LINE(2, y++, 0x0F, "  ! IBM translation needs %u heads: this BIOS cannot use the drive", hh);
        }
    }
}
#ifdef FLOPPY
/* AMI-style memory count. Above 1 MB every 64 KB block gets a 256-byte pattern written and read
 * back through INT 15h AH=87h (nothing lives in extended memory before the OS loads). */
static u8 gdt[48], mpat[256], mbak[256];
static u32 lin_of(void *p) { u16 ds; __asm__ volatile("movw %%ds,%0" : "=r"(ds)); return ((u32)ds << 4) + (u16)(u32)p; }
static int blockmove(u32 src, u32 dst, u16 bytes) {
    struct regs r = {0};
    int i;
    for (i = 0; i < 48; i++) gdt[i] = 0;
    gdt[0x10] = 0xFF; gdt[0x11] = 0xFF; gdt[0x12] = src; gdt[0x13] = src >> 8; gdt[0x14] = src >> 16; gdt[0x15] = 0x93;
    gdt[0x18] = 0xFF; gdt[0x19] = 0xFF; gdt[0x1A] = dst; gdt[0x1B] = dst >> 8; gdt[0x1C] = dst >> 16; gdt[0x1D] = 0x93;
    gdt[0x17] = src >> 24; gdt[0x1F] = dst >> 24;
    { u32 g = lin_of(gdt); r.es = g >> 4; r.esi = g & 15; }
    r.eax = 0x8700; r.ecx = bytes / 2;
    bios_int(0x15, &r);
    return (r.flags & 1) || ((r.eax >> 8) & 0xFF);
}
static int f1_hit;
/* stage marker, bottom-right corner: tells us where a real machine stops */
#ifdef FLOPPY
static void stage(char c) { vput(79, 24, c, 0x0E); }
#else
static void stage(char c) { (void)c; }
#endif
static int tick_stuck;
static void poll_f1(void) { while (key_waiting()) { u16 k = getkey(); if ((k >> 8) == 0x3B) f1_hit = 1; } }
static void memory_count(void) {
    struct regs r = {0};
    u32 ext, kb, bad = 0, base, step_t, i;
    u16 t0 = peekw(0x46C);
    bios_int(0x12, &r); base = r.eax & 0xFFFF;
    ext = ext_kb();                                      /* same figure as the summary box */
    vfill(0, 24, 0x07);
    LINE(0, 0, 0x0F, "IBM ThinkPad %s  BIOS %s %s  Setup " TPSETUP_VER, (u32)M->name, (u32)bios_pn, (u32)bios_date);
    LINE(0, 1, 0x07, "Intel %s-%u CPU", (u32)cpu_name(), cpu_mhz());
    vstr(0, 24, "Press <F1> to enter SETUP", 0x07);
    stage('1');
    for (kb = 0; kb <= base; kb += 64) LINE(0, 3, 0x07, "%7uKB", kb > base ? base : kb);
    step_t = 0;
    stage('2');
    for (kb = 0; kb < ext; kb += 64) {
        u32 a = 0x100000u + kb * 1024u;
        for (i = 0; i < 256; i++) mpat[i] = (u8)(i ^ (a >> 16) ^ 0xA5);
        if (blockmove(a, lin_of(mbak), 256) || blockmove(lin_of(mpat), a, 256)) { bad = kb + 1024; break; }
        for (i = 0; i < 256; i++) mpat[i] = 0;
        if (blockmove(a, lin_of(mpat), 256)) { bad = kb + 1024; break; }
        for (i = 0; i < 256; i++) if (mpat[i] != (u8)(i ^ (a >> 16) ^ 0xA5)) break;
        blockmove(lin_of(mbak), a, 256);               /* put the old contents back */
        if (i < 256) { bad = kb + 1024; break; }
        if ((kb & 0x3FF) == 0) {
            LINE(0, 3, 0x07, "%7uKB", 1024 + kb);
            /* pace it so the count is visible: about 2 s for the whole range */
            step_t += 36;
            {   u32 spin = 0;      /* give up pacing if the BIOS tick is not running */
                while (!tick_stuck && (u16)(peekw(0x46C) - t0) < step_t * 1024u / (ext ? ext : 1)) {
                    poll_f1();
                    if (++spin > 3000000u) { tick_stuck = 1; stage('T'); }
                }
            }
        }
    }
    mem_bad = bad;
    if (bad) LINE(0, 3, 0x0F, "Memory error near %uKB", bad);
    else LINE(0, 3, 0x07, "%7uKB OK", 1024 + ext);
}

/* IBM's POST beep (bank5 F000:1F98): PIT ch2 divisor 4B8h = 988 Hz, 18 x 1035 refresh toggles
 * (port 61h bit 4 flips every ~15 us), about 280 ms. */
static void refresh_wait(u32 n) {
    u8 last = inb(0x61) & 0x10;
    u32 spin = 0;                                /* bail out if the refresh bit never toggles */
    while (n) {
        u8 b = inb(0x61) & 0x10;
        if (b != last) { last = b; n--; spin = 0; }
        else if (++spin > 2000000u) { stage('R'); return; }
    }
}
static void post_beep(void) {
    u8 p61 = inb(0x61);
    cli();
    outb(0x43, 0xB6); outb(0x42, 0xB8); outb(0x42, 0x04);
    outb(0x61, p61 | 3);
    sti();
    refresh_wait(18u * 1035u);
    outb(0x61, p61 & ~3);
}
static void wait_ticks(u16 n, int any_key_breaks) {
    u16 t0 = peekw(0x46C);
    u32 spin = 0;
    while ((u16)(peekw(0x46C) - t0) < n) {
        if (++spin > 3000000u) { stage('W'); return; }
        if (any_key_breaks && key_waiting()) { getkey(); return; }
        poll_f1();
    }
}
/* POST-style sequence: memory count (F1 = setup), floppy seek, then the summary, then boot */
static int summary_wait_f1(void) {
    memory_count();                              /* F1 is accepted from here ... */
#ifdef FLOPPY
    stage('3');
    {   struct regs r = {0};                     /* seek drive A like a POST does (recalibrate) */
        r.eax = 0x0000; r.edx = 0x00; bios_int(0x13, &r);
    }
    stage('4');
    post_beep();                                 /* the normal ThinkPad POST beep, with the seek */
    stage('5');
    wait_ticks(36, 0);                           /* ... until about 2 s after the count */
    stage('6');
    build_log();
    stage('7');
    log_status = write_log();
    stage('8');
#else
    wait_ticks(9, 0);                            /* ROM: the BIOS already beeped and seeked; 0.5 s for F1 */
#endif
    if (f1_hit) return 1;
    summary_box();
    vrect(0, 0, 79, 4, ' ', 0x07);               /* the summary replaces the count */
    LINE(0, 0, 0x0F, "IBM ThinkPad %s  BIOS %s %s  Setup " TPSETUP_VER, (u32)M->name, (u32)bios_pn, (u32)bios_date);
#ifdef FLOPPY
    if (log_status == 0) vstr(2, 22, "Debug log written to LOG.TXT on the floppy.", 0x07);
    else LINE(2, 22, 0x0F, "LOG.TXT not written (error %02x: write-protected?)", (u32)(log_status & 0xFF));
#endif
    vrect(0, 24, 79, 24, ' ', 0x07);
    vput(0, 23, ' ', 0x07);                      /* cursor below the box: the OS writes from here */
    { struct regs r = {0}; r.eax = 0x0200; r.edx = 0x1700; bios_int(0x10, &r); }
    return 0;                                    /* boot now; the summary stays until the OS draws over it */
}
#else
/* ROM boot screen: IBM's POST has already counted and tested memory, so only the summary.
 * 5 s: F1 = setup, Enter = boot now, otherwise boot when the time runs out. Returns 1 for setup. */
static int rom_boot_screen(void) {
    u16 t0, shown = 0xFFFF, ticks = boot_delay() * 182 / 10;
    u32 spin = 0;
    vfill(0, 24, 0x07);
    LINE(0, 0, 0x0F, "IBM ThinkPad %s  BIOS %s %s  Setup " TPSETUP_VER, (u32)M->name, (u32)bios_pn, (u32)bios_date);
    summary_box();                               /* probes the disks: can take a while, count from after it */
    t0 = peekw(0x46C);
    for (;;) {
        u16 el = peekw(0x46C) - t0, left = el >= ticks ? 0 : ((ticks - el) * 10 + 181) / 182;   /* 18.2 ticks/s */
        if (left != shown) {
            shown = left;
            vrect(0, 24, 79, 24, ' ', 0x07);
            LINE(0, 24, 0x07, "Press <F1> for SETUP, <Enter> to boot now ... %u", (u32)left);
        }
        if (!left || ++spin > 120000000u) break;   /* also give up if the BIOS tick is not running */
        if (key_waiting()) {
            u16 k = getkey();
            if ((k >> 8) == 0x3B) return 1;
            if ((k & 0xFF) == 13) break;
        }
    }
    vrect(0, 24, 79, 24, ' ', 0x07);
    vput(0, 23, ' ', 0x07);                      /* cursor below the box: the OS writes from here */
    { struct regs r = {0}; r.eax = 0x0200; r.edx = 0x1700; bios_int(0x10, &r); }
    return 0;
}
#endif

void tp_main(void) {
    __asm__ volatile("sti");   /* the 750's setup launcher (F000:7E64) leaves IF=0: no BIOS tick, no countdown */
    set_text_mode();
    bios_id();
#ifdef FLOPPY
    cfg_load();
    load_settings();
    if (!summary_wait_f1()) tp_boot_hdd();
#elif defined(MINI)
    /* small ROM build (750 family): boot summary; F1 = menu without Advanced Setup; POST errors -> Easy-Setup */
    if (peekw(0x4F0) == ('T' | 'P' << 8) && peekw(0x4F2) == ('B' | 'S' << 8)) {
        pokew(0x4F0, 0); pokew(0x4F2, 0);
        if (!rom_boot_screen()) return;
        set_text_mode();
    } else {
        read_post_errors();
        if (nerr) launch_ibm();
    }
    main_menu();
    set_text_mode();
    return;
#else
    if (peekw(0x4F0) == ('T' | 'P' << 8) && peekw(0x4F2) == ('B' | 'S' << 8)) {
        pokew(0x4F0, 0); pokew(0x4F2, 0);
        load_settings();
        if (!rom_boot_screen()) return;          /* boot screen done: back to POST, which boots */
        set_text_mode();
    } else {
        read_post_errors();
        if (nerr && HAVE_IBM) launch_ibm();  /* POST errors: straight to IBM's Easy-Setup, which shows them */
#ifdef CHAIN_ROM
        /* 760: CMOS 7Ah bits 3-4 = IBM's "Easy-Setup must apply a configuration change" (set by PS2 after resource
           changes; POST F000:45C3-45D3 sends these boots to Easy-Setup, which applies them, beeps and restarts) */
        if (cmos_read(0x7A) & 0x18) launch_ibm();
#endif
        load_settings();
    }
#endif
    read_post_errors();
    if (nerr) {
        page_errors();
        if (has_err(161) || has_err(163)) { header("DATE AND TIME"); edit_datetime(0); edit_datetime(1); }
    }
    main_menu();
    set_text_mode();
}
