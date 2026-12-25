; SPDX-License-Identifier: GPL-2.0-only
; smpop_c000 - SMM-resident Fn+F2 battery popup for the ThinkPad 755CX (BIOS 91G2006).
; Lives in the 0xCC padding at the tail of the WD90C24 VGA BIOS (bank4) = C000:7862.
; FAR-called from the patched Fn+F2 handler at module1:261C (... call far C000:7862 ; ret).
; Runs inside the SMI, real mode. CS=C000 (read-only ROM shadow), SS=D000 (SMM stack, writable):
; all working storage is stack-frame locals; read-only data (font/tables) is in CS (DS=CS).
;
; RENDERING: WD90C24 hardware cursor in colour mode 1 (two-colour with inversion), control 0x0A20.
; Per datasheet table 18-5, the 2-bit pattern (hi=AND mask, lo=XOR mask) gives: 10=transparent,
; 11=INVERTED (background XORed). We draw the whole badge as inverted pixels, so it is visible on
; ANY OS and ANY palette (DOS, text, BIOS, X) - no palette-index colours, which X reprograms.
; Pattern storage (18.6.2): byte0 = AND plane, byte1 = XOR plane, per 8 px. We set AND=1 everywhere
; (so pixels are either transparent 10 or inverted 11) and put the shape in the XOR plane.
;
; Battery level: scan the SMM battery table D000:0D948 (16 slots x6, present bit 0x80, level word
; at +4) and take the MAX present level - the main pack - rather than the min, which catches an
; empty/bridge slot. (The exact fuel-gauge % comes from APM 530Ah; matching that in SMM is TODO.)
        cpu 486
        org 7862h
IDX     equ 23C0h
DAT     equ 23C2h
SMSEG   equ 0D000h
PCTBYTE equ 2639h               ; spare byte in the Fn+F2 handler slot where it stashes the %
CTL     equ 0A00h               ; cursor control: enable, 2-bit 64x64, colour mode 0 (monochrome)
; ---- compact battery geometry ----
BXL     equ 10
BXR     equ 45
BXT     equ 20
BXB     equ 43
NUBT    equ 28
NUBB    equ 36
%ifdef EXACT701
IXL     equ 8                   ; gauge-window interior (number centring)
IXR     equ 45
NMT     equ 39                  ; number rows 39..46, centred in the 701 gauge window
NMB     equ 47
%else
IXL     equ 11                  ; interior left (number centring)
IXR     equ 44                  ; interior right
NMT     equ 27                  ; number rows 27..34
NMB     equ 35
%endif

; ---- stack-frame locals (bp-relative; SS=D000) ----
L_BUF   equ -1024               ; 1024-byte pattern buffer
L_WBUF  equ -1026
L_PITCH equ -1027
L_CRTC  equ -1029
L_KIND  equ -1031
L_POPX  equ -1035               ; dword
L_BPCT  equ -1036
L_SSI   equ -1037
L_SGI   equ -1038
L_SREG  equ -1049               ; 11 bytes
L_DIG   equ -1053               ; 4 bytes
L_PEN   equ -1054               ; current draw state 0..3 (AND<<1|XOR)
L_COLOR equ -1055               ; 1 = colour (Mode 3) path, 0 = mono (Mode 0)
L_PRA   equ -1056               ; saved WD segment reg PR0A (GC idx 09)
L_PRB   equ -1057               ; saved WD segment reg PR0B (GC idx 0A)
FRAME   equ 1058

smpop:
        pushad
        push ds
        push es
        push fs
        push cs
        pop ds
        cld
%ifdef TOGGLE
        call cur_on             ; ZF=1 if the overlay cursor is currently OFF
        jnz .dohide
%endif
        push bp
        mov bp,sp
        sub sp,FRAME
        lea ax,[bp+L_BUF]
        mov [bp+L_WBUF],ax
        ; ---- battery %: the handler (CS=D000) called the BIOS APM routine 323A and
        ;      stashed the result (remaining*100/full, or 0xFF=unknown) at D000:PCTBYTE ----
        mov ax,SMSEG
        mov fs,ax
        mov al,[fs:PCTBYTE]
        cmp al,100
        jbe .st
        mov al,100              ; 0xFF/unknown -> clamp
