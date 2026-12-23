; PS2AUTO.COM - unattended PS2.EXE settings mapper (from TPSHELL.COM) (SPDX-License-Identifier: GPL-2.0-only)
; CONFIG.SYS: DEVICE=A:\TPRAM.SYS / SHELL=A:\PS2AUTO.COM
; Runs every line of A:\PS2AUTO.TXT as a PS2 command line (PS2.EXE + PS2.MSG copied to the TPRAM disk first).
; Script lines: "#..." ignored, ";..." section header (logged), anything else = PS2 arguments.
; Log A:\PS2LOG.TXT: full CMOS (00-7F, and 80-FF through ports 72h/73h) + SMAPI dump at start, then after each
; command only what changed (CMOS bytes, SMAPI registers). The original CMOS is saved once to A:\CMOSORIG.BIN.
; Resume: A:\PS2AUTO.POS = script offset of the command being run + state (1 running, 2 finished). A command
; that hangs past the watchdog (150 s) reboots the machine; after the reboot the run carries on with the next line
; and the log says which one never finished. ESC (held during a command) stops after it.
; At the end: CMOS 10h-7Fh (and any changed byte of 80-FFh) written back from CMOSORIG.BIN, final dump, then the
; interactive TPSHELL prompt (PS2 arguments, CMOS, REBOOT). Delete A:\PS2AUTO.POS to run the script again.
; Keys Y/Enter are stuffed into the BIOS buffer before each PS2 run (prompts, "More"), flushed after.
; nasm -f bin -o PS2AUTO.COM ps2auto.asm
        cpu 386
        org 100h
SCRIPT_MAX equ 36000
WD_TICKS   equ 2730                     ; 150 s
NSM        equ 27
BSS_CLEAR  equ 900 + 2 * (256 + NSM * 24) + 256 + 12000

start:
        mov sp, stack_top
        cld
        mov di, bss_start               ; DOS does not clear memory past the file
        mov cx, BSS_CLEAR
        xor al, al
        rep stosb
        mov bx, 1000h                   ; keep the whole 64 KB segment (code + bss + stack)
        mov ah, 4Ah
        int 21h
        push cs
        pop es
        mov dx, int24
        mov ax, 2524h                   ; floppy errors fail instead of waiting on Abort/Retry
        int 21h
        mov dx, banner
        call puts
        call load_script
        jc interactive
        call read_pos
        cmp word [state], 2
        jne .notdone
        mov dx, s_already
        call puts
        jmp interactive
.notdone:
        cmp byte [havepos], 0
        jne .resume
        call smi_init
        call read_all                   ; fresh run: save original CMOS
        call save_orig
        mov dx, hdr_auto
        call log_str
        jmp .go
.resume:
        mov dx, hdr_resume
        call log_str
        cmp word [state], 1
        jne .go
        mov si, [pos]
        call get_line
        mov dx, s_hung
        call log_str
        mov dx, s_hung
        call puts
        call log_line
        call put_line
        mov ax, [nextpos]
        mov [pos], ax
        mov word [state], 0
        call write_pos
.go:    xor si, si                      ; total command count
        mov bx, 0FFFFh
        call count_cmds
        mov [total], ax
        call smi_init
        call read_all
        call full_dump
        mov byte [ramtried], 1
        call setup_ram

auto_loop:
        mov si, [pos]
        cmp si, [slen]
        jae finish
        call get_line
        mov cl, [inbuf+1]
        or cl, cl
        jz .next
        mov al, [inbuf+2]
        cmp al, '#'
        je .next
        cmp al, ';'
        jne .cmd
        mov dx, s_sect
        call log_str
        call log_line
        call put_line
        jmp .next
.cmd:   mov ax, [pos]
        mov [pos], ax
        mov word [state], 1
        call write_pos
        xor si, si                      ; progress: [n/total]
        mov bx, [pos]
        call count_cmds
        inc ax
        push ax
        mov si, [pos]                   ; count_cmds walked over inbuf: fetch this line again
        call get_line
        pop ax
        mov di, iobuf
        mov byte [di], '['
        inc di
        call dec_ax
        mov byte [di], '/'
        inc di
        mov ax, [total]
        call dec_ax
        mov ax, ' ]'
        xchg al, ah
        stosw
        mov byte [di], '$'
        mov dx, iobuf
        call puts
        call put_line
        call run_line
        call read_all
        call diff_dump
        cmp byte [abort], 0
        je .next
        mov ax, [nextpos]
        mov [pos], ax
        mov word [state], 0
        call write_pos
        mov dx, s_abort
        call log_str
        mov dx, s_abort
        call puts
        jmp interactive
