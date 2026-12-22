MEMORY { FLASH (rx) : ORIGIN = 0x10000000, LENGTH = 256K
         XSH (r)    : ORIGIN = 0x10080000, LENGTH = 64K
         RAM (rwx)  : ORIGIN = 0x20000000, LENGTH = 256K }
ENTRY(reset_handler)
SECTIONS {
  .vectors : { KEEP(*(.vectors)) } > FLASH
  .text    : { __xc_text_start = .; *(.text*) __xc_text_end = .; *(.rodata*) } > FLASH
  .xshared : { *(.xshared) } > XSH
  .ARM.exidx : { *(.ARM.exidx*) } > FLASH
  .data    : { _sdata = .; *(.data*) _edata = .; } > RAM AT > FLASH
  _sidata = LOADADDR(.data);
  .bss (NOLOAD) : { _sbss = .; *(.bss*) *(COMMON) _ebss = .; } > RAM
  _estack = ORIGIN(RAM) + LENGTH(RAM);
}
