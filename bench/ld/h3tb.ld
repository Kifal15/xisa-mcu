MEMORY { RAM (rwx) : ORIGIN = 0x80000000, LENGTH = 0x100000 }
ENTRY(_start)
SECTIONS {
  . = ORIGIN(RAM);
  .text : { . = 0x40; KEEP(*(.xb_entry)) *(.text .text.*) } > RAM
  .rodata : { *(.rodata .rodata.* .srodata .srodata.*) } > RAM
  .data : { *(.data .data.* .sdata .sdata.*) } > RAM
  __global_pointer$ = . + 0x800;
  .bss (NOLOAD) : { __bss_start = .; *(.sbss .sbss.* .bss .bss.* COMMON) . = ALIGN(4); __bss_end = .; } > RAM
  . = ALIGN(16);
  __heap_start = .;
  __heap_end = ORIGIN(RAM) + LENGTH(RAM) - 0x4000;
  __stack_top = ORIGIN(RAM) + LENGTH(RAM) - 0x100;
  __xb_result = ORIGIN(RAM) + LENGTH(RAM) - 0x80;
  /DISCARD/ : { *(.ARM.exidx*) *(.comment) }
}
