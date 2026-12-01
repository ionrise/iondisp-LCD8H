/* MM32F103RBT6: 128 KB flash, 20 KB SRAM (the AT32F415 board has more of both; the same layout is used).
 *   0x08000000  8 KB bootloader (boot/boot.ld)
 *   0x08002000  116 KB application: vectors, header at +0x140 (src/bootshare.h), code, CRC-32 trailer
 *   0x0801F000  4 KB data: error log, controller profile, settings, odometer journal
 * The top 16 bytes of RAM hold the bootloader request word, the stack starts below them. */
ENTRY(Reset_Handler)
MEMORY {
    FLASH (rx)  : ORIGIN = 0x08002000, LENGTH = 116K
    RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 20K - 16
}
_estack = ORIGIN(RAM) + LENGTH(RAM);

SECTIONS {
    .isr_vector : { KEEP(*(.isr_vector)) . = 0x140; KEEP(*(.app_header)) } > FLASH
    .text : { *(.text*) *(.rodata*) . = ALIGN(4); } > FLASH
    .ARM.exidx : { *(.ARM.exidx*) . = ALIGN(4); } > FLASH
    _sidata = LOADADDR(.data);
    .data : { _sdata = .; *(.data*) . = ALIGN(4); _edata = .; } > RAM AT > FLASH
    _app_end = LOADADDR(.data) + SIZEOF(.data);     /* the CRC-32 trailer goes here */
    .bss  : { _sbss = .; *(.bss*) *(COMMON) . = ALIGN(4); _ebss = .; } > RAM
    end = _ebss;   /* heap start for newlib _sbrk (used by snprintf) */
}
