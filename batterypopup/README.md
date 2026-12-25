# Fn+F2 battery popup (701-style)

An optional add-on for the 755CE/CD/CV/CX BIOS that brings back the **ThinkPad 701
("Butterfly") style battery gauge**: press **Fn+F2** and a small battery icon with the
current charge percentage pops up in the upper-right of the screen; press Fn+F2 again to
dismiss it. It is drawn with the **WD90C24A hardware overlay cursor**, so it floats over
whatever is on screen and works under **any OS** - DOS, Windows 3.x/9x, NT, OS/2 - without
a driver, because nothing in the OS has to cooperate.

This is the same trick the real 701 used. Like the 701, it shows correctly everywhere the
OS leaves the standard palette indices alone; under X (XFree86 256-colour) it still appears
but recoloured, because X owns the whole DAC.

## How it works

Two pieces, spliced into a stock-layout `$0017000.FL1`:

1. **`handler.bin`** (29 bytes) - patched into the D000 SMM runtime at `D000:261C`, the
   start of the stock Fn+F2 SMI service. It calls the BIOS APM battery-status routine for
   the real percentage, stashes it at `D000:2639` (`PCTBYTE`), then far-calls the drawing
   routine. See `handler.asm` for the annotated disassembly. These offsets are specific to
   the 91G2006 11/07/96 BIOS.

2. **`smpop_c000.asm`** - the drawing/toggle routine. It is assembled to run from the
   uncompressed WD90C24 VGA BIOS pad in bank4 (shadowed at `C000:7862`), where ~1950 bytes
   of `0xCC` padding sit unused. It programs the overlay cursor (Mode 3, three-colour),
   decompresses the battery bitmap (`bat_wrle.bin`, a word-RLE of `battery.bin`), fills the
   gauge to the measured percentage, renders the number, and swaps the pattern into cursor
   memory. A second Fn+F2 toggles it off.

### Colours (grey, on purpose)

The icon uses **grey fill / white frame / black number** - the authentic 701 palette, and
chosen deliberately over a prettier green: these map to palette indices that stay fixed
across both 16- and 256-colour modes on every OS, so the icon looks right everywhere it
appears. A fixed green survives 16-colour but gets remapped under other palettes.

## Build

Needs `nasm` plus the repo's `../tools/fl1.py` and `../tools/lh5.py`.

```sh
# base must be a stock-layout 755CE 512 KB FL1 (e.g. extracted from a tpsetup .img)
mcopy -i ../testing/755ce-tpsetup-121399.img '::$0017000.FL1' base.FL1
./build_popup.py base.FL1 popup.FL1

# wrap it in a flashable floppy (reuse any matching tpsetup disk)
cp ../testing/755ce-tpsetup-121399.img popup.img
mcopy -i popup.img -o popup.FL1 '::$0017000.FL1'
```

The prebuilt result is `../testing/755ce-tpsetup-121399-batterypopup.img`.

## Status / known issues

- **Tested working on a 755CX.** Popup appears on Fn+F2 with the correct live percentage,
  toggles off, and renders under DOS, Windows and (recoloured) X.
- **Text-mode artifact (open):** in text modes there is a faint full-screen-width horizontal
  line at the cursor's top row. It does **not** appear in graphics modes / X. The SMM path
  has been matched byte-for-byte to a proven standalone cursor test, so this looks like a
  display-level interaction with the LCD panel scaling of sub-native text modes rather than a
  pattern-data bug; no zero-risk software fix has been found yet.
- **OS/2** rendering needs more tuning (geometry/placement not yet ideal).
- Kept in `testing/` (not `releases/`) until the text-mode artifact is resolved or accepted.

Other 7xx models (755C, 750, 360) are a much larger job - they use a different 256 KB flash
format with no uncompressed VGA BIOS pad, and the 360's dumb battery pack can't report a true
percentage at all.
