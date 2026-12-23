/* SPDX-License-Identifier: GPL-2.0-only
 * Entry for the ROM build: the BIOS unpacks blob A to 1000:0000 and far-jumps here
 * (bank5 F000:7A0F), with a far return address on the caller's stack, like IBM's Easy-Setup.
 * Layout: [code+data, < 48K] [payload: IBM Easy-Setup lh5 stream, see mkblob.py]
 * We move the payload to 5000:0000 first, then run with CS=DS=ES=SS=1000, SP=FFF0.
 */
	.code16gcc
	.section .text.entry,"ax"
	.globl _start
_start:
	cli
	movw	%sp, %cs:caller_sp
	movw	%ss, %cs:caller_ss
	/* POST passes parameters to Setup in registers (Easy-Setup stores BX at 1000:01A1):
	   keep them all for chaining to IBM's Easy-Setup */
	movl	%eax, %cs:in_eax
	movl	%ebx, %cs:in_ebx
	movl	%ecx, %cs:in_ecx
	movl	%edx, %cs:in_edx
	movl	%esi, %cs:in_esi
	movl	%edi, %cs:in_edi
	movl	%ebp, %cs:in_ebp
	movw	%ds, %cs:in_ds
	movw	%es, %cs:in_es
	cld
	/* copy payload (lh5 stream) from 1000:payload_off to 5000:0000, length payload_len (<= 0x20000) */
	movw	%cs, %ax
	movw	%ax, %ds
	movl	payload_len, %ecx
	movw	$_end_image, %si
	movw	$0x5000, %ax
	movw	%ax, %es
	xorw	%di, %di
	/* the payload may cross 64K: copy byte by byte, renormalizing source/dest segments */
1:	jecxz	2f
	movb	%ds:(%si), %al
	movb	%al, %es:(%di)
	incw	%si
	jnz	3f
	movw	%ds, %ax
	addw	$0x1000, %ax
	movw	%ax, %ds
3:	incw	%di
	jnz	4f
	movw	%es, %ax
	addw	$0x1000, %ax
	movw	%ax, %es
4:	decl	%ecx
	jmp	1b
2:	movw	%cs, %ax
	movw	%ax, %ds
	movw	%ax, %es
	movw	%ax, %ss
	movl	$0xFFF0, %esp
	sti
	calll	tp_main
	/* return to the BIOS like Easy-Setup: restore caller stack, AX=0, RETF */
	.globl	tp_return_to_bios
tp_return_to_bios:
	cli
	movw	%cs:caller_ss, %ss
	movw	%cs:caller_sp, %sp
	sti
	xorw	%ax, %ax
	lretw			/* 16-bit far return like IBM's RETF (CBh); plain lret is lretl under .code16gcc */

/* chain to IBM's Easy-Setup: decoded image is already at 1000:0000 (we run from 7000 then) */
	.globl	tp_chain_ibm
tp_chain_ibm:
	cli
	movw	%cs:caller_ss, %ss
	movw	%cs:caller_sp, %sp
	movl	%cs:in_eax, %eax
	movl	%cs:in_ebx, %ebx
	movl	%cs:in_ecx, %ecx
	movl	%cs:in_edx, %edx
	movl	%cs:in_esi, %esi
	movl	%cs:in_edi, %edi
	movl	%cs:in_ebp, %ebp
	movw	%cs:in_es, %es
	movw	%cs:in_ds, %ds
	sti
#ifdef CHAIN_ROM
	ljmp	$0xF000, $CHAIN_ROM	/* 760: IBM's own Easy-Setup launcher unpacks blob A to 1000:0000 and jumps there */
#else
	ljmp	$0x1000, $0x0000
#endif

/* jump into the copy of this program at 7000:xxxx and call tp_ibm_stage2 there */
	.globl	tp_goto_7000
tp_goto_7000:
	cli
	movw	$0x7000, %ax
	movw	%ax, %ds
	movw	%ax, %es
	movw	%ax, %ss
	movl	$0xFFF0, %esp
	sti
	ljmp	$0x7000, $stage2_tramp
stage2_tramp:
	calll	tp_ibm_stage2
	jmp	.

	.section .data
	.globl caller_sp, caller_ss, payload_len, payload_unp, in_ebx, in_edi, in_es
caller_sp:	.word 0
caller_ss:	.word 0
	.balign 4
payload_len:	.long 0		/* patched by mkblob.py */
payload_unp:	.long 0
	.globl payload_pn
payload_pn:	.ascii "91G1533\0"	/* part number of the machine whose Easy-Setup is the payload (mkblob.py) */
in_eax:	.long 0
in_ebx:	.long 0
in_ecx:	.long 0
in_edx:	.long 0
in_esi:	.long 0
in_edi:	.long 0
in_ebp:	.long 0
in_ds:	.word 0
in_es:	.word 0

/* floppy build: boot the first hard disk (read its MBR to 0:7C00 and jump, DL=80h) */
	.text
/* tp_boot_hdd: hand over to the BIOS bootstrap (INT 19h). IBM's handler (F000:E6F2 -> INT 15h C501h)
 * follows the Easy-Setup "Start up" sequence, so the boot order is exactly what IBM's setup says.
 * (If the tpsetup floppy is still in A: and A: comes first, tpsetup simply starts again.) */
	.globl	tp_boot_hdd
tp_boot_hdd:
	cli
	xorw	%ax, %ax
	movw	%ax, %ds
	movw	%ax, %es
	movw	%ax, %ss
	movw	$0x7C00, %sp
	sti
	int	$0x19
0:	int	$0x18
	jmp	0b
