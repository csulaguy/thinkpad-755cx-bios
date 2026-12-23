/* SPDX-License-Identifier: GPL-2.0-only
 * Read-only BIOS flash access for the ThinkPad 750 family, floppy build only. Same 128 KB window as the
 * 755C (port 98h bit 2: 0 = flash 00000-1FFFF, 1 = flash 20000-3FFFF, seen at E000:0-F000:FFFF), but the
 * shadow RAM is switched off differently, so each model follows its own BIOS's sequence:
 *   u32 flash_grab_sl(u32 sel, u32 dst_lin)     750/750C/750P, 91G1719, 486SL: IBM bank1 7E8F..7EFB
 *   u32 flash_grab_750ce(u32 sel, u32 dst_lin)  750Ce, 91G1720: IBM bank1 88B7..899D
 * Both copy 128 KB to dst_lin (16-byte aligned, below 1 MB), put every register back the way it was,
 * and return 0, or 1 if the 486SL would not unlock (nothing copied). Interrupts stay off throughout.
 */
	.code16gcc
	.text

/* open the 82360SL configuration space (IBM 7FB6..8010); bounded where IBM loops forever */
sl_cfg_open:
	movb	$0xFF, %bh
1:	movw	$0xFC23, %dx
	inb	%dx, %al
	movw	$0xF023, %dx
	inb	%dx, %al
	movw	$0xC023, %dx
	inb	%dx, %al
	movw	$0x23, %dx
	inb	%dx, %al
	inw	$0x22, %ax
	testb	$1, %al
	jnz	2f
	inb	$0x23, %al
	testb	$0x80, %al
	jz	9f
	decb	%bh
	jz	9f
	jmp	1b
2:	movw	$0x22, %dx
	inw	%dx, %ax
	andw	$0xC07D, %ax
	orw	$0x100, %ax
	outw	%ax, %dx
	inb	$0x23, %al
	movb	%al, %bl
	calll	sl_unlock
	jc	9f
	testb	$0x80, %bl
	jz	9f
	decb	%bh
	jz	9f
	jmp	1b
9:	retl

/* wait for CPUPWRMODE (port 22h) bit 0, writing IBM's 8000h unlock while it is clear. CF = 1: gave up */
sl_unlock:
	movw	$0xFFFF, %si
1:	inw	$0x22, %ax
	testb	$1, %al
	jnz	2f
	movw	$0x8000, %ax
	outb	%al, $0x23
	xchgb	%al, %ah
	outb	%al, $0x22
	outw	%ax, $0x22
	decw	%si
	jnz	1b
	stc
	retl
2:	clc
	retl

/* open the memory-controller registers 308h-30Eh (IBM 7F00..7F1D), CF = 1: gave up */
sl_mc_open:
	calll	sl_unlock
	jc	1f
	movw	$0x22, %dx
	inw	%dx, %ax
	andw	$0xE160, %ax
	orw	$0x0A, %ax
	outw	%ax, %dx
	clc
1:	retl

/* close them again (IBM 7F26..7F2E) */
sl_mc_close:
	inw	$0x22, %ax
	andw	$0xE07D, %ax
	orw	$0x100, %ax
	outw	%ax, $0x22
	retl

/* port 98h bit 2 = AL bit 0 (IBM 7F75) */
win98:
	movb	%al, %ah
	shlb	$2, %ah
	andb	$4, %ah
	inb	$0x98, %al
	andb	$0xFB, %al
	orb	%ah, %al
	outb	%al, $0x98
	retl

/* copy E000:0000-F000:FFFF to the segment in AX */
copy128:
	cld
	movw	%ax, %es
	movw	$0xE000, %ax
	movw	%ax, %ds
	xorw	%si, %si
	xorw	%di, %di
	movw	$0x4000, %cx
	rep movsl
	movw	%es, %ax
	addw	$0x1000, %ax
	movw	%ax, %es
	movw	$0xF000, %ax
	movw	%ax, %ds
	xorw	%si, %si
	xorw	%di, %di
	movw	$0x4000, %cx
	rep movsl
	retl

	.globl	flash_grab_sl
flash_grab_sl:
	pushl	%ebp
	movl	%esp, %ebp
	pushl	$1			/* -4(%ebp): result */
	pushal
	pushw	%ds
	pushw	%es
	pushfl
	cli
	inb	$0x98, %al
	pushw	%ax			/* saved 98h */
	calll	sl_cfg_open		/* IBM 7FB3 with AL = 0: 82360SL index B6h bit 7 off, FAh = 1 */
	movb	$0xB6, %al
	outb	%al, $0x24
	inb	$0x25, %al
	pushw	%ax			/* saved B6h, put back as it was (IBM forces bit 7 on) */
	andb	$0x7F, %al
	movb	%al, %ah
	movb	$0xB6, %al
	outb	%al, $0x24
	movb	%ah, %al
	outb	%al, $0x25
	movb	$0xFA, %al
	outb	%al, $0x24
	movb	$1, %al
	outb	%al, $0x25
	calll	sl_mc_open		/* save 308h-30Eh, then 0 = ROM, not shadow RAM (IBM 7F00, 7F33) */
	jc	8f
	movw	$0x308, %dx
	inw	%dx, %ax
	pushw	%ax
	movw	$0x30A, %dx
	inw	%dx, %ax
	pushw	%ax
	movw	$0x30C, %dx
	inw	%dx, %ax
	pushw	%ax
	movw	$0x30E, %dx
	inw	%dx, %ax
	pushw	%ax
	xorw	%ax, %ax
	movw	$0x308, %dx
	movw	$4, %cx
