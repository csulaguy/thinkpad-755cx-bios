/* SPDX-License-Identifier: GPL-2.0-only
 * void bios_int(u8 n, struct regs *r): load regs, INT n (self-patched), store regs + flags.
 * gcc -m16 uses the i386 cdecl ABI with 32-bit stack slots and a 32-bit return address (calll).
 */
	.code16gcc
	.text
	.globl bios_int
bios_int:
	pushl	%ebp
	movl	%esp, %ebp
	pushal
	pushw	%ds
	pushw	%es
	movb	8(%ebp), %al
	movb	%al, %cs:intno
	movl	12(%ebp), %ebx
	movw	28(%ebx), %ax		/* ES from the struct if nonzero */
	testw	%ax, %ax
	jz	0f
	movw	%ax, %es
0:	pushl	%ebx			/* keep struct pointer */
	movl	4(%ebx), %eax		/* ebx last */
	pushl	%eax
	movl	0(%ebx), %eax
	movl	8(%ebx), %ecx
	movl	12(%ebx), %edx
	movl	16(%ebx), %esi
	movl	20(%ebx), %edi
	popl	%ebx
	jmp	1f			/* flush prefetch after patching */
1:	.byte	0xCD
intno:	.byte	0x00
	pushfl
	pushl	%ebx
	movl	8(%esp), %ebx		/* struct pointer (below saved ebx, flags) */
	movw	%cs, %bx		/* DS may have been changed by the BIOS: restore */
	movw	%bx, %ds
	movl	8(%esp), %ebx
	movl	%eax, 0(%ebx)
	popl	%eax
	movl	%eax, 4(%ebx)
	movl	%ecx, 8(%ebx)
	movl	%edx, 12(%ebx)
	movl	%esi, 16(%ebx)
	movl	%edi, 20(%ebx)
	popl	%eax
	movl	%eax, 24(%ebx)
	movw	%es, %ax
	movzwl	%ax, %eax
	movl	%eax, 28(%ebx)
	addl	$4, %esp
	popw	%es
	popw	%ds
	popal
	popl	%ebp
	retl

/* int smapi_call(struct smreq *r): ThinkPad SMAPI (EAX=5380h, OUT to the SMI port in EDX).
 * struct: eax, ebx, ecx, edx, esi, edi, cf (u32). Returns AH (0 = ok); cf = carry flag after the call. */
	.globl smapi_call
smapi_call:
	pushl	%ebp
	movl	%esp, %ebp
	pushal
	pushw	%ds
	pushw	%es
	movl	8(%ebp), %ebx
	pushl	%ebx
	movl	4(%ebx), %eax
	pushl	%eax
	movl	0(%ebx), %eax
	movl	8(%ebx), %ecx
	movl	12(%ebx), %edx
	movl	16(%ebx), %esi
	movl	20(%ebx), %edi
	popl	%ebx
	outb	%al, %dx
	outb	%al, $0x4f
	pushfl				/* CF = error (the 750's SMAPI reports only that) */
	pushl	%ebx			/* SMI returns with all segment state intact */
	movl	8(%esp), %ebx		/* struct pointer */
	movl	%eax, 0(%ebx)
	popl	%eax
	movl	%eax, 4(%ebx)
	movl	%ecx, 8(%ebx)
	movl	%edx, 12(%ebx)
	movl	%esi, 16(%ebx)
	movl	%edi, 20(%ebx)
	popl	%eax
	andl	$1, %eax
	movl	%eax, 24(%ebx)
	addl	$4, %esp
	popw	%es
	popw	%ds
	popal
	movl	8(%ebp), %eax
	movzbl	1(%eax), %eax
	popl	%ebp
	retl

/* void flash_grab(u32 sel, u32 dst_lin, u32 ce_chipset): copy one 128 KB window of the BIOS flash to dst_lin
 * (16-byte aligned, below 1 MB). Read only. Same sequence as IBM's launcher (bank5 7A42..7B55):
 * port 98h bits 4,2 = window (sel 3 -> flash 00000 .. sel 0 -> 60000), chipset idx 20Fh |= C000h,
 * idx 200h &= E0FFh (ports 24h/26h), caches flushed; interrupts off while the BIOS is unmapped. */
	.globl	flash_grab
flash_grab:
	pushl	%ebp
	movl	%esp, %ebp
	pushal
	pushw	%ds
	pushw	%es
	pushfl
	cli
	inb	$0x98, %al
	movb	%al, %bl		/* BL = saved 98h */
	movw	$0x200, %ax
	outw	%ax, $0x24
	inw	$0x26, %ax
	pushw	%ax			/* saved 200h */
	movw	$0x20F, %ax
	cmpl	$0, 16(%ebp)		/* ce_chipset: only the 512 KB-chip BIOS (91G2006) touches 20Fh */
	je	1f
	outw	%ax, $0x24
	inw	$0x26, %ax
1:	pushw	%ax			/* saved 20Fh (dummy on other models) */
	wbinvd
	movb	8(%ebp), %ah
	rorb	$1, %ah
	clc
	rclb	$2, %ah
	shlb	$2, %ah
	andb	$0x14, %ah
	inb	$0x98, %al
	andb	$0xEB, %al
	orb	%ah, %al
	outb	%al, $0x98
	outb	%al, $0x4f
	cmpl	$0, 16(%ebp)
	je	2f
	movw	$0x20F, %ax
	outw	%ax, $0x24
	inw	$0x26, %ax
	orw	$0xC000, %ax
	movw	%ax, %cx
	movw	$0x20F, %ax
	outw	%ax, $0x24
	movw	%cx, %ax
	outw	%ax, $0x26
2:	movw	$0x200, %ax
	outw	%ax, $0x24
	inw	$0x26, %ax
	andw	$0xE0FF, %ax
	movw	%ax, %cx
	movw	$0x200, %ax
	outw	%ax, $0x24
	movw	%cx, %ax
	outw	%ax, $0x26
	wbinvd
	calll	flushl2
	cld
	movl	12(%ebp), %eax
	shrl	$4, %eax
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
	wbinvd
	popw	%cx			/* 20Fh */
	cmpl	$0, 16(%ebp)
	je	3f
	movw	$0x20F, %ax
	outw	%ax, $0x24
	movw	%cx, %ax
	outw	%ax, $0x26
3:	popw	%cx			/* 200h */
	movw	$0x200, %ax
	outw	%ax, $0x24
	movw	%cx, %ax
	outw	%ax, $0x26
	movb	%bl, %al
	outb	%al, $0x98
	outb	%al, $0x4f
	wbinvd
	calll	flushl2
	popfl
	popw	%es
	popw	%ds
	popal
	popl	%ebp
	retl
/* read 0000:0000-5FFF:FFFF so the external cache drops stale lines (IBM does the same) */
flushl2:
	pushw	%ds
	pushw	%ax
	pushl	%ecx
	pushw	%si
	pushl	%eax
	xorw	%ax, %ax
1:	movw	%ax, %ds
	xorw	%si, %si
	movw	$0x4000, %cx
	rep lodsl
	movw	%ds, %ax
	addw	$0x1000, %ax
	cmpw	$0x6000, %ax
	jb	1b
	popl	%eax
	popw	%si
	popl	%ecx
	popw	%ax
	popw	%ds
	retl
