; Fn+F2 battery-popup SMI handler hook for the 755CE/CD/CV/CX.
;
; This is the 29-byte stub that build_popup.py splices into blobB (the D000-segment
; SMM runtime) at offset 0x261C, overwriting the start of the stock Fn+F2 SMI service.
; It fetches the real battery percentage from the BIOS APM routine, stashes it where the
; popup code can read it, then far-calls the popup drawing routine that lives in the
; uncompressed WD90C24 VGA BIOS pad (bank4, shadowed at C000:7862).
;
; Assembled form (what handler.bin contains):
;   66 60              pushad
;   83 EC 10           sub   sp, 0x10            ; scratch APM result buffer
;   89 E0              mov   ax, sp
;   50                 push  ax                  ; &buffer
;   E8 13 0C           call  0x323A              ; APM battery-status routine (returns buf)
;   5B                 pop   bx                  ; bx -> buffer
;   8A 47 08           mov   al, [bx+8]          ; battery percent (0..100)
;   83 C4 10           add   sp, 0x10
;   A2 39 26           mov   [0x2639], al         ; PCTBYTE at D000:2639 - popup reads this
;   9A 62 78 00 C0     call  0xC000:0x7862        ; draw/toggle popup (bank4 pad, far)
;   66 61              popad
;   C3                 ret
;
; Bytes: 666083ec1089e050e8130c5b8a470883c410a239269a627800c06661c3
;
; NOTE: the APM routine address (0x323A) and PCTBYTE (0x2639) are specific to the
; 91G2006 11/07/96 blobB. They were found by tracing the stock SMI handler; do not
; reuse these offsets on other models without re-tracing.
