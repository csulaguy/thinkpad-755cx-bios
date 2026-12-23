#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Build tpsetup (floppy + ROM builds) and, when IBM's files are present, the payload blobs.
#   IBM=dir   folder with IBM's Easy-Setup module, unpacked from your own diskette:
#             0015000_e1.bin  755C/755Cs  ($0015000.FL1 from sytps143, tools/fl1c.py unpack)
#             0014000_e1.bin  355/360     ($0014000.FL1 from sytps143; optional)
#   Default: ../ibm.
# Outputs: out/setup_755c.bin and out/setup_360.bin (ROM modules for make755c.sh / make360.sh), out/tpsetup.img (floppy).
#   FLOPPY_SETUP=file   Easy-Setup carried by the floppy (default: the 755C one, delays removed)
#   FLOPPY_PN=partno    its BIOS part number (default 91G1533)
#   FLOPPY_CFLAGS=...   extra compiler flags for the floppy build only
#   DOSDIR=dir          IBM DOS for the floppy's PS2 COMMAND SHELL item (default $IBM/dos if present): BOOTSECT.BIN
#                       (IBM DOS diskette boot sector), IBMBIO.COM, IBMDOS.COM, CONFIG.SYS, PS2.EXE, PS2.MSG, ...
#   ROMCE=1             also build tpsetup_romce (ROM build with the 512 KB models' SMAPI settings)
#   BOOT_DELAY=n        seconds the ROM boot summary waits for F1 (default 5; not a setup option)
set -e
cd "$(dirname "$0")"
IBM=${IBM:-../ibm}
CF="-m16 -march=i486 -Os -ffreestanding -fno-pic -fno-pie -fno-stack-protector -fno-asynchronous-unwind-tables -fno-builtin -mregparm=0 -Wall -Wno-unused-function"
mkdir -p out
nasm -f bin ../emu/fboot.asm -o out/fboot.bin
gcc $CF -c crt0_rom.S -o out/crt0_rom.o
gcc $CF -c bios.S -o out/bios.o
gcc $CF -c lh5dec.c -o out/lh5dec.o
gcc $CF -c flash750.S -o out/flash750.o
gcc $CF -c flash760.S -o out/flash760.o
for v in rom rom750 rom760 floppy ${ROMCE:+romce}; do
  D="-DBOOT_DELAY=${BOOT_DELAY:-5}"
  case $v in
    rom)    D="$D -DC_ONLY -DNO_SL" ;;         # 755C/355/360 ROM: CMOS settings only
    rom750) D="$D -DC_ONLY" ;;                 # 750/750C/750P ROM: + the 750's CMOS map and SMAPI audio
    rom760) D="$D -DNO_SL -DNO_C -DCHAIN_ROM=0x6308 -ffunction-sections -fdata-sections" ;;   # 760E/ED/EL ROM: SMAPI settings; IBM's Easy-Setup stays in flash
    floppy) D="$D -DFLOPPY -ffunction-sections -fdata-sections $FLOPPY_CFLAGS" ;;  # every model
    romce)  D="$D -DNO_SL -DNO_C -DCHAIN_ROM=0x7A02 -DNAME_91G2006=\"755CE/CD/CV/CX\" -ffunction-sections -fdata-sections" ;;   # 755CE/CD/CV/CX ROM (fl755ce.py): as rom760, IBM's Easy-Setup path at F000:7A02
    mini)   D="$D -DC_ONLY -DMINI -ffunction-sections -fdata-sections" ;;   # 750 ROM: boot summary + Easy-Setup only
  esac
  gcc $CF $D -c main.c -o out/main_$v.o
  gcc $CF $D -c crt0_rom.S -o out/crt0_$v.o
  ld -m elf_i386 -T link_rom.ld -nostdlib $( [ $v = mini ] || [ $v = floppy ] || { [ $v = rom760 ] || [ $v = romce ]; } && echo --gc-sections) -o out/tpsetup_$v.elf out/crt0_$v.o out/main_$v.o out/lh5dec.o out/bios.o$([ $v = floppy ] && echo " out/flash750.o out/flash760.o")
  objcopy -O binary -j .text -j .rodata -j .data out/tpsetup_$v.elf out/tpsetup_$v.bin
done
if [ ! -f "$IBM/0015000_e1.bin" ]; then
  echo "no $IBM/0015000_e1.bin: built the programs only (unpack \$0015000.FL1 with tools/fl1c.py)"; exit 0
fi
# 755C/755Cs: Easy-Setup without animation delays, nested in the ROM build (tools/fl1c.py pack --setup)
python3 -I ../tools/patch_fastsetup.py "$IBM/0015000_e1.bin" out/0015000_e1_fast.bin >/dev/null
python3 -I mkblob.py out/tpsetup_rom.elf out/tpsetup_rom.bin out/0015000_e1_fast.bin out/setup_755c.bin 91G1533
# 355/360: same, with the 360's Easy-Setup (delays removed too)
if [ -f "$IBM/0014000_e1.bin" ]; then
  python3 -I ../tools/patch_fastsetup.py "$IBM/0014000_e1.bin" out/0014000_e1_fast.bin >/dev/null
  python3 -I mkblob.py out/tpsetup_rom.elf out/tpsetup_rom.bin out/0014000_e1_fast.bin out/setup_360.bin 91G1534
fi
python3 -I mkblob.py out/tpsetup_floppy.elf out/tpsetup_floppy.bin "${FLOPPY_SETUP:-out/0015000_e1_fast.bin}" out/floppy_payload.bin "${FLOPPY_PN:-91G1533}"
python3 -I mkfloppy.py out/fboot.bin out/floppy_payload.bin out/tpsetup.img ${DOSDIR:-$( [ -d "$IBM/dos" ] && echo "$IBM/dos")}
# 750/750C/750P: the same ROM build, with the 750's own Easy-Setup (delays removed). It fits only with the SMM module
# packed (fl1c.py --smm, make750.sh); without that use MINI (-DMINI, boot summary + menu, ~4 KB)
if [ -f "$IBM/000E000_e1.bin" ]; then
  python3 -I ../tools/patch_fastsetup.py "$IBM/000E000_e1.bin" out/000E000_e1_fast.bin >/dev/null
  python3 -I mkblob.py out/tpsetup_rom750.elf out/tpsetup_rom750.bin out/000E000_e1_fast.bin out/setup_750.bin 91G1719
fi
