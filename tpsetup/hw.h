/* SPDX-License-Identifier: GPL-2.0-only
 * Real-mode helpers for gcc -m16 (CS=DS=ES=SS, near pointers are offsets in our segment).
 */
#ifndef HW_H
#define HW_H
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

static inline void outb(u16 p, u8 v) { __asm__ volatile("outb %0,%1" :: "a"(v), "Nd"(p)); }
static inline u8 inb(u16 p) { u8 v; __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline void outl(u16 p, u32 v) { __asm__ volatile("outl %0,%1" :: "a"(v), "Nd"(p)); }
static inline u32 inl(u16 p) { u32 v; __asm__ volatile("inl %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline void outw(u16 p, u16 v) { __asm__ volatile("outw %0,%1" :: "a"(v), "Nd"(p)); }
static inline u16 inw(u16 p) { u16 v; __asm__ volatile("inw %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline void cli(void) { __asm__ volatile("cli"); }
static inline void sti(void) { __asm__ volatile("sti"); }

/* far memory through FS (linear address < 1 MB) */
static inline u8 peekb(u32 lin) {
    u8 v; u16 seg = lin >> 4, off = lin & 15;
    __asm__ volatile("movw %1,%%fs\n\tmovb %%fs:(%2),%0" : "=q"(v) : "r"(seg), "r"((u32)off) : "memory");
    return v;
}
static inline void pokeb(u32 lin, u8 v) {
    u16 seg = lin >> 4, off = lin & 15;
    __asm__ volatile("movw %0,%%fs\n\tmovb %1,%%fs:(%2)" :: "r"(seg), "q"(v), "r"((u32)off) : "memory");
}
static inline u16 peekw(u32 lin) { return peekb(lin) | (peekb(lin + 1) << 8); }
static inline void pokew(u32 lin, u16 v) { pokeb(lin, v); pokeb(lin + 1, v >> 8); }

/* CMOS (with IBM's habit of writing to port 4Fh as an I/O delay) */
static inline u8 cmos_read(u8 i) { u8 v; cli(); outb(0x70, i); v = inb(0x71); sti(); return v; }
static inline void cmos_write(u8 i, u8 v) { cli(); outb(0x70, i); outb(0x71, v); sti(); }

/* BIOS calls */
struct regs { u32 eax, ebx, ecx, edx, esi, edi; u32 flags; u32 es; };   /* es: loaded if nonzero, returned */
void bios_int(u8 n, struct regs *r);   /* in bios.S */

#endif
