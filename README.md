# thinkpad-755cx-bios

Custom BIOS work for the IBM ThinkPad **755CE, 755CD, 755CV and 755CX** (BIOS 91G2006, the 512 KB flash
models). Sister project of [thinkpad-755c-bios](https://github.com/csulaguy/thinkpad-755c-bios), which covers
the 755C/755Cs, 355/360 and 750.

The main piece is **tpsetup**, a text-mode BIOS setup in the style of a 486-era AMI BIOS. It goes into the
BIOS flash and comes up on F1, and IBM's graphical Easy-Setup is still inside it, without IBM's animation
delays. On these models it also sets things IBM's Easy-Setup never offered: vertical expansion, all the Mwave
resources (DSP, SoundBlaster, MIDI, modem), the infrared port's resources, the serial port address, and on the
755CD the joystick port and enhanced video.

Also here: the tools to unpack, repack and checksum IBM's 755CE flash image, a Unicorn test that runs IBM's own
launcher and decompressor against a built image, **PS2AUTO** (a floppy that runs every PS2.EXE setting
unattended and logs what each one changes in CMOS and SMAPI), the [CMOS map](docs/755ce.md) and the
[reverse-engineering notes](docs/notes.md).

The ready-to-write diskette images are built from IBM's own BIOS update diskette for these models (v1.44,
`$0017000.FL1` dated 11/07/96), so they contain IBM's BIOS, IBM's flasher and IBM's DOS boot files, with our
changes. IBM's part numbers, copyright strings and model bytes are never changed, because some software checks
them. The only change to IBM's own BIOS data is the BIOS date, which IBM's flasher requires.

## Diskette images

Write them to a 1.44 MB floppy with **RawWrite for Windows** (or `dd` on Linux). Check the SHA-256 against
[releases/SHA256SUMS](releases/SHA256SUMS) or [testing/SHA256SUMS](testing/SHA256SUMS) first.

All these diskettes **flash without a battery pack**: their copy of IBM's flasher has the battery check removed
(see below).

### releases/ (flashed and working)

| image | what | tested |
|---|---|---|
| [`755ce-tpsetup-121299.img`](https://github.com/csulaguy/thinkpad-755cx-bios/raw/main/releases/755ce-tpsetup-121299.img) | **755CE/CD/CV/CX:** tpsetup in ROM (F1), IBM's Easy-Setup inside it without the animation delays. BIOS date 12/12/99 | flashed and working (755CX) |
| [`755ce-restore-stock.img`](https://github.com/csulaguy/thinkpad-755cx-bios/raw/main/releases/755ce-restore-stock.img) (recovery) | IBM's original 11/07/96 BIOS with the no-battery flasher. The way back. The flasher warns "downlevel": answer Y | testing (stock BIOS, not flashed back yet) |

### testing/ (built and emulator-checked, not flashed yet)

| image | what |
|---|---|
| [`755ce-tpsetup-121399.img`](https://github.com/csulaguy/thinkpad-755cx-bios/raw/main/testing/755ce-tpsetup-121399.img) | 121299 plus: vertical expansion; Mwave DSP, SoundBlaster, MIDI and modem resources; infrared port (on/off, COM address, IRQ, fast IR address, DMA, front/rear window, ThinkPad or Sharp mode); serial port address; TrackPoint; a **755CD Only** section with the joystick port and enhanced video (on/off, IRQ). BIOS date 12/13/99, so it flashes over 121299 |
| [`ps2auto.img`](https://github.com/csulaguy/thinkpad-755cx-bios/raw/main/testing/ps2auto.img) | PS2AUTO: runs every PS2.EXE setting (520 commands) and logs the CMOS/SMAPI changes to A:\PS2LOG.TXT. Saves your CMOS first (A:\CMOSORIG.BIN) and has a RESTORE command. Needs a ThinkPad. The first version ran to the end on a 755CX; this one fixes its restore |
| [`755ce-tpsetup-121399-batterypopup.img`](https://github.com/csulaguy/thinkpad-755cx-bios/raw/main/testing/755ce-tpsetup-121399-batterypopup.img) | 121399 plus the optional **Fn+F2 battery popup** (701-style gauge drawn with the WD90C24 overlay cursor; works under any OS). Popup works on a 755CX; a faint text-mode-only horizontal artifact is still open. See [batterypopup/](batterypopup/) |

To flash: boot the flash disk, answer the prompts, press Y, then power off and on with the disk still in the
drive. IBM's flasher only flashes a BIOS with a date different from the one in the machine; with an older date
it warns "downlevel", and you can still continue.

### Flashing without a battery

IBM's stock flasher refuses to run unless a charged battery pack is installed as well as AC power. The flasher
on these diskettes has that check removed (`tools/patch_nobattery.py`); the AC check stays. It has been used to
flash a 755CX with no battery.

- **Keep the AC adapter plugged in for the whole flash.** A power cut halfway through bricks the machine; there
  is no boot block to recover from.
- `NOBATTERY=0 tools/make755ce.sh ...` keeps IBM's original flasher.

## tpsetup on these models

- F1 at power-on, or the boot summary screen, opens tpsetup. Its "Easy-Setup" item starts IBM's Easy-Setup.
- Rows the machine doesn't report (or reports with a value tpsetup doesn't know) are hidden instead of guessed.
- Mwave, infrared, serial, TrackPoint, joystick and enhanced video settings are standard CMOS bytes; tpsetup fixes
  the CMOS checksum after each change. They take effect after a restart. Vertical expansion takes effect at once.
- Setup doesn't check for IRQ conflicts. Turning the infrared port off frees its IRQ.
- The **755CD Only** section is shown on every 755CE-family machine, since the BIOS is the same; on a CE/CX it
  does nothing useful.

## Building

Needs gcc (i386), GNU ld, Python 3, mtools, and IBM's 755CE/CD/CV/CX BIOS diskette image.

    cd tpsetup && ROMCE=1 sh build.sh && cd ..
    tools/make755ce.sh IBM-755CE-V144.IMG 12/13/99 out.img

`make755ce.sh` unpacks IBM's image, removes the Easy-Setup delays, puts tpsetup in, sets the date, fixes the
checksums and writes a new diskette (and `out.img.FL1`). Built from this tree it reproduces
`testing/755ce-tpsetup-121399.img` byte for byte.

Check a build in the emulator (Unicorn) before flashing:

    python3 emu/ce_launch_test.py out.img.FL1 tpsetup/out/tpsetup_romce.elf BLOBA_FAST.bin DEE2

## Tools

| file | what |
|---|---|
| `tools/fl1.py` | unpack/pack/check the 755CE flash image (two lh5 blobs, four banks, region checksums) |
| `tools/lh5.py` | lh5 compressor/decompressor matching IBM's decoder |
| `tools/fl755ce.py` | builds the tpsetup image: POST hooks, stubs, date, checksums |
| `tools/patch_fastsetup.py` | removes Easy-Setup's animation delays |
| `tools/patch_nobattery.py` | removes UPDTFLSH.EXE's battery check |
| `tools/szdd.py` | expands IBM's SZDD-compressed (`*.EX_`, `*.DL_`) files |
| `emu/ce_launch_test.py` | runs IBM's launcher and decompressor on a built image |
| `ps2auto/` | PS2AUTO source, script generator and log parser |

## Fn+F2 battery popup (optional)

[`batterypopup/`](batterypopup/) adds an optional **701-style battery gauge**: press **Fn+F2**
and a small battery icon with the live charge percentage pops up in the upper-right corner;
Fn+F2 again dismisses it. It is drawn with the WD90C24A **hardware overlay cursor**, so it
works under any OS (DOS, Windows, NT, OS/2) with no driver, exactly like the real ThinkPad
701. The icon is grey/white/black on purpose - those palette indices stay put across 16- and
256-colour modes on every OS. It is spliced onto a built tpsetup image by `build_popup.py`;
the prebuilt result is [`testing/755ce-tpsetup-121399-batterypopup.img`](testing/755ce-tpsetup-121399-batterypopup.img).
Works on a 755CX; a faint text-mode-only horizontal artifact is still being chased, which is
why it lives in `testing/`.

## Safety

Flashing a ThinkPad 755 BIOS is risky. IBM's flasher erases the whole chip and there's no boot block, so a bad
image means desoldering the chip or using an external programmer. Before flashing:
- Keep a diskette with a known-good image, and dump your original BIOS first (tpsetup can do it).
- Only flash a machine that passes IBM's own POST, with a working power switch.
- With no battery installed, a power cut during the flash bricks the machine.

## Disclaimer

The IBM ThinkPad BIOS, IBM Easy-Setup, the IBM flash utility (`UPDTFLSH.EXE`), PS2.EXE and the IBM DOS boot
files in the diskette images are the property and copyright of IBM. They are included unchanged, except for the
modifications described in this repository (tpsetup, the POST hooks, the Easy-Setup delay patch, the BIOS date
and the flasher's battery check). IBM and ThinkPad are trademarks of IBM, and ThinkPad is now a trademark of
Lenovo. This project is not affiliated with, endorsed by or supported by IBM or Lenovo.

Everything here is provided as is, with no warranty of any kind. You use these files at your own risk. **The
author is not responsible if you brick your machine.** Images in `releases/` were flashed and tested on the
author's own hardware before they were published, except where the table says otherwise; images in `testing/`
were not.

## DMCA / takedown

The IBM files are here only so these 30-year-old machines can keep running; IBM stopped distributing them long
ago. If you hold the rights to any file in this repository and want it removed, open an issue on this repository
(or send a DMCA notice through GitHub's standard process) naming the files. They will be removed promptly; no
legal threats needed.

## License

The source code written for this project (tpsetup, the tools, the test harness, PS2AUTO and the notes) is
GPL-2.0-only, see [LICENSE](LICENSE). The license covers only that code and the modified parts. It does not cover
IBM's BIOS or the other IBM files in the images.
