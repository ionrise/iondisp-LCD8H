MEMORY { RAM (rwx) : ORIGIN = 0x20000000, LENGTH = 0xF00 }
SECTIONS { .text : { *(.entry) *(.text*) *(.rodata*) } > RAM  /DISCARD/ : { *(.data*) *(.bss*) *(.ARM.*) } }