1:	outw	%ax, %dx
	addw	$2, %dx
	loop	1b
	calll	sl_mc_close
	movl	8(%ebp), %eax
	calll	win98
	wbinvd
	movl	12(%ebp), %eax
	shrl	$4, %eax
	calll	copy128
	movl	$0, -4(%ebp)
	movb	$0, %al			/* IBM 7ED6: window back to 0 first */
	calll	win98
	calll	sl_mc_open
	popw	%ax
	movw	$0x30E, %dx
	outw	%ax, %dx
	popw	%ax
	movw	$0x30C, %dx
	outw	%ax, %dx
	popw	%ax
	movw	$0x30A, %dx
	outw	%ax, %dx
	popw	%ax
	movw	$0x308, %dx
	outw	%ax, %dx
	calll	sl_mc_close
	wbinvd
8:	calll	sl_cfg_open		/* IBM 7FB3 again: B6h back, FAh = 1 */
	popw	%cx
	movb	$0xB6, %al
	outb	%al, $0x24
	movb	%cl, %al
	outb	%al, $0x25
	movb	$0xFA, %al
	outb	%al, $0x24
	movb	$1, %al
	outb	%al, $0x25
	popw	%ax
	outb	%al, $0x98
	popfl
	popw	%es
	popw	%ds
	popal
	popl	%eax
	popl	%ebp
	retl

/* 750Ce: POS 102h bit 1 through port 2DF0h, with system-board setup (port 94h) open, as IBM does it */
ce_pos102:				/* AL = 0: clear bit 1, else set it */
	movb	%al, %bl
	movb	$0x7F, %al
	outb	%al, $0x94
	outb	%al, $0x4F
	movw	$0x2DF0, %dx
	movb	$0x54, %al
	outb	%al, %dx
	outb	%al, $0x4F
	movw	$0x102, %dx
	inb	%dx, %al
	andb	$0xFD, %al
	testb	%bl, %bl
	jz	1f
	orb	$2, %al
1:	outb	%al, %dx
	outb	%al, $0x4F
	movw	$0x2DF0, %dx
	movb	$0x74, %al
	outb	%al, %dx
	outb	%al, $0x4F
	movb	$0xFF, %al
	outb	%al, $0x94
	outb	%al, $0x4F
	retl

	.globl	flash_grab_750ce
flash_grab_750ce:
	pushl	%ebp
	movl	%esp, %ebp
	pushl	$0
	pushal
	pushw	%ds
	pushw	%es
	pushfl
	cli
	inb	$0x98, %al
	pushw	%ax			/* saved 98h */
	movw	$0x200, %ax		/* IBM 89A2/89B2: chipset index 200h, bits 8-12 off = ROM */
	outw	%ax, $0x24
	outb	%al, $0x4F
	inw	$0x26, %ax
	pushw	%ax			/* saved 200h */
	andw	$0xE0FF, %ax
	movw	%ax, %cx
	movw	$0x200, %ax
	outw	%ax, $0x24
	outb	%al, $0x4F
	movw	%cx, %ax
	outw	%ax, $0x26
	outb	%al, $0x4F
	movl	8(%ebp), %eax		/* IBM 89DE */
	calll	win98
	movb	$0x7F, %al		/* save POS 102h, then clear bit 1 (IBM 88CA..88F0) */
	outb	%al, $0x94
	outb	%al, $0x4F
	movw	$0x2DF0, %dx
	movb	$0x54, %al
	outb	%al, %dx
	outb	%al, $0x4F
	movw	$0x102, %dx
	inb	%dx, %al
	pushw	%ax			/* saved 102h */
	movw	$0x2DF0, %dx
	movb	$0x74, %al
	outb	%al, %dx
	outb	%al, $0x4F
	movb	$0xFF, %al
	outb	%al, $0x94
	outb	%al, $0x4F
	movb	$0, %al
	calll	ce_pos102
	wbinvd
	movl	12(%ebp), %eax
	shrl	$4, %eax
	calll	copy128
	popw	%ax			/* bit 1 of 102h as it was (IBM 8965..898B sets it) */
	andb	$2, %al
	calll	ce_pos102
	movb	$0, %al			/* IBM 898D: window 0 */
	calll	win98
	popw	%cx			/* 200h back (IBM 8993) */
	movw	$0x200, %ax
	outw	%ax, $0x24
	outb	%al, $0x4F
	movw	%cx, %ax
	outw	%ax, $0x26
	outb	%al, $0x4F
	wbinvd
	popw	%ax
	outb	%al, $0x98
	outb	%al, $0x4F
	popfl
	popw	%es
	popw	%ds
	popal
	popl	%eax
	popl	%ebp
	retl
