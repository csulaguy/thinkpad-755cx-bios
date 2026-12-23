; SPDX-License-Identifier: GPL-2.0-only
; Boot floppy for tpsetup (FAT12 disk): load TPSETUP.BIN (contiguous, LBA patched by the builder) to 1000:0000,
; reading whole tracks into a bounce buffer at 0800:0000 (no 64K DMA crossing), then far-call 1000:0000
; with BX=0 (no POST errors). tpsetup's floppy build never returns.
[org 0x7c00]
[bits 16]
start:  jmp short main
        nop
        ; BPB area (bytes 3..61) is filled in from mformat by the builder
        times 0x3E-($-$$) db 0
; offset 3Eh: patched by mkfloppy.py
nsect   dw 0                    ; sectors of TPSETUP.BIN to load
plba    dw 0                    ; its first LBA
loglba  dw 0                    ; LOG.TXT first LBA   (read by tpsetup from 0:7C00+42h)
lognsec dw 0                    ; LOG.TXT sectors      (0:7C00+44h)
drive   db 0                    ;                      (0:7C00+46h)
cfglba  dw 0                    ; TPSETUP.CFG LBA      (0:7C00+47h)
dumplba dw 0                    ; OLDBIOS.BIN LBA, 1024 sectors (0:7C00+49h)
doslba  dw 0                    ; DOSBOOT.BIN LBA: IBM DOS boot sector to chain to, 0 = none (0:7C00+4Bh)
main:   cli
        xor ax,ax
        mov ds,ax
        mov ss,ax
        mov sp,0x7c00
        sti
        mov [drive],dl
        mov si,msg1
        call puts
        mov ax,[plba]
        mov [lba],ax
        mov word [dseg],0x1000
.next:  mov ax,[nsect]
        or ax,ax
        jz .done
        ; CHS of current lba
        mov ax,[lba]
        xor dx,dx
        mov bx,18
        div bx                  ; ax = track index (cyl*2+head), dx = sector-1
        mov [sec0],dl
        mov cx,18
        sub cx,dx               ; sectors left in this track
        cmp cx,[nsect]
        jbe .n1
        mov cx,[nsect]
.n1:    mov [cnt],cx
        xor dx,dx
        mov bx,2
        div bx                  ; ax = cyl, dx = head
        mov ch,al
        mov dh,dl
        mov cl,[sec0]
        inc cl
        mov dl,[drive]
        mov bx,0x0800
        mov es,bx
        xor bx,bx
        mov di,3                ; retries
.rd:    mov al,[cnt]
        mov ah,2
        push cx
        push dx
        int 0x13
        pop dx
        pop cx
        jnc .ok
        dec di
        jz err
        xor ax,ax
        int 0x13
        jmp .rd
.ok:    ; copy cnt*512 bytes 0800:0000 -> dseg:0000
        push ds
        mov ax,0x0800
        mov ds,ax
        mov es,[cs:dseg]
        xor si,si
        xor di,di
        mov cx,[cs:cnt]
        shl cx,8                ; words
        cld
        rep movsw
        pop ds
        mov ax,[cnt]
        add [lba],ax
        sub [nsect],ax
        shl ax,5                ; paragraphs
        add [dseg],ax
        mov al,'.'
        mov ah,0x0e
        int 0x10
        jmp .next
.done:  xor bx,bx
        xor di,di
        push cs
        pop es
        call 0x1000:0x0000
        jmp $
err:    mov si,msge
        call puts
        jmp $
puts:   lodsb
        or al,al
        jz .d
        mov ah,0x0e
        int 0x10
        jmp puts
.d:     ret
sec0  db 0
cnt   dw 0
lba   dw 0
dseg  dw 0
msg1 db 'Loading tpsetup',0
msge db 13,10,'Disk read error',0
times 510-($-$$) db 0
dw 0xaa55
