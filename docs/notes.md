# ThinkPad 7xx BIOS (from sytpe144.exe, IBM BIOS diskette, label HIJT14US)

Extracted with (local) (keys "\r\r\r\rY\r\r\r\r\rY\r\r\r\r") -> img/sytpe144.img,
then (local) -> files/.

Diskette: IBM DOS boot files + UPDTFLSH.EXE (Flash ROM Update Utility for ThinkPad V1.00/V2.06),
USERINT.EXE, UTILINFO.EXE, and one image $0017000.FL1 (524288 bytes, dated 1996-11-07).
UPDTFLSH also knows $000E000.FL1, $000F000.FL1, $0014000.FL1 (other machine IDs, not on this disk).
UPDTFLSH text mentions a mode that flashes with the diskette left in the drive across a power cycle.

## $0017000.FL1 layout (first pass)
| offset | what |
|---|---|
| 00000-17dd1 | compressed blob A: hdr 10 00 00 e0, total 0x17dd2, packed 0x17dca, unpacked 0x3f062 |
| 20000-2fd60 | compressed blob B: packed 0xfd59, unpacked 0x1fe20 |
| 40000-47fff | video option ROM (55AA, 32K, "IBM ... VERSION 1.00" 1994); 8-bit sum != 0 (0x75) |
| 50000-5ffff | 64K bank, "91G2006 (C) IBM 1981,1996", F000-style layout (COPR string at +E000) |
| 60000-6ffff | header "91G2006 ..." then nearly empty |
| 70000-751ff | HIBER Ver.1.00 hibernation option ROM (PM_HIBER.BIN) |
| 7e000-7ffff | F000:E000.. top: COPR 1981,1994; reset vector EA 5B E0 00 F0 (F000:E05B); date 11/07/96 |

## Checksums (likely scheme)
8-bit byte sum == 0 for each 64K bank 40000/50000/60000/70000, and for each 128K blob region 00000/20000.
Fix-up byte appears to be the last byte of each region (e.g. 1ffff=76, 3ffff=2f).
(The video ROM alone sums to 0x75: its own 55AA checksum is not used.)

## Free space (filler 0xCC or 0x00)
600fe-6fffe 65281 (whole bank 60000 after its header), 78000-7dfd3 24532, 4c2b5-4fffe 15690,
75108-77ffe 12023, 7e074-7ffef 8060 (top bank, near reset code - careful), 47862-47fff 1950.

## INT 15h dispatch at bank50000+8D15 (cmp ah,21/22/23/24/41/53(APM)/80+). No INT13 ext (41/42/48h) seen.

## IDE geometry translation bug (why 8 GB CF fails)
bank70000+4F99: per drive, IDENTIFY words 1/3/6 (cyl/heads/spt) ->
  while cyl > 1024 { cyl >>= 1; heads <<= 1 (8-bit shl dh,1); shift++ }
  stores shift@+80, lcyl@+81, lheads@+83, spt@+84. CHS->physical conversion at +4FD5 uses the shift.
16-head drive with > 8192 cyl (> ~4.2 GB) -> 16<<4 = 256 heads -> byte wraps to 0 -> broken/invisible.
CF cards always report 16 heads. 15-head laptop drives (e.g. 6.4 GB) give 240 heads and work.
bank50000+430C and +C45E: same shift computation (clamps cyl to 4000h), likely setup/CMOS info.
Fix: if heads would hit 256, use 255-head LBA-assisted translation (CHS->LBA, LBA-mode command),
max 1024x255x63 = 8.4 GB through plain INT 13h. Beyond that needs INT 13h extensions (XUB).

## Compression: CRACKED (2026-12-18)
Blobs are raw LHA -lh5- streams (no LZH archive header). Blob header is really:
  +00 dd far ptr E000:0010 -> +10 dd packed size, +14 dd unpacked size, +18 lh5 stream.
  (+04 dd = packed+8, +08 zero; not read by the BIOS launcher, kept consistent anyway.)
No CRC/size check in the launcher.
- blobA (0x00000): Easy-Setup. Selector 3; unpacked to 1000:0000 and jumped to (bank5+7A02, called from bank5+55B7).
- blobB (0x20000): "We Love ThinkPad !" / NAGASAWA; selector 2; unpacked to 2000:0000 and called (bank5+4DBA).
- Launcher bank5+7A14 copies its decompressor (bank5 7A42..81A9) to 6000:0000 and runs it from RAM; flash window
  selected via port 98h bits (sel ror/rcl -> mask 14h), cache wbinvd/invd around the switch; decoder = bank5+7B55.