.st:    mov [bp+L_BPCT],al
        ; ---- snapshot SEQ/GC/CRTC regs that swap() restores ----
        mov dx,3C4h
        in al,dx
        mov [bp+L_SSI],al
        mov dx,3CEh
        in al,dx
        mov [bp+L_SGI],al
        mov dx,3CCh
        in al,dx
        and al,1
        shl al,5
        add al,0B4h
        mov ah,3
        mov [bp+L_CRTC],ax
        mov dx,ax
        in al,dx
        mov ah,al
        mov al,13h
        out dx,al
        inc dx
        in al,dx
        mov [bp+L_PITCH],al
        dec dx
        mov al,ah
        out dx,al
        mov si,regtab
        lea di,[bp+L_SREG]
        mov cx,NREG
.sv:    call regidx
        in al,dx
        mov [ss:di],al
        inc di
        loop .sv
        ; ---- which kind of screen ----
        mov si,k_text
        lea bx,[bp+L_SREG]
        test byte [ss:bx+R_GC6],1
        jz .kind
        mov si,k_planar
        test byte [ss:bx+R_SEQ4],8
        jz .kind
        mov si,k_13
        cmp byte [bp+L_PITCH],28h
        jbe .kind
        mov si,k_640
        cmp byte [bp+L_PITCH],50h
        jbe .kind
        mov si,k_big
.kind:  mov [bp+L_KIND],si
        mov eax,[si+K_X]
        mov [bp+L_POPX],eax
        cmp si,k_text
        jne .n40
        mov dx,3C4h
        mov al,1
        out dx,al
        inc dx
        in al,dx
        test al,8
        jz .n40
        shr word [bp+L_POPX],1
.n40:   ; ---- always the 701 colour look; L_COLOR = 'deep' flag (1 = 256-colour) ----
        mov si,[bp+L_KIND]
        xor al,al
        cmp si,k_13
        jb .dset
        mov al,1                ; k_13/k_640/k_big = 256-colour
.dset:  mov [bp+L_COLOR],al
%ifdef EXACT701
        ; ---- exact 701 bitmap shell + proportional green gauge + black number ----
        call unrle              ; decompress the 701 battery into the buffer
        call gauge              ; recolour body: green up to %, grey beyond
        mov byte [bp+L_PEN],0   ; number -> secondary (black)
        call drawnum
%else
        ; ---- build the badge: white outline + green fill bar + black number ----
        call clrbuf
        mov byte [bp+L_PEN],0   ; outline -> secondary (white)
        call drawbat
        mov byte [bp+L_PEN],1   ; fill bar -> primary (green)
        call drawbar
        mov byte [bp+L_PEN],3   ; number -> auxiliary (black)
        call drawnum
%endif
        call swap
        ; ---- program the cursor ----
        mov si,[bp+L_KIND]
        mov ax,[si+K_ADDR]
        and ax,0FFFh
        or ax,1000h
        call cwr
        mov eax,[si+K_ADDR]
        shr eax,12
        or ax,2000h
        call cwr
        mov ax,5000h            ; origin 0,0
        call cwr
        mov ax,[bp+L_POPX]
        or ax,6000h
        call cwr
        mov ax,[bp+L_POPX+2]
        or ax,7000h
        call cwr
%ifdef EXACT701
        ; authentic 701 greyscale: GREY fill (charge), WHITE frame, BLACK number.
        mov ax,3007h            ; reg30 primary  = grey idx 07  (charged fill; stable both depths)
        call cwr
        mov ax,4000h            ; reg40 secondary = black idx 00 (number)
        call cwr
        mov ax,80FFh            ; reg80 auxiliary = white idx FF (256-colour static white): frame + empty
        cmp byte [bp+L_COLOR],0
        jne .ca
        mov ax,800Fh            ; 16-colour: white idx 0F
.ca:    call cwr
%else
        mov ax,3002h            ; reg30 primary = green idx 2 (256-colour: static dark-green)
        cmp byte [bp+L_COLOR],0
        jne .cg
        mov ax,300Ah            ; 16-colour: bright green idx 0A
.cg:    call cwr
        mov ax,40FFh            ; reg40 secondary = white idx FF (256-colour static white)
        cmp byte [bp+L_COLOR],0
        jne .cw
        mov ax,400Fh            ; 16-colour: white idx 0F
.cw:    call cwr
        mov ax,8000h            ; reg80 auxiliary = black idx 0 (number)
        call cwr
%endif
        mov ax,0A60h            ; control: Mode 3 (three-colour), written last
        call cwr
        ; ---- restore SEQ/GC index selects ----
        mov dx,3C4h
        mov al,[bp+L_SSI]
        out dx,al
        mov dx,3CEh
        mov al,[bp+L_SGI]
        out dx,al
        mov sp,bp
        pop bp
