/* SPDX-License-Identifier: GPL-2.0-only
 * Read-only BIOS flash access for the ThinkPad 760E/ED/EL (512 KB chip, Intel PCI chipset), floppy build only.
 * Same sequence as IBM's flash launcher (760 BIOS 03/30/99, bank5 636B..63CD):
 *   save port 98h, PAM registers 59h/5Eh/5Fh (PCI 0:0.0) and the PIIX's 4Eh (PCI 0:1.0); wbinvd;
 *   port 98h bits 4,2 = window (sel 3 -> flash 00000 .. sel 0 -> 60000);
 *   59h = 20h, 5Eh = 5Fh = 22h (E0000-FFFFF reads from ROM), 4Eh |= 40h (BIOS decode for E0000);
 *   wbinvd, flush by reading 0-5FFFFh; copy E000:0000-F000:FFFF; then everything back in reverse order.
 *   u32 flash_grab_760(u32 sel, u32 dst_lin): 0 = copied, 1 = not an Intel chipset at 0:0.0/0:1.0 (nothing done)
 * Interrupts stay off throughout. */
	.code16gcc
	.text

/* PCI config byte read: EBX = CF8 address (dword aligned), CL = register low 2 bits; returns AL */
pci_rd8:
	movl	%ebx, %eax
	movw	$0xCF8, %dx
	outl	%eax, %dx
	movw	$0xCFC, %dx
	movzbw	%cl, %ax
	addw	%ax, %dx
	inb	%dx, %al
	retl
/* PCI config byte write: EBX = address, CL = low bits, CH = value */
pci_wr8:
	movl	%ebx, %eax
	movw	$0xCF8, %dx
	outl	%eax, %dx
	movw	$0xCFC, %dx
	movzbw	%cl, %ax
	addw	%ax, %dx
	movb	%ch, %al
	outb	%al, %dx
	retl
/* read register AL of device 0 (AH = 0) or the PIIX (AH = 8) into AL */
cfg_rd:
	movzbl	%ah, %ebx
	shll	$8, %ebx
	movb	%al, %cl
	andb	$3, %cl
	andb	$0xFC, %al
	movb	%al, %bl
	orl	$0x80000000, %ebx
	jmp	pci_rd8
/* write CH to register AL of device AH */
cfg_wr:
	movzbl	%ah, %ebx
	shll	$8, %ebx
	movb	%al, %cl
	andb	$3, %cl
	andb	$0xFC, %al
	movb	%al, %bl
	orl	$0x80000000, %ebx
	jmp	pci_wr8

flush0_5:				/* IBM 64C6: read 0-5FFFFh to push the cache out */
	pushw	%ds
	xorw	%ax, %ax
1:	movw	%ax, %ds
	xorw	%si, %si
	movw	$0x4000, %cx
	cld
	rep lodsl
	movw	%ds, %ax
	addw	$0x1000, %ax
	cmpw	$0x6000, %ax
	jb	1b
	popw	%ds
	retl

	.globl	flash_grab_760
flash_grab_760:
	pushl	%ebp
	movl	%esp, %ebp
	pushl	$1			/* -4(%ebp): result */
	pushal
	pushw	%ds
	pushw	%es
	pushfl
	cli
	movw	$0xCF8, %dx
	inl	%dx, %eax
	pushl	%eax			/* CF8 as it was */
	/* Intel at 0:0.0 and 0:1.0, else touch nothing */
	movl	$0x80000000, %eax
	movw	$0xCF8, %dx
	outl	%eax, %dx
	movw	$0xCFC, %dx
	inw	%dx, %ax
	cmpw	$0x8086, %ax
	jne	9f
	movl	$0x80000800, %eax
	movw	$0xCF8, %dx
	outl	%eax, %dx
	movw	$0xCFC, %dx
	inw	%dx, %ax
	cmpw	$0x8086, %ax
	jne	9f
	movl	$0, -4(%ebp)
	inb	$0x98, %al
	pushw	%ax			/* saved 98h */
	movw	$0x0059, %ax
	calll	cfg_rd
	pushw	%ax			/* saved 59h */
	movw	$0x005E, %ax
	calll	cfg_rd
	pushw	%ax			/* saved 5Eh */
	movw	$0x005F, %ax
	calll	cfg_rd
	pushw	%ax			/* saved 5Fh */
	movw	$0x084E, %ax
	calll	cfg_rd
	pushw	%ax			/* saved PIIX 4Eh */
	wbinvd
	movb	8(%ebp), %ah		/* IBM 63DA: window bits */
	rorb	$1, %ah
	clc
	rclb	$2, %ah
	shlb	$2, %ah
	andb	$0x14, %ah
	inb	$0x98, %al
	andb	$0xEB, %al
	orb	%ah, %al
	outb	%al, $0x98
	outb	%al, $0x4F
	movb	$0x20, %ch		/* IBM 6491 */
	movw	$0x0059, %ax
	calll	cfg_wr
	movb	$0x22, %ch
	movw	$0x005E, %ax
	calll	cfg_wr
	movb	$0x22, %ch
	movw	$0x005F, %ax
	calll	cfg_wr
	movw	$0x084E, %ax
	calll	cfg_rd
	orb	$0x40, %al
	movb	%al, %ch
	movw	$0x084E, %ax
	calll	cfg_wr
	wbinvd
	calll	flush0_5
	movl	12(%ebp), %eax
	shrl	$4, %eax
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
	wbinvd				/* IBM 63B6..63C7: 4Eh, PAM, 98h back */
	popw	%ax
	movb	%al, %ch
	movw	$0x084E, %ax
	calll	cfg_wr
	popw	%ax
	movb	%al, %ch
	movw	$0x005F, %ax
	calll	cfg_wr
	popw	%ax
	movb	%al, %ch
	movw	$0x005E, %ax
	calll	cfg_wr
	popw	%ax
	movb	%al, %ch
	movw	$0x0059, %ax
	calll	cfg_wr
	popw	%ax
	outb	%al, $0x98
	outb	%al, $0x4F
	wbinvd
	calll	flush0_5
9:	popl	%eax
	movw	$0xCF8, %dx
	outl	%eax, %dx
	popfl
	popw	%es
	popw	%ds
	popal
	popl	%eax
	popl	%ebp
	retl