Tools:
- tools/lh5.py  d/e: own lh5 decoder+encoder; verified vs 7z both directions; repack ~0.1% bigger than IBM's.
- tools/fl1.py  check/unpack/pack: unpack -> unpacked/{blobA,blobB,bank4..7}.bin; pack recompresses, rebuilds
  headers, fixes region checksums. Unmodified repack verified (banks identical, all sums 00).

## Ghidra
/opt/ghidra_12.2_PUBLIC, project ghidra/tp7xx (bank5,bank7 @ f000:0000; blobA @ 1000:0000; blobB @ 2000:0000),
x86:LE:16:Real Mode. ghidra/scripts/SeedAndDump.java seeds entries + dumps ghidra/out/<prog>.c/.lst.
Run one at a time (project lock).

## Easy-Setup runs in QEMU (2026-12-18)
emu/boot.asm: boot sector loads blobA to 1000:0000 and far-calls it. emu/abcount.py boots a blob and counts
real-hardware delay units per action via `log exec` traces. QEMU's port 61h bit 4 flips on every read, so
IBM's delay loops are instant there: measure in delay units, not wall time. Mouse via HMP mouse_move/mouse_button
(~2 px per unit, accelerated). Restart -> OK = beep + KBC reset (QEMU reboots into Setup again).
Setup = 4 modules in blobA: seg 1000 UI/main, 2000 diagnostics(?), 3000 HDD/SCSI test + idle poll (3000:6F11),
4000 PCMCIA/82365 + fonts.

## Delays in Setup (seg 1000)
C819 = delay AX x (50 x 64 refresh toggles) ~ 48 ms/unit on real HW (C827 inner). C804 = wait one BIOS tick.
C743 = key-click beep (3 tick waits). Icon animation loop CB29..CB40 (3 frames, delay 10 each: door, ambulance...).
Post-action pause 0892..089C (delay 10 if [190h]==1). Start-up icon sequence 2CB9..2DAA (delay 15 x4).
Other delay calls kept: 07FE (after error beep), 08E7 (input poll, 1 unit), 1A16 (date/time error), 1D62, D1DC,
D841, DFB4 (test screens).
tools/patch_fastsetup.py NOPs CB3D, 089C, 2D09, 2D38, 2D72, 2DAA. Stock: 27 units (~1.3 s) per icon opened;
patched: 0. Image: build/fast.FL1 (not flashed yet).

## UPDTFLSH.EXE (flasher) notes
Reads the image in 32K chunks. FUN 1000:28E2 recomputes a 64K bank's 8-bit checksum itself (writes -sum at
+FFFF). If flag [1AE1] is set it keeps a 0x23-byte record from the machine: reads 0x7FB6 bytes, skips 0x1A,
builds a record at buf+7FAF (checksum at +22h via 1000:2954), then 0x2F more bytes and fixes the bank sum.
Record is zero in IBM's file. If burning with an external programmer: dump the chip first and keep that record.
"File damaged" check not located yet.

## PS2.EXE settings -> SMAPI (decoded 2026-12-18 from PS2.EXE seg5 handlers, Ghidra project tp7xx/PS2.EXE)
Request struct in PS2: 717a EAX(AH=status) 717e EBX 7182 CL 7183 CH 718a ESI 718e EDI. Sets reuse the get reply.
Command table: seg23/seg21 entries (handler far ptr at name+0x188). Timer CH: F3=High, F4=Auto, 1=custom AC, 2=custom DC.
- 2200/2201 PMode: CL=AC, CH=battery (0 High, 1 Auto, 2 Custom)
- 3202/3203 suspend timer CL=min (CH sel) ; 4100/4101 LCD off SI=min ; 4200/4201 HDD SI=min ; 3204/3205 standby CL=min
- 3200/3201 TImer: CL bit6 = hibernate (set: CL&=~40, |10 suspend or |40 hib)
- 3100/3101 Cover: EDI&1010 ; HSWITCH: SI&4040 (set SI low &3F | 40 on / 80 off)
- 3300/3301 LBattery CL bit6 ; 3206/3207 S2H CL=min (30/60/90) ; 3000/3001 SAfe CL bit0 ; 3400/3401 RI CL bit3
- 3402/3403 resume alarm ; 3500 CH=0 hibernation state (AL 1 none, 2 ok, 3 check CH=2) ; 3501 HFILE
- 1000/1001 SCreen: CH&3 = 1 LCD 2 CRT 3 both (set CH=(CH&7C)|80|n)
- 1002/1003 expansion: CL bits 18 vertical, 78 H+V; set puts the NEW value in CH
- 100c/100d MODE3X CL ; 4102/4103 brightness CL bit0 (1 Normal) ; 1302/1303 FNSticky CL&3 ; 2002/2003 BEEP CL bits0-2, set new in CH
- 1502(CH=1)/1503(CH=2) parallel: CL bit0 enable, mode CL&F2: 00 uni 02 bi 12 EPP 32 ECP; SI hi=addr idx (0 3BC,1 378,2 278), SI lo=IRQ (7,7,5); EDI lo=DMA (0,1,3,FF)
- 4400/4401 serial, 4800 IR, 4600 PC card, 4900 DSP, 4a00 bay serial: SI bit0 (set CX=0)
- 4000/4001 CPU speed (CH 1/2): SI bits0-1 + EDI bit2 (not used yet, decode uncertain)
Easy-Setup greys Password/Startup when port 79h (with 7Ch bit3) has bits 1-7 set or port 92h bit3: POST security latch,
so those two only work when Easy-Setup runs inside POST (not from the floppy).
First real log: logs/755ce-cf4gb-2026-12-18.txt (755CX Pentium 75, CPUID 525, SiliconSystems 4GB CF).