.next:  mov ax, [nextpos]
        mov [pos], ax
        jmp auto_loop

finish:
        call restore_cmos
        mov dx, s_restored
        call log_str
        call read_all
        call full_dump
        call verify_orig
        mov word [state], 2
        call write_pos
        mov dx, s_done
        call puts
        mov ax, 0E07h
        int 10h

; ---------------- interactive TPSHELL prompt
interactive:
        mov dx, s_inter
        call puts
main:
        mov dx, prompt
        call puts
        mov byte [inbuf], 120
        mov dx, inbuf
        mov ah, 0Ah
        int 21h
        mov dx, crlf
        call puts
        mov cl, [inbuf+1]
        xor ch, ch
        jcxz main
        mov si, inbuf+2
        mov di, ucbuf
.uc:    lodsb
        cmp al, 'a'
        jb .k
        cmp al, 'z'
        ja .k
        sub al, 20h
.k:     stosb
        loop .uc
        mov byte [di], 0
        mov si, ucbuf
        mov di, s_cmos
        call streq
        je .cmos
        mov si, ucbuf
        mov di, s_reboot
        call streq
        je do_reboot
        mov si, ucbuf
        mov di, s_restore
        call streq
        je .rest
        cmp byte [ramtried], 0
        jne .ram
        mov byte [ramtried], 1
        call smi_init
        call setup_ram
.ram:   call run_line
        call read_all
        call diff_dump
        jmp main
.rest:  call smi_init
        call read_all
        call cur_to_prev
        call restore_cmos
        mov dx, s_restored
        call log_str
        call read_all
        call diff_dump
        call verify_orig
        jmp main
.cmos:  call smi_init
        call read_all
        call full_dump
        mov dx, s_cmoslog
        call puts
        jmp main

do_reboot:
        mov al, 0FEh
        out 64h, al
        jmp $

; ---------------- run PS2 with the command line in inbuf (+1 length, +2 text); its stdout goes to the log
run_line:
        mov dl, [ps2path]
        sub dl, 'A'
        mov ah, 0Eh
        int 21h
        mov cl, [inbuf+1]
        xor ch, ch
        mov [tail], cl
        inc byte [tail]
        mov byte [tail+1], ' '
        mov si, inbuf+2
        mov di, tail+2
        rep movsb
        mov byte [di], 13
        mov dx, s_cmdmark
        call log_str
        call log_line
        call log_open
        jc .r
        mov [logh], bx
        mov [oldsz], ax
        mov [oldsz+2], dx
        mov bx, 1
        mov ah, 45h
        int 21h
        mov [savout], ax
        mov bx, [logh]
        mov cx, 1
        mov ah, 46h
        int 21h
        mov ax, envblk
        shr ax, 4
        mov bx, cs
        add ax, bx
        mov [pblock], ax
        mov word [pb_tail], tail
        mov [pb_tail+2], cs
        mov word [pb_fcb1], fcb
        mov [pb_fcb1+2], cs
        mov word [pb_fcb2], fcb
        mov [pb_fcb2+2], cs
        call stuff_keys
        mov ax, 3521h
        int 21h
        mov [old21], bx
        mov [old21+2], es
        mov ax, 3508h
        int 21h
        mov [old8], bx
        mov [old8+2], es
        push cs
        pop es
        mov dx, int21_ver
        mov ax, 2521h
        int 21h
        mov word [wdcount], 0
        mov dx, int8_wd
        mov ax, 2508h
        int 21h
        mov dx, ps2path
        mov bx, pblock
        mov ax, 4B00h
        int 21h
        sbb ax, ax
        mov [execcf], ax
        push ds
        lds dx, [cs:old8]
        mov ax, 2508h
        int 21h
        pop ds
        push ds
        lds dx, [cs:old21]
        mov ax, 2521h
        int 21h
        pop ds
        push cs
        pop es
        call flush_keys
        mov bx, [savout]
        mov cx, 1
        mov ah, 46h
        int 21h
        mov bx, [savout]
        mov ah, 3Eh
        int 21h
        mov bx, [logh]
        mov ah, 3Eh
        int 21h
        cmp word [execcf], 0
        je .ok
        mov dx, s_execfail
        call puts
        mov dx, s_execfail
        call log_str