%ifdef TOGGLE
        jmp .out
.dohide:
        xor ax,ax
        call cwr
.out:
%endif
        pop fs
        pop es
        pop ds
        popad
        retf

%ifndef EXACT701
; ---- clear pattern: AND plane = 0xFF (every pixel transparent 10), XOR plane = 0 ----
clrbuf: push es
        push di
        push ss
        pop es
        mov di,[bp+L_WBUF]
        mov ax,00FFh            ; little-endian -> byte0(AND)=FF, byte1(XOR)=00
        mov cx,512
        rep stosw
        pop di
        pop es
        ret

; ---- battery outline + terminal nub (inverted) ----
drawbat:
        mov dx,BXT
        call .hln
        mov dx,BXB
        call .hln
        mov bx,BXL
        call .vln
        mov bx,BXR
        call .vln
        mov dx,NUBT
.nr:    mov bx,46
.nc:    call pix
        inc bx
        cmp bx,49
        jb .nc
        inc dx
        cmp dx,NUBB
        jb .nr
        ret
.hln:   mov bx,BXL
.h:     call pix
        inc bx
        cmp bx,BXR+1
        jb .h
        ret
.vln:   mov dx,BXT
.v:     call pix
        inc dx
        cmp dx,BXB+1
        jb .v
        ret

%endif
; ---- percentage number (inverted), 8x8 font, centred, rows NMT..NMB-1 ----
drawnum: movzx ax,byte [bp+L_BPCT]
        push ss
        pop es
        lea di,[bp+L_DIG]
        mov bl,100
        div bl
        or al,al
        jz .t1
        stosb
.t1:    mov al,ah
        xor ah,ah
        mov bl,10
        div bl
        lea cx,[bp+L_DIG]
        cmp di,cx
        jne .t2
        or al,al
        jz .u
.t2:    stosb
.u:     mov [es:di],ah
        inc di
        mov cx,di
        lea ax,[bp+L_DIG]
        sub cx,ax
        mov ax,cx
        shl ax,3
        mov bx,IXR-IXL
        sub bx,ax
        shr bx,1
        add bx,IXL
        lea si,[bp+L_DIG]
.c:     push cx
        movzx ax,byte [ss:si]
        shl ax,3
        add ax,font
        push si
        mov si,ax
        mov dx,NMT
.l:     mov al,[si]
        push bx
        mov cx,8
.b:     shl al,1
        jnc .nb
        call pix
.nb:    inc bx
        loop .b
        pop bx
        inc si
        inc dx
        cmp dx,NMB
        jb .l
        pop si
        inc si
        add bx,8
        pop cx
        loop .c
        ret

%ifndef EXACT701
; ---- fill interior BLACK (state 00): cols IXL..IXR-1, rows BXT+1..BXB-1 ----
fillint: mov dx,BXT+1
.r:     mov bx,IXL
.c:     call pix
        inc bx
        cmp bx,IXR
        jb .c
        inc dx
        cmp dx,BXB
        jb .r
        ret

; ---- green fill bar (state in L_PEN), proportional to %: cols IXL.., rows BXT+1..BXB-1 ----
drawbar: movzx ax,byte [bp+L_BPCT]
        mov cl,IXR-IXL
        mul cl
        mov cl,100
        div cl                  ; al = filled width
        or al,al
        jz .d
        movzx cx,al
        mov dx,BXT+1
.row:   mov bx,IXL
        push cx
.px:    call pix
        inc bx
        dec cx
        jnz .px
        pop cx
        inc dx
        cmp dx,BXB
        jb .row
.d:     ret
%endif

%ifdef EXACT701
; ---- decompress the word-RLE 701 bitmap (count,lo,hi triples) into the buffer ----
unrle:  push es
        push ss
        pop es
        mov di,[bp+L_WBUF]
        mov si,batrle
        mov dx,512              ; words to produce
.nr:    movzx cx,byte [cs:si]
        inc si
        mov ax,[cs:si]
        add si,2
        sub dx,cx
        rep stosw
        or dx,dx
        jnz .nr
        pop es
        ret

; ---- proportional gauge: recolour body primary(01)->aux(11) in the empty columns.
;      per AND byte:  AND |= XOR & empty_mask  (empty_mask = cols >= fill column).
gauge:  movzx ax,byte [bp+L_BPCT]
        mov cl,60
        mul cl
        mov cl,100
        div cl                  ; al = filled width (0..60)
        add al,2                ; bl = first empty column (body spans cols 2..61)
        mov bl,al
        mov di,[bp+L_WBUF]
        mov si,64               ; rows
