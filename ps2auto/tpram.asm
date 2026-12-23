; TPRAM.SYS - 1.44 MB RAM disk in extended memory at 2 MB, through INT 15h AH=87h (SPDX-License-Identifier: GPL-2.0-only)
; CONFIG.SYS: DEVICE=A:\TPRAM.SYS     The drive gets volume label TPRAMDISK so TPSHELL can find it.
; nasm -f bin -o TPRAM.SYS tpram.asm
        org 0
        dd -1
        dw 0x0000                       ; block device
        dw strategy
        dw interrupt
        db 1                            ; one unit
        times 7 db 0

BASE_LO equ 0x0000                      ; disk image at linear 0x200000
BASE_HI equ 0x20
NSEC    equ 2880

reqptr  dd 0
bpb:    dw 512                          ; bytes/sector
        db 1                            ; sectors/cluster
        dw 1                            ; reserved
        db 2                            ; FATs
        dw 224                          ; root entries
        dw NSEC                         ; total sectors
        db 0F0h                         ; media
        dw 9                            ; sectors/FAT
        dw 18, 2                        ; spt, heads
        dd 0
bpbptr  dw bpb

; GDT for INT 15h AH=87h
gdt:    times 16 db 0
src_d:  dw 0FFFFh
src_lo: dw 0
src_hi: db 0
        db 93h
        db 0
src_top: db 0
dst_d:  dw 0FFFFh
dst_lo: dw 0
dst_hi: db 0
        db 93h
        db 0
dst_top: db 0
        times 16 db 0

strategy:
        mov [cs:reqptr], bx
        mov [cs:reqptr+2], es
        retf

interrupt:
        pushf
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        push bp
        push ds
        push es
        push cs
        pop ds
        les bx, [reqptr]
        mov al, [es:bx+2]
        mov word [es:bx+3], 0100h       ; done
        cmp al, 0
        je near cmd_init
        cmp al, 1
        je cmd_media
        cmp al, 2
        je cmd_bpb
        cmp al, 4
        je cmd_read
        cmp al, 8
        je cmd_write
        cmp al, 9
        je cmd_write
        jmp out
cmd_media:
        mov byte [es:bx+0Eh], 1         ; not changed
        jmp out
cmd_bpb:
        mov word [es:bx+12h], bpb
        mov [es:bx+14h], cs
        jmp out
cmd_read:
        xor bp, bp                      ; bp=0: disk -> memory
        jmp xfer
cmd_write:
        mov bp, 1
xfer:   mov cx, [es:bx+12h]             ; sector count
        mov ax, [es:bx+14h]             ; start sector
        mov di, [es:bx+0Eh]             ; buffer offset
        mov dx, [es:bx+10h]             ; buffer segment
        ; check range
        mov si, ax
        add si, cx
        cmp si, NSEC
        jbe .loop
        mov word [es:bx+3], 8108h       ; error: sector not found
        mov word [es:bx+12h], 0
        jmp out
.loop:  or cx, cx
        jnz .body
        jmp .done
.body:
        push cx
        cmp cx, 64
        jbe .n
        mov cx, 64                      ; 32 KB per move
.n:     push ax
        push cx
        push dx
        push di
        ; disk linear = BASE + sector*512
        mov si, ax
        mov ax, si
        mov dx, 512
        mul dx                          ; DX:AX = sector*512
        add dx, BASE_HI                 ; (BASE_LO = 0)
        mov [dsk_lo], ax
        mov [dsk_hi], dl
        ; memory linear = seg*16 + off
        pop di
        pop dx
        push dx
        push di
        mov ax, dx
        mov si, 16
        push dx
        mul si
        add ax, di
        adc dx, 0
        mov [mem_lo], ax
        mov [mem_hi], dl
        pop dx
        or bp, bp
        jnz .wr
        mov ax, [dsk_lo]
        mov [src_lo], ax
        mov al, [dsk_hi]
        mov [src_hi], al
        mov ax, [mem_lo]
        mov [dst_lo], ax
        mov al, [mem_hi]
        mov [dst_hi], al
        jmp .mv