.ok:    call show_new
.r:     ret

stuff_keys:
        mov bx, 7
.l:     mov cx, 1559h                   ; 'Y'
        mov ah, 05h
        int 16h
        mov cx, 1C0Dh                   ; Enter
        mov ah, 05h
        int 16h
        dec bx
        jnz .l
        ret

flush_keys:
.l:     mov ah, 01h
        int 16h
        jz .r
        mov ah, 00h
        int 16h
        cmp al, 27
        jne .l
        mov byte [abort], 1
        jmp .l
.r:     ret

int8_wd:
        inc word [cs:wdcount]
        cmp word [cs:wdcount], WD_TICKS
        jb .c
        mov al, 0FEh                    ; PS2 hung: reset; the POS file says which line
        out 64h, al
.c:     jmp far [cs:old8]

int24:  mov al, 3
        iret

int21_ver:
        cmp ah, 30h
        je .v
        jmp far [cs:old21]
.v:     mov ax, 0006h
        xor bx, bx
        xor cx, cx
        iret

; ---------------- script
load_script:
        mov dx, scrname
        mov ax, 3D00h
        int 21h
        jc .r
        mov bx, ax
        mov dx, script
        mov cx, SCRIPT_MAX
        mov ah, 3Fh
        int 21h
        pushf
        mov [slen], ax
        mov ah, 3Eh
        int 21h
        popf
.r:     ret

; SI = offset: line -> inbuf+1 (len), inbuf+2 (text); [nextpos]
get_line:
        mov di, inbuf+2
        xor cx, cx
.l:     cmp si, [slen]
        jae .e
        mov al, [script+si]
        cmp al, 13
        je .e
        cmp al, 10
        je .e
        cmp al, 1Ah
        je .eof
        inc si
        cmp cx, 120
        jae .l
        stosb
        inc cx
        jmp .l
.eof:   mov si, [slen]
.e:     cmp si, [slen]
        jae .s
        mov al, [script+si]
        cmp al, 13
        je .sk
        cmp al, 10
        jne .s
.sk:    inc si
        jmp .e
.s:     mov [inbuf+1], cl
        mov [nextpos], si
        ret

; count command lines from SI up to (not including) offset BX -> AX
count_cmds:
        xor ax, ax
.l:     cmp si, bx
        jae .r
        cmp si, [slen]
        jae .r
        push ax
        push bx
        call get_line
        pop bx
        pop ax
        mov si, [nextpos]
        mov cl, [inbuf+1]
        or cl, cl
        jz .l
        mov cl, [inbuf+2]
        cmp cl, '#'
        je .l
        cmp cl, ';'
        je .l
        inc ax
        jmp .l
.r:     ret

log_line:
        mov si, inbuf+2
        mov cl, [inbuf+1]
        xor ch, ch
        call log_mem
        mov dx, crlf
        jmp log_str

put_line:
        mov si, inbuf+2
        mov cl, [inbuf+1]
        xor ch, ch
        mov dx, si
        mov bx, 1
        mov ah, 40h
        int 21h
        mov dx, crlf
        jmp puts

read_pos:
        mov dx, posname
        mov ax, 3D00h
        int 21h
        jc .r
        mov bx, ax
        mov dx, pos
        mov cx, 4
        mov ah, 3Fh
        int 21h
        jc .c
        cmp ax, 4
        jne .c
        mov byte [havepos], 1
.c:     mov ah, 3Eh
        int 21h
.r:     ret

write_pos:
        mov dx, posname
        mov ax, 3D01h
        int 21h
        jnc .w
        mov dx, posname
        xor cx, cx
        mov ah, 3Ch
        int 21h
        jc .r
.w:     mov bx, ax
        mov dx, pos
        mov cx, 4
        mov ah, 40h
        int 21h
        mov ah, 3Eh
        int 21h
.r:     ret

; ---------------- CMOS + SMAPI state
; cur: 256 CMOS bytes (00-7F ports 70/71, 80-FF ports 72/73), then NSM * 24 bytes SMAPI (EAX EBX ECX EDX ESI EDI)
cmos_rd:                                ; AL = index 0-FF -> AL
        cli
        test al, 80h
        jnz .hi
        or al, 80h
        out 70h, al
        jmp short $+2
        in al, 71h
        jmp .d