.grow:  xor bh,bh               ; byte-column 0..7
.gbc:   mov al,bh
        shl al,3                ; al = colbase = bytecol*8
        mov cl,bl
        sub cl,al               ; cl = firstempty - colbase
        mov dl,0FFh             ; default mask: whole byte empty
        cmp cl,0
        jle .have
        cmp cl,8
        jge .zero
        mov al,0FFh
        shr al,cl               ; mask = 0xFF >> (firstempty-colbase)
        mov dl,al
        jmp .have
.zero:  xor dl,dl               ; whole byte filled -> no recolour
.have:  mov al,[ss:di+1]        ; XOR byte
        and al,dl               ; & empty_mask
        or [ss:di],al           ; AND |= (turns 01->11 in empty region)
        add di,2
        inc bh
        cmp bh,8
        jb .gbc
        dec si
        jnz .grow
        ret
%endif

; ---- set one pixel (BX=x, DX=y) to state L_PEN (0..3). AND byte even, XOR byte +1.
; AND bit = (pen>>1), XOR bit = (pen&1). pen 0=00 1=01 2=10(transparent) 3=11.
pix:    pusha
        push es
        mov cx,bx
        and cl,7
        mov al,80h
        shr al,cl               ; al = set mask
        mov ah,al
        not ah                  ; ah = clear mask
        shr bx,3
        add bx,bx               ; (x/8)*2 -> AND byte
        shl dx,4
        add bx,dx               ; + row*16
        add bx,[bp+L_WBUF]
        push ss
        pop es
        mov dl,[bp+L_PEN]
        test dl,2
        jz .ac
        or [es:bx],al           ; AND bit = 1
        jmp .xr
.ac:    and [es:bx],ah          ; AND bit = 0
.xr:    inc bx                  ; -> XOR byte
        test dl,1
        jz .xc
        or [es:bx],al           ; XOR bit = 1
        jmp .fin
.xc:    and [es:bx],ah          ; XOR bit = 0
.fin:   pop es
        popa
        ret

cwr:    push dx
        push ax
        mov dx,IDX
        mov ax,1002h
        out dx,ax
        pop ax
        mov dx,DAT
        out dx,ax
        pop dx
        ret

; exchange buffer with the chip's cursor memory; restores VGA regs from the snapshot
swap:   push es
        mov dx,3CEh
        mov ax,050Fh
        out dx,ax
        mov bx,[bp+L_KIND]
        push word 0A000h
        pop es
        cmp byte [bx+K_PACKED],0
        jne .packed
        mov si,setplane
.o:     mov dx,[si]
        or dx,dx
        jz .od
        mov ax,[si+2]
        out dx,ax
        add si,4
        jmp .o
.od:    mov cl,0
.pl:    mov ah,cl
        mov al,4
        mov dx,3CEh
        out dx,ax
        mov ax,0102h
        shl ah,cl
        mov dx,3C4h
        out dx,ax
        mov di,[bx+K_OFF]
        movzx si,cl
        add si,[bp+L_WBUF]
        mov ch,0
.b:     mov al,[ss:si]
        mov ah,[es:di]
        mov [es:di],al
        mov [ss:si],ah
        add si,4
        add di,[bx+K_STEP]
        dec ch
        jnz .b
        inc cl
        cmp cl,4
        jb .pl
        ; text mode also stores a cursor-pattern fragment at 0x3C00 (non-visible); the proven
        ; DOS tool writes it too. Clear it to transparent so no stale font garbage bleeds in.
        cmp bx,k_text
        jne .done
        mov bl,0
.tc:    mov ax,0102h
        mov cl,bl
        shl ah,cl               ; SEQ map mask = 1<<plane
        mov dx,3C4h
        out dx,ax
        mov al,0FFh             ; AND planes (0,2) -> 0xFF (transparent)
        test bl,1
        jz .tv
        xor al,al               ; XOR planes (1,3) -> 0x00
.tv:    push word 0A000h
        pop es
        mov di,3C00h
        mov cx,256
        rep stosb
        inc bl
        cmp bl,4
        jb .tc
        jmp .done
