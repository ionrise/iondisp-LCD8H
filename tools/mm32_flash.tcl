# Raw MM32F103 flash programming via OpenOCD memory writes (STM32F1-compatible FPEC).
# Usage: openocd -f tools/openocd-mm32f103-stlink.cfg -c init -f tools/mm32_flash.tcl -c "mm32_mass_erase_and_flash build/lcd8h.bin" -c exit
set FLASH_KEYR 0x40022004
set FLASH_SR   0x4002200C
set FLASH_CR   0x40022010

proc mm32_wait_bsy {} {
    global FLASH_SR
    for {set i 0} {$i < 2000} {incr i} {
        if {([read_memory $FLASH_SR 32 1] & 1) == 0} { return }
        sleep 1
    }
    error "flash busy timeout"
}

proc mm32_mass_erase_and_flash {binfile} {
    global FLASH_KEYR FLASH_SR FLASH_CR
    halt
    mww $FLASH_KEYR 0x45670123
    mww $FLASH_KEYR 0xCDEF89AB
    if {[read_memory $FLASH_CR 32 1] & 0x80} { error "flash still locked" }
    mww $FLASH_SR 0x34                 ;# clear EOP/WRPRTERR/PGERR
    mww $FLASH_CR 0x04                 ;# MER
    mww $FLASH_CR 0x44                 ;# MER | STRT
    mm32_wait_bsy
    mww $FLASH_CR 0
    set w [read_memory 0x08000000 32 4]
    echo "after erase: $w"
    foreach x $w { if {$x != 0xffffffff} { error "erase failed" } }
    echo "MASS_ERASE_DONE"

    set f [open $binfile rb]; set data [read $f]; close $f
    if {[string length $data] % 2} { append data "\xff" }
    binary scan $data su* hw
    set n [llength $hw]
    echo "programming $n halfwords..."
    mww $FLASH_CR 0x01                 ;# PG
    set addr 0x08000000
    foreach h $hw {
        if {$h != 0xffff} { mwh $addr $h }
        incr addr 2
    }
    mm32_wait_bsy
    mww $FLASH_CR 0x80                 ;# LOCK
    set sr [read_memory $FLASH_SR 32 1]
    echo [format "FLASH_SR = 0x%02x" $sr]
    if {$sr & 0x14} { error "program/write-protect error" }
    verify_image $binfile 0x08000000 bin
    echo "FLASH_VERIFIED_OK"
}