.wr:    mov ax, [mem_lo]
        mov [src_lo], ax
        mov al, [mem_hi]
        mov [src_hi], al
        mov ax, [dsk_lo]
        mov [dst_lo], ax
        mov al, [dsk_hi]
        mov [dst_hi], al
.mv:    pop di
        pop dx
        pop cx
        push cx
        push dx
        push di
        shl cx, 8                       ; words = sectors*256
        call move
        pop di
        pop dx
        pop cx
        pop ax
        jc .err
        add ax, cx                      ; next sector
        mov si, cx
        shl si, 5                       ; paragraphs = sectors*32
        add dx, si                      ; advance buffer segment
        pop si                          ; remaining count
        sub si, cx
        mov cx, si
        jmp .loop
.err:   pop cx
        mov word [es:bx+3], 810Ch       ; general failure
.done:  jmp out

; INT 15h 87h: CX words from src to dst (GDT filled); CF on error
move:   push es
        push cs
        pop es
        mov si, gdt
        mov ah, 87h
        int 15h
        pop es
        ret

dsk_lo  dw 0
dsk_hi  db 0
mem_lo  dw 0
mem_hi  db 0

out:    pop es
        pop ds
        pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        popf
        retf

resident_end:
; ---------------------------------------------------------------- init (discarded)
cmd_init:
        mov ah, 88h                     ; need 3.5 MB of extended memory (image ends at 0x368000)
        int 15h
        cmp ax, 2464
        jae .mem
        mov dx, s_nomem
        mov ah, 9
        int 21h
        mov byte [es:bx+0Dh], 0
        mov word [es:bx+0Eh], 0
        mov [es:bx+10h], cs
        jmp out
.mem:   ; format: write boot sector, 2 FATs, root dir (sectors 0..32)
        push es
        push bx
        push cs
        pop es
        ; sector buffer = initbuf
        mov di, initbuf
        mov cx, 256
        xor ax, ax
        rep stosw
        mov di, initbuf
        mov byte [di], 0EBh
        mov byte [di+1], 3Ch
        mov byte [di+2], 90h
        mov si, oemname
        lea di, [initbuf+3]
        mov cx, 8
        rep movsb
        mov si, bpb
        lea di, [initbuf+0Bh]
        mov cx, 19
        rep movsb
        mov word [initbuf+510], 0AA55h
        xor ax, ax
        call wsec                       ; sector 0
        ; FAT sectors 1..18: first of each FAT starts F0 FF FF
        mov di, initbuf
        mov cx, 256
        xor ax, ax
        rep stosw
        mov ax, 2
.zf:    call wsec                       ; sectors 2..9, 11..32 zero
        inc ax
        cmp ax, 33
        jb .zf
        mov word [initbuf], 0FFF0h
        mov byte [initbuf+2], 0FFh
        mov ax, 1
        call wsec
        mov ax, 10
        call wsec
        ; root dir first sector: volume label
        mov di, initbuf
        mov cx, 256
        xor ax, ax
        rep stosw
        mov si, label
        mov di, initbuf
        mov cx, 11
        rep movsb
        mov byte [initbuf+11], 08h
        mov ax, 19
        call wsec
        pop bx
        pop es
        mov byte [es:bx+0Dh], 1
        mov word [es:bx+0Eh], resident_end
        mov [es:bx+10h], cs
        mov word [es:bx+12h], bpbptr
        mov [es:bx+14h], cs
        mov dx, s_ok
        mov ah, 9
        int 21h
        jmp out

; write initbuf to sector AX
wsec:   push ax
        push cx
        push dx
        push si
        mov dx, 512
        mul dx
        add dx, BASE_HI
        mov [dst_lo], ax
        mov [dst_hi], dl
        mov ax, cs
        mov dx, 16
        mul dx
        add ax, initbuf
        adc dx, 0
        mov [src_lo], ax
        mov [src_hi], dl
        mov cx, 256
        call move
        pop si
        pop dx
        pop cx
        pop ax
        ret

oemname db 'TPRAM   '
label   db 'TPRAMDISK  '
s_ok    db 'TPRAM: 1440 KB RAM disk in extended memory.',13,10,'$'
s_nomem db 'TPRAM: not enough extended memory, no RAM disk.',13,10,'$'
initbuf times 512 db 0