.hi:    out 72h, al
        jmp short $+2
        in al, 73h
.d:     push ax
        mov al, 0Dh
        out 70h, al
        jmp short $+2
        in al, 71h
        pop ax
        sti
        ret

cmos_wr:                                ; BL = index, AL = value (BX kept: callers loop on it)
        push bx
        cli
        xchg al, bl
        test al, 80h
        jnz .hi
        or al, 80h
        out 70h, al
        jmp short $+2
        mov al, bl
        out 71h, al
        jmp .d
.hi:    out 72h, al
        jmp short $+2
        mov al, bl
        out 73h, al
.d:     mov al, 0Dh
        out 70h, al
        jmp short $+2
        in al, 71h
        sti
        pop bx
        ret

smi_init:
        mov al, 7Eh
        call cmos_rd
        mov bl, al
        mov al, 7Fh
        call cmos_rd
        mov bh, al
        mov [smiport], bx
        ret

read_all:
        xor bx, bx
.c:     mov al, bl
        call cmos_rd
        mov [cur+bx], al
        inc bx
        cmp bx, 256
        jb .c
        mov si, smfuncs
        mov di, cur+256
        mov bp, NSM
.f:     lodsw
        call smapi
        add di, 24
        dec bp
        jnz .f
        ret

; AX = function, DI = 24-byte slot
smapi:
        push si
        mov [smbx], ax
        mov cx, 20
        cmp word [smiport], 0
        je .none
        cmp word [smiport], 0FFFFh
        je .none
.t:     push cx
        mov eax, 5380h
        movzx ebx, word [smbx]
        xor ecx, ecx
        movzx edx, word [smiport]
        xor esi, esi
        push edi
        xor edi, edi
        out dx, al
        out 4Fh, al
        mov [smtmp], edi
        pop edi
        mov [di], eax
        mov [di+4], ebx
        mov [di+8], ecx
        mov [di+12], edx
        mov [di+16], esi
        mov eax, [smtmp]
        mov [di+20], eax
        pop cx
        cmp byte [di+1], 53h            ; busy: wait 2 ticks, retry (as PS2.EXE)
        jne .r
        push es
        push 40h
        pop es
        mov ax, [es:6Ch]
.w:     sti
        mov dx, [es:6Ch]
        sub dx, ax
        cmp dx, 2
        jb .w
        pop es
        loop .t
        jmp .r
.none:  push di
        mov cx, 12
        mov ax, 0FFFFh
        rep stosw
        pop di
.r:     pop si
        ret

save_orig:
        mov dx, origname
        xor cx, cx
        mov ah, 3Ch
        int 21h
        jc .r
        mov bx, ax
        mov dx, cur
        mov cx, 256
        mov ah, 40h
        int 21h
        mov ah, 3Eh
        int 21h
.r:     ret

restore_cmos:
        mov dx, origname
        mov ax, 3D00h
        int 21h
        jc .r
        mov bx, ax
        mov dx, orig
        mov cx, 256
        mov ah, 3Fh
        int 21h
        pushf
        push ax
        mov ah, 3Eh
        int 21h
        pop ax
        popf
        jc .r
        cmp ax, 256
        jne .r
        mov bx, 10h                     ; 10-7F: write back what differs
.l:     mov al, bl
        call cmos_rd
        cmp al, [orig+bx]
        je .n
        mov al, [orig+bx]
        call cmos_wr
.n:     inc bx
        cmp bx, 80h
        jb .l
.h:     mov al, bl                      ; 80-FF afterwards (no write at all if 72/73 only mirror 70/71)
        call cmos_rd
        cmp al, [orig+bx]
        je .hn
        mov al, [orig+bx]
        call cmos_wr
.hn:    inc bx
        cmp bx, 100h
        jb .h
.r:     ret

; after restore_cmos (orig loaded): compare 10-7F with orig, say so on screen and in the log
verify_orig:
        xor cx, cx
        mov bx, 10h
.l:     cmp bl, 32h                     ; century bytes: the RTC keeps them itself
        je .n
        cmp bl, 37h
        je .n
        mov al, [orig+bx]
        cmp al, [cur+bx]
        je .n
        inc cx
.n:     inc bx
        cmp bx, 80h
        jb .l
        mov dx, s_verok
        jcxz .p
        mov dx, s_verbad
.p:     push dx
        call puts
        pop dx
        jmp log_str

; full dump of cur, then prev = cur
full_dump:
        mov di, iobuf
        mov si, s_cmoshdr
        call cpystr
        xor bx, bx
.row:   test bl, 0Fh
        jnz .b
        mov al, bl
        call hex2
        mov al, ':'
        stosb
.b:     mov al, ' '
        stosb
        mov al, [cur+bx]
        call hex2
        inc bx
        test bl, 0Fh
        jnz .n
        mov ax, 0A0Dh
        stosw
.n:     cmp bx, 256
        jb .row
        call flush_io
        mov di, iobuf
        mov si, s_smhdr
        call cpystr
        mov si, smfuncs
        mov bx, cur+256
        mov bp, NSM
.f:     lodsw
        call hex4
        push si
        mov si, s_regnames
        xor dx, dx
.r:     mov al, ' '
        stosb
        movsw
        movsb
        mov al, '='
        stosb
        push bx
        add bx, dx
        mov eax, [bx]
        pop bx
        call hex8
        add dx, 4
        cmp dx, 24
        jb .r
        pop si
        mov ax, 0A0Dh
        stosw
        add bx, 24
        dec bp
        jnz .f
        call flush_io
        jmp cur_to_prev

; log only what changed since prev, then prev = cur
diff_dump:
        mov di, iobuf
        mov bx, 0Eh                     ; 00-0D = clock
.c:     mov al, [cur+bx]
        cmp al, [prev+bx]
        je .cn
        mov si, s_dcmos
        call cpystr
        mov al, bl
        call hex2
        mov al, ' '
        stosb
        mov al, [prev+bx]
        call hex2
        mov al, '>'
        stosb
        mov al, [cur+bx]
        call hex2
        mov al, ' '
        stosb
        mov si, bx                      ; changed bits
        mov al, [prev+si]
        xor al, [cur+si]
        call bin8
        mov ax, 0A0Dh
        stosw
.cn:    inc bx
        cmp bx, 256
        jb .c
        mov si, smfuncs
        mov bx, 256
        mov bp, NSM
.f:     lodsw
        mov [smbx], ax
        xor dx, dx
.r:     push bx
        add bx, dx
        mov eax, [cur+bx]
        cmp eax, [prev+bx]
        pop bx
        je .rn
        push si
        mov si, s_dsm
        call cpystr
        mov ax, [smbx]
        call hex4
        mov al, ' '
        stosb
        mov si, s_regnames
        push dx
        shr dx, 2                       ; register index * 3
        mov ax, dx
        add dx, dx
        add dx, ax
        add si, dx
        pop dx
        movsw
        movsb
        mov al, ' '
        stosb
        push bx
        add bx, dx
        mov eax, [prev+bx]
        call hex8
        mov al, '>'
        stosb
        mov eax, [cur+bx]
        call hex8
        pop bx
        mov ax, 0A0Dh
        stosw
        pop si
.rn:    add dx, 4
        cmp dx, 24
        jb .r
        add bx, 24
        dec bp
        jnz .f
        cmp di, iobuf
        jne .w
        mov si, s_nochg
        call cpystr
.w:     call flush_io
        jmp cur_to_prev

cur_to_prev:
        mov si, cur
        mov di, prev
        mov cx, (256 + NSM * 24) / 2
        rep movsw
        ret

; write iobuf..DI to the log
flush_io:
        mov cx, di
        sub cx, iobuf
        mov si, iobuf
        jmp log_mem

cpystr: lodsb                           ; '$'-terminated SI -> DI
        cmp al, '$'
        je .r
        stosb
        jmp cpystr
.r:     ret

hex8:   push eax
        shr eax, 16
        call hex4
        pop eax
hex4:   push ax
        mov al, ah
        call hex2
        pop ax
hex2:   push ax
        shr al, 4
        call .d
        pop ax
        and al, 0Fh
.d:     add al, '0'
        cmp al, '9'
        jbe .s
        add al, 7
.s:     stosb
        ret

bin8:   mov cx, 8
.l:     shl al, 1
        mov ah, '0'
        adc ah, 0
        xchg al, ah
        stosb
        xchg al, ah
        loop .l
        ret

dec_ax: xor cx, cx                      ; AX -> decimal at DI
        mov bx, 10