.packed:
        ; WD dual-bank: reads use PR0A (GC idx 09), writes use PR0B (GC idx 0A).
        ; Save the OS's values, point BOTH at our bank, restore afterwards so the
        ; cursor's own address generator sees the pattern and the OS window is left intact.
        mov dx,3CEh
        mov al,9
        out dx,al
        inc dx
        in al,dx
        mov [bp+L_PRA],al       ; save PR0A
        dec dx
        mov al,0Ah
        out dx,al
        inc dx
        in al,dx
        mov [bp+L_PRB],al       ; save PR0B
        dec dx
        mov ah,[bx+K_BANK]
        mov al,9
        out dx,ax               ; PR0A = bank
        mov al,0Ah
        out dx,ax               ; PR0B = bank
        mov si,setpack
        mov cx,3
.p1:    mov dx,[si]
        mov ax,[si+2]
        out dx,ax
        add si,4
        loop .p1
        mov di,[bx+K_OFF]
        mov si,[bp+L_WBUF]
        mov cx,512
.p:     mov ax,[ss:si]
        mov dx,[es:di]
        mov [es:di],ax
        mov [ss:si],dx
        add si,2
        add di,2
        loop .p
        mov dx,3CEh             ; restore the OS's segment registers
        mov ah,[bp+L_PRA]
        mov al,9
        out dx,ax
        mov ah,[bp+L_PRB]
        mov al,0Ah
        out dx,ax
.done:  mov dx,3C4h             ; assert SEQ synchronous reset around the restore
        mov ax,0100h
        out dx,ax
        mov si,regtab
        lea di,[bp+L_SREG]
        mov cx,NREG
.rr:    call regidx
        mov al,[ss:di]
        out dx,al
        inc di
        loop .rr
        mov dx,3C4h             ; release SEQ reset
        mov ax,0300h
        out dx,ax
        pop es
        ret
regidx: mov dx,3C4h
        lodsb
        test al,80h
        jz .s
        mov dl,0CEh
        and al,7Fh
.s:     out dx,al
        inc dx
        ret

%ifdef TOGGLE
cur_on: push dx
        push ax
        mov dx,IDX
        mov ax,1002h
        out dx,ax
        mov dx,DAT
        in ax,dx
        test ax,0800h
        pop ax
        pop dx
        ret
%endif

regtab  db 2, 4, 80h, 81h, 83h, 84h, 85h, 86h, 88h, 89h, 8Fh
NREG    equ $-regtab
R_SEQ4  equ 1
R_GC6   equ 7
; SEQ synchronous reset (0100h) brackets the SEQ[4] memory-mode change (0604h),
; released by 0300h - without this the text-mode display glitches a full-width line.
setplane dw 3C4h,0100h, 3C4h,0604h, 3C4h,0300h, 3CEh,0005h, 3CEh,0506h, 3CEh,0001h, 3CEh,0003h, 3CEh,0FF08h, 0
setpack  dw 3C4h,0F02h, 3CEh,0003h, 3CEh,0FF08h

K_ADDR  equ 0
K_OFF   equ 4
K_STEP  equ 6
K_BANK  equ 8
K_PACKED equ 9
K_X     equ 10                  ; dword popup position (X word, Y word)
k_text  dd 3C00h
        dw 7800h, 2
        db 0, 0
        dw 580, 40
k_planar dd 0F000h
        dw 0F000h, 1
        db 0, 0
        dw 510, 56
k_13    dd 3F00h
        dw 0FC00h, 1
        db 0, 1
        dw 250, 28
k_640   dd 13C00h
        dw 0, 1
        db 4Fh, 1
        dw 510, 56
k_big   dd 3FC00h
        dw 0, 1
        db 0FFh, 1
        dw 660, 72

font:
 db 3Ch,66h,6Eh,76h,66h,66h,3Ch,00h
 db 18h,38h,18h,18h,18h,18h,7Eh,00h
 db 3Ch,66h,06h,0Ch,30h,60h,7Eh,00h
 db 3Ch,66h,06h,1Ch,06h,66h,3Ch,00h
 db 0Ch,1Ch,3Ch,6Ch,7Eh,0Ch,0Ch,00h
 db 7Eh,60h,7Ch,06h,06h,66h,3Ch,00h
 db 1Ch,30h,60h,7Ch,66h,66h,3Ch,00h
 db 7Eh,06h,0Ch,18h,30h,30h,30h,00h
 db 3Ch,66h,66h,3Ch,66h,66h,3Ch,00h
 db 3Ch,66h,66h,3Eh,06h,0Ch,38h,00h
%ifdef EXACT701
batrle: incbin "bat_wrle.bin"      ; word-RLE of the exact 701 battery (count,lo,hi)
%endif
smpop_end:
