# Program a pre-erased MM32 flash using build/program.tcl (generated mwh list).
proc mm32_program {binfile} {
    halt
    mww 0x40022004 0x45670123
    mww 0x40022004 0xCDEF89AB
    mww 0x4002200C 0x34
    mww 0x40022010 0x01        ;# PG
    source build/program.tcl
    sleep 5
    mww 0x40022010 0x80        ;# LOCK
    echo [format "FLASH_SR = 0x%02x" [read_memory 0x4002200C 32 1]]
    verify_image $binfile 0x08000000 bin
    echo "FLASH_VERIFIED_OK"
}