## First real flash dump (2026-12-18, tpsetup menu "DUMP BIOS TO FLOPPY", 755CX P75)
dumps/755cx-p75-oldbios-2026-12-18.bin. All 6 region sums 00 (window switch via port 98h/idx 200h,20Fh works).
Identical to $0017000.FL1 except bank7 FFF5..FFFC date "03/17/95" (file: 11/07/96) and bank7 sum byte (76 vs 77).
=> bank7 (top 64K, reset vector) keeps the factory 03/17/95 date: UPDTFLSH apparently does not rewrite it
(boot block?). The date DOS sees at F000:FFF5 (11/07/96) comes from bank5 (runtime F000 = bank5 copy).
No per-machine 0x23-byte record present (no other differences).

## UPDTFLSH write path (first pass, 2026-12-18)
- Machine params set by far fn 1000:2ADC from stack: [12E]=INT15 BX, [130]=chipset type 1/2/3/else, [132],[134],[136],[138],[13A].
  type 1 = ports 22h/23h + 300h-30Eh; type 2 = idx 200h/207h/300h (ports 24h/26h); type 3 = idx 200h/201h/20Fh;
  else = BIOS INT 15h AH=23h AL=F0..FB services. 755CE BIOS INT15 AH=23h only knows AL=10h -> 755CE is NOT the
  INT15 path; its launcher uses idx 200h/20Fh like type 3 (to confirm: find the caller of 2ADC and the 755CE row).
- Port 98h: bit3 = programming voltage (35A1 sets 08|10 then waits 2E9Eh units = Vpp ramp; 369A clears 08/04/10).
  bits 2 and 4 = window select (same as the BIOS launcher).
- Chip algorithm = Intel 28F0x0 bulk-erase family (12 V Vpp), NOT boot-block:
  program byte (3306): GS:[E000:0]=40h, write byte, wait 0Ch, GS=C0h (verify), wait 7, read/compare, max 25 tries.
  erase (2FD0 mode1 / 305D mode2): first program every byte to 00 (3286), then GS=20h,20h, wait 2E9Eh,
  per byte GS... A0h erase-verify, wait 7, expect FFh, re-erase up to 3000 times. Mode 2 does two 128K windows.
  => erase wipes whole chip(s); no protected boot block. A failed flash = needs an external programmer.
- 2BB2 (only when flag [1AE1]) first READS the current 128K window into buffers (2C04) -> UPDTFLSH merges old
  contents back in. Probably why bank7 still shows 03/17/95 in the real dump. Exact merge range still to find.

## First flash candidate rejected (2026-12-18)
- A 755CE (DX4-100) booted the tpsetup floppy but froze at the memory-count screen once F1 was pressed (no beep).
  The same machine did not see a known-good battery, would not power off from the switch, and Caps Lock stopped
  answering after the hang: all of these point at a dead or wedged power/keyboard microcontroller, not our code
  (the same floppy runs on the CX P75 and in QEMU with -cpu 486 and -cpu pentium). The user is selling it as a parts machine.
- Rule taken from it: a flash candidate must pass IBM's own POST with a working power switch and battery gauge.
- Floppy build since then: stage marker at row 24 col 79 (1 base count, 2 ext count, 3 floppy recal, 4 beep, 5 wait,
  6 build log, 7 write log, 8 done; T = BIOS tick dead, R = refresh bit dead, W = wait timeout). Every POST wait loop
  times out. Image SHA-256 2c75d9e1...a3d4.
- Known cosmetic bug: the CPU MHz figure is garbage in QEMU (LOOP timing for the 486, TSC for the Pentium).
- Next flash work happens on another candidate. Meanwhile focus moves to the 755C (sytps143, (local)), which shares a diskette with the 355/360.
- tpsetup is now multi-model (machines[] by part number, model byte FC for the CE, F8 for 755C and 360). See (local) for the 755C/360 flash window.

## First flashable 755CE/CD/CV/CX tpsetup BIOS (2026-12-22, 12/12/99, NOT yet flashed)
- tools/fl755ce.py (from fl760.py). Hook sites (bank5 = runtime F000): boot 558A, F1 55B7 (call 7A02), after C0C5,
  Easy-Setup path 7A02, launcher 7A14. Stubs in CC padding F000:DEB4-DFF3 (checked: no operand or segment points
  there; the date copy \x02+date sits right before it at DEAB-DEB3).
- The CE launcher has no second-entry flag (always mov si,0 at 7A65): the stub copies 7A42-81AA to 6000:0000 like
  7A14 does, patches the copy's si to 8, and jumps in; returns via IBM's F000:7A40. ROM code untouched.
- tpsetup build romce = rom760 options with CHAIN_ROM=0x7A02 (tpsetup/build.sh, ROMCE=1).
- Date: bank5 FFF5, bank5 DEAC, bank4 00C5. bank7 left byte-identical (UPDTFLSH keeps part of bank7: the 755CX dump
  had the factory 03/17/95 there).
- emu/ce_launch_test.py: IBM's launcher + lh5 decoder in Unicorn: second entry -> tpsetup, 7A02 -> fast Easy-Setup,
  both byte-identical, window restored.
- CE flasher no-battery patch (tools/patch_nobattery.py group 755CE): battery dispatcher 3FAA returns 0, AC check stays.
- Disks: (local) (modded FL1 + no-battery flasher), (local) (stock FL1 11/07/96 +
  no-battery flasher; stock is "downlevel" after 12/12/99, flasher warns and continues on Y).

## PS2AUTO: unattended PS2.EXE mapping floppy (2026-12-22)
- ps2auto/: ps2auto.asm (TPSHELL + script mode), mkscript.py -> PS2AUTO.TXT (524 commands: every PS2 setting x every
  value in its help; skips OFF/SUSpend/HIBernation/TURN/HFILE/FDD External/DISCHARGE Enable/PCIIRQ), CONFIG.SYS.
- Image (local) (from ps2-755c.img). Log A:\PS2LOG.TXT: full CMOS 00-FF (80-FF via 72/73) + 27 SMAPI
  gets at start/end, per command only changes (cmos idx old>new + changed bits, smapi func reg old>new).
- A:\CMOSORIG.BIN saved on first start; restored (10-FF, differing bytes only) at the end. A:\PS2AUTO.POS =
  offset + state (1 running, 2 done): resume after reboot skips the line that hung. Watchdog INT 8: 150 s -> 8042 reset.
- Y/Enter x7 stuffed via INT 16h AH=05 before each PS2 run; ESC during a command stops after it.
- QEMU-tested: flow, resume skip, watchdog reset (PS2 itself refuses non-ThinkPads).

## 755CX PS2AUTO results (2026-12-22, the run directory: PS2LOG.TXT, summary.txt via ps2auto/parselog.py)
- Run finished (524 cmds, no hangs). BUG in that build: cmos_wr clobbered BX -> end restore incomplete. Fixed (push bx),
  RESTORE command + verify added; (local) now carries the user's CMOSORIG.BIN with POS state 2.
- Bare "PS2 <cmd>" queries are not supported by this PS2 (Type "PS2 ?"). Unsupported on the CE: VEXPansion, HVEXPansion,
  F8, F9, REverse, DISPlay, MIDI, AUdio, MODEM, STARTup, SVolume, DISK/STandby timers, SCreen HCRT/HLCD.
- Mwave (standard CMOS, sum 10-2D in 2E/2F, "restart to take effect"):
  CMOS 27: bit0 DSP enable; bits1-2 addr 01=4E30 10=8E30 11=CE30; bits3-5 IRQ 010=5 100=10 101=11 110=15 (7 conflicts,
  011 presumably); bits6-7 DMA 00=0? 01=1 10=6 11=7. Original E3 = enabled, 4E30, IRQ10, DMA7.
  CMOS 2A (SB): bit0 enable; bit1 addr 0=220 1=240; bits6-7 DMA 00=0 01=1 10=6 11=7; IRQ5/7 bit not seen (7 conflicts).
  CMOS 29 bit0 = Mwave modem enable (DSP Disable clears it and 2A bit0). Original 29=39.
