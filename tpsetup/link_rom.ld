/* SPDX-License-Identifier: GPL-2.0-only */
OUTPUT_FORMAT("elf32-i386")
ENTRY(_start)
SECTIONS {
  . = 0;
  .text : { *(.text.entry) *(.text*) }
  .rodata : { *(.rodata*) }
  .data : { *(.data*) }
  _bss_start = .;
  .bss : { *(.bss*) *(COMMON) }
  _bss_end = .;
  . = ALIGN(16);
  _end_image = .;
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
