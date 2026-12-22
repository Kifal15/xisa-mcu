MEMORY { FLASH (rx) : ORIGIN = 0x10040000, LENGTH = 256K
         XSH (r)    : ORIGIN = 0x10080000, LENGTH = 64K
         RAM (rwx)  : ORIGIN = 0x20040000, LENGTH = 128K }
ENTRY(_start)
SECTIONS {
  .text : { __xc_text_start = .; KEEP(*(.text.start)) *(.text*) __xc_text_end = .; *(.rodata*) *(.srodata*) } > FLASH
  .xshared : { *(.xshared) } > XSH
  .data : { _sdata = .; *(.data*) *(.sdata*) _edata = .; } > RAM AT > FLASH
  _sidata = LOADADDR(.data);
  .bss (NOLOAD) : { _sbss = .; *(.bss*) *(.sbss*) *(COMMON) _ebss = .; } > RAM
  _estack = ORIGIN(RAM) + LENGTH(RAM);
  __global_pointer$ = _sdata + 0x800;
}