- VBIOS: CMOS 1D bit0 (1 = E800). KRate: CMOS 13 bit4. MODE3X: CMOS 69 bit5 + SMAPI 100C. PMode/timers/beep/Fn sticky/
  cover/safe: CMOS 40-6x with a checksum byte at 40 (65h not covered), mirrored by SMAPI 2200/3000/3100/1302/2002.
- Screen expansion: not in PS2 on the CE; Easy-Setup sets it (SMAPI 1002 ECX=1D19 originally). Write path (1003) still
  unverified.
- VEXP mapped (vexplog2.txt): CMOS 67h bits 5-6 (7F on / 1F off), no checksum, immediate. `vexp on` works in PS2
  (the run's 'Type "PS2 ?"' for VEXPansion was state-dependent, not the spelling). SMAPI 1002 does not follow it.
  tpsetup: on 755CE (MK_CE && !is_760) S_C_VEXP row = CMOS 67h, S_EXP (SMAPI 1002) hidden. Image
  build/755ce-tpsetup-121299b.FL1 on (local) HVEXP/F8 = DSTN-only (user), left out.
- Mwave rows added to tpsetup (755CE only, is_755ce()): DSP on/off, address, IRQ 5/10/11/15, DMA 1/6/7, SB on/off,
  220/240, DMA 0/1/6/7, modem on/off; CMOS 27/2A/29, checksum 2E/2F fixed after each write; DSP off clears SB+modem
  like PS2; unknown codes (IRQ 7 etc.) hide the row. Bit math checked against PS2's writes. Image
  build/755ce-tpsetup-121299c.FL1 on (local) (not flashed yet).
- CORRECTION from IBM's SMAPIWIN.DLL (ThinkPad Features for Windows, uttpg101 WINUTILS, SZDD-unpacked to
  (local) with (local)): per-machine CMOS index table at data seg 10EAh (16-byte rows,
  columns 7-9 = Mwave models): row 0C=27h DSP, 0D=28h modem, 0E=29h MIDI, 0F=2Ah SB. Decoders at file 0x1407D ff.
  29h is MIDI (bit0 on, bit1 0=330 1=300, bits3-5 IRQ 2=5 3=7 4=10 5=11 7=none), not the modem.
  28h modem: bit0 on, bits1-2 COM1 3F8/4, COM2 2F8/3, COM3 3E8/4, COM4 2E8/3. 2Ah bits3-5 = SB IRQ (same codes).
  Path B (other models) uses SMAPI 1806h for MIDI. tpsetup rows updated: DSP (+IRQ 7), SB (+IRQ), MIDI x3, modem x2.
  Image build/755ce-tpsetup-121299d.FL1 on (local) (not flashed). Floppy build is ~500 bytes under
  its 64 KB limit now: keep help texts short.
## IR, serial address, TrackPoint, joystick, enhanced video (2026-12-22, SMAPIWIN.DLL + PS2 log)
- IR writer at SMAPIWIN file 0x156CA (rows 10-12 = CMOS 24/25/26): 24h bit0 on, IRQ code written twice, bits1-3 AND
  bits4-6 (0=3 1=4 2=5 3=10 4=11 5=15) -> PS2 IRQ11 12>48, IRQ15 48>5A. 25h bit3 front, bit4 rear; mode TP = bit2+6+7,
  Sharp = bit0 (FC<->39). 26h bits0-1 COM 3F8/2F8/3E8/2E8, bits2-3 fast IR 1A0-1D0, bits4-6 = 7 with DMA 0/3.
- 21h serial: bits1-2 COM1-4, bit4 = IRQ 4 (COM1/3). All writes checked against PS2's recorded bytes.
- Pointing device reader 0x15E24 (rows 0/1 = 13h/20h): 20h bit5 TrackPoint off (PS2 02<->22), bit1 joystick on.
- _SM_GETENHVIDEOCONFIG 0x11DC4 (row 13 = 2Ch): bit0 enhanced video on, bits1-4 IRQ number raw (5/7/9/10/11/15).
  Original CX: 2C=0A (off, IRQ5), 20=02.
- IDE2/CD-ROM is SMAPI only (SM_GETIDECONFIG), not done.
- tpsetup: IR rows (Ports and Devices), "755CD Only" section (joystick, enhanced video, IRQ) + CE TrackPoint, ROM build
  only (floppy build is at 64 KB; the limit is the in-memory segment, compression doesn't help). No help texts on CE rows.
  Released as testing/755ce-tpsetup-121399.img (re-dated 12/13/99 so it flashes over 12/12/99), emu MATCH, not flashed.
- Repo: this repository (tools/make755ce.sh rebuilds it byte-identical from source).