.d:     xor dx, dx
        div bx
        push dx
        inc cx
        or ax, ax
        jnz .d
.p:     pop ax
        add al, '0'
        stosb
        loop .p
        ret

; ---------------- RAM disk (as TPSHELL)
setup_ram:
        mov byte [drv], 'C'
.try:   mov al, [drv]
        mov [spec], al
        mov dx, 80h
        mov ah, 1Ah
        int 21h
        mov dx, spec
        mov cx, 08h
        mov ah, 4Eh
        int 21h
        jc .next
        mov si, 80h + 1Eh
        mov di, s_label
        mov cx, 8
        repe cmpsb
        je .found
.next:  inc byte [drv]
        cmp byte [drv], 'J'
        jbe .try
        mov dx, s_noram
        call puts
        ret
.found: mov ah, 48h
        mov bx, 800h
        int 21h
        jc .fail
        mov [bufseg], ax
        mov si, n_exe
        call copy1
        jc .free
        mov si, n_msg
        call copy1
        jc .free
        mov al, [drv]
        mov [ps2path], al
        mov dl, al
        sub dl, 'A'
        mov ah, 0Eh
        int 21h
        mov al, [drv]
        mov [s_ramok+18], al
        mov dx, s_ramok
        call puts
.free:  mov es, [bufseg]
        mov ah, 49h
        int 21h
        push cs
        pop es
        ret
.fail:  mov dx, s_noram
        call puts
        ret

copy1:  mov di, srcn+3
        call strcpy
        mov di, dstn+3
        call strcpy
        mov al, [drv]
        mov [dstn], al
        mov dx, s_copy
        call puts
        mov dx, srcn
        mov ax, 3D00h
        int 21h
        jc .r
        mov [hs], ax
        mov dx, dstn
        xor cx, cx
        mov ah, 3Ch
        int 21h
        jc .cls
        mov [hd], ax
.lp:    push ds
        mov bx, [hs]
        mov cx, 8000h
        xor dx, dx
        mov ds, [cs:bufseg]
        mov ah, 3Fh
        int 21h
        pop ds
        jc .both
        or ax, ax
        jz .both
        mov cx, ax
        push ds
        mov bx, [hd]
        xor dx, dx
        mov ds, [cs:bufseg]
        mov ah, 40h
        int 21h
        pop ds
        jc .both
        mov dl, '.'
        mov ah, 2
        int 21h
        jmp .lp
.both:  pushf
        mov bx, [hd]
        mov ah, 3Eh
        int 21h
        popf
.cls:   pushf
        mov bx, [hs]
        mov ah, 3Eh
        int 21h
        mov dx, crlf
        call puts
        popf
.r:     ret

strcpy: push si
.l:     lodsb
        stosb
        or al, al
        jnz .l
        pop si
        ret

; ---------------- log
show_new:
        mov dx, logname
        mov ax, 3D00h
        int 21h
        jc .r
        mov bx, ax
        mov dx, [oldsz]
        mov cx, [oldsz+2]
        mov ax, 4200h
        int 21h
.rd:    mov dx, iobuf
        mov cx, 512
        mov ah, 3Fh
        int 21h
        jc .c
        or ax, ax
        jz .c
        mov cx, ax
        push bx
        mov bx, 2
        mov ah, 40h
        int 21h
        pop bx
        jmp .rd
.c:     mov ah, 3Eh
        int 21h
.r:     ret

log_open:
        mov dx, logname
        mov ax, 3D02h
        int 21h
        jnc .have
        mov dx, logname
        xor cx, cx
        mov ah, 3Ch
        int 21h
        jc .r
.have:  mov bx, ax
        xor cx, cx
        xor dx, dx
        mov ax, 4202h
        int 21h
        clc
.r:     ret

log_str:
        mov si, dx
        xor cx, cx
.l:     cmp byte [si], '$'
        je .w
        inc si
        inc cx
        jmp .l
.w:     mov si, dx
log_mem:
        jcxz .r
        push cx
        push si
        call log_open
        pop dx
        pop cx
        jc .r
        mov ah, 40h
        int 21h
        mov ah, 3Eh
        int 21h
.r:     ret

streq:
.l:     mov al, [si]
        mov ah, [di]
        cmp ah, '$'
        jne .c
        xor ah, ah
.c:     cmp al, ah
        jne .r
        or al, al
        jz .r
        inc si
        inc di
        jmp .l
