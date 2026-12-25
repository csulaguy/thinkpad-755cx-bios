# Changelog

## 755ce-tpsetup-121399-batterypopup (testing, 2026-12-24)
- Optional Fn+F2 **701-style battery popup**: a battery icon with the live charge percentage,
  drawn with the WD90C24A hardware overlay cursor so it works under any OS with no driver.
  Fn+F2 toggles it on/off; it shows in the upper-right corner.
- Grey/white/black icon (authentic 701 palette; stable across 16- and 256-colour modes).
- Built on 121399 by splicing a 29-byte handler into the D000 SMM runtime (reads the APM
  battery percent) plus a drawing routine in the uncompressed WD90C24 VGA BIOS pad (bank4,
  C000:7862). Source + reproducible build in `batterypopup/`.
- Known issue: a faint full-width horizontal line in text modes only (not in graphics/X);
  under investigation. Kept in testing/ until resolved or accepted.

## 755ce-tpsetup-121399 (testing, 2026-12-22)
- Vertical expansion (CMOS 67h).
- Mwave: DSP on/off, address, IRQ, DMA; SoundBlaster on/off, address, IRQ, DMA; MIDI on/off, address, IRQ;
  modem on/off and COM port (CMOS 27h-2Ah).
- Infrared: on/off, COM address, IRQ, fast IR address, DMA 0/3, window, ThinkPad/Sharp mode (CMOS 24h-26h).
- Serial port address (CMOS 21h), TrackPoint (CMOS 20h).
- New "755CD Only" section: joystick port (20h), enhanced video and its IRQ (2Ch).
- Screen expansion row (SMAPI 1002h) hidden on these models: it doesn't follow the real setting.

## 755ce-tpsetup-121299 (released, 2026-12-22)
- First tpsetup BIOS for the 755CE/CD/CV/CX: tpsetup on F1, boot summary, IBM's Easy-Setup without the animation
  delays, no-battery flasher. Flashed and working on a 755CX.
