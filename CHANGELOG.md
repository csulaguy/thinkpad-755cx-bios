# Changelog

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