.r:     ret

puts:   mov ah, 09h
        int 21h
        ret

; ---------------- data
banner  db 13,10,'PS2AUTO - unattended PS2 settings mapper. Log: A:\PS2LOG.TXT. Hold ESC to stop.',13,10,'$'
s_already db 'Script already finished (delete A:\PS2AUTO.POS to run it again).',13,10,'$'
s_inter db 13,10,'Interactive: PS2 arguments, CMOS, RESTORE (CMOS from A:\CMOSORIG.BIN) or REBOOT.',13,10,'$'
s_done  db 13,10,'*** ALL DONE. Type REBOOT, then bring A:\PS2LOG.TXT back. ***',13,10,'$'
s_abort db '*** stopped with ESC (reboot to carry on from the next line) ***',13,10,'$'
s_hung  db '!! never finished (hang or reboot), skipped: $'
s_sect  db 13,10,'$'
hdr_auto db 13,10,'==== PS2AUTO started ====',13,10,'$'
hdr_resume db 13,10,'==== PS2AUTO resumed after reboot ====',13,10,'$'
s_restored db 13,10,'==== CMOS 10-FF written back from A:\CMOSORIG.BIN ====',13,10,'$'
s_cmoslog db '(dumped to the log)',13,10,'$'
prompt  db 'PS2 $'
crlf    db 13,10,'$'
s_cmdmark db '> ps2 $'
s_cmoshdr db 'CMOS 00-FF:',13,10,'$'
s_smhdr db 'SMAPI:',13,10,'$'
s_regnames db 'EAXEBXECXEDXESIEDI'
s_dcmos db '  cmos $'
s_dsm   db '  smapi $'
s_nochg db '  (no change)',13,10,'$'
s_execfail db 'Could not start PS2.EXE',13,10,'$'
s_cmos  db 'CMOS$'
s_reboot db 'REBOOT$'
s_restore db 'RESTORE$'
s_verok db 'CMOS 10-7F now matches A:\CMOSORIG.BIN.',13,10,'$'
s_verbad db '!! CMOS 10-7F still differs from A:\CMOSORIG.BIN (see log).',13,10,'$'
smfuncs dw 0000h,1000h,1002h,1008h,100Ch,1200h,1202h,1302h,1602h,1900h,2002h,2200h,3000h,3100h
        dw 3200h,3206h,3300h,3400h,3402h,3500h,4000h,4102h,4400h,4600h,4800h,4900h,4A00h
scrname db 'A:\PS2AUTO.TXT',0
posname db 'A:\PS2AUTO.POS',0
origname db 'A:\CMOSORIG.BIN',0
logname db 'A:\PS2LOG.TXT',0
ps2path db 'A:\PS2.EXE',0
spec    db 'C:\*.*',0
drv     db 'C'
srcn    db 'A:\', 0
        times 13 db 0
dstn    db 'C:\', 0
        times 13 db 0
n_exe   db 'PS2.EXE',0
n_msg   db 'PS2.MSG',0
s_label db 'TPRAMDIS'
s_copy  db 'Copying to RAM disk $'
s_ramok db 'PS2 now runs from X: (RAM disk).',13,10,'$'
s_noram db 'No RAM disk found: PS2 runs from the floppy.',13,10,'$'
ramtried db 0
havepos db 0
abort   db 0
pos     dw 0
state   dw 0
        align 16
envblk  db 'PATH=A:\',0,'COMSPEC=A:\PS2AUTO.COM',0,0
        times 16 db 0
fcb     times 16 db 0

        section .bss
alignb 4
bss_start:
old21   resd 1
old8    resd 1
wdcount resw 1
smiport resw 1
smbx    resw 1
smtmp   resd 1
slen    resw 1
nextpos resw 1
total   resw 1
bufseg  resw 1
hs      resw 1
hd      resw 1
pblock  resw 1
pb_tail resw 2
pb_fcb1 resw 2
pb_fcb2 resw 2
logh    resw 1
savout  resw 1
oldsz   resw 2
execcf  resw 1
inbuf   resb 124
ucbuf   resb 124
tail    resb 130
cur     resb 256 + NSM * 24
prev    resb 256 + NSM * 24
orig    resb 256
iobuf   resb 12000
script  resb SCRIPT_MAX
        resb 1024
stack_top:
mem_end:
