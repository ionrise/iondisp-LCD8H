# Called after a successful init: halt, check read protection, mass erase, flash, verify.
halt
set obr [read_memory 0x4002201C 32 1]
echo [format "FLASH_OBR = 0x%08x" $obr]
if {$obr & 0x2} {
    echo "READ PROTECTION ON -> unlocking (this mass-erases); power-cycle the board afterwards"
    stm32f1x unlock 0
    echo "UNLOCKED_NEED_POWERCYCLE"
} else {
    stm32f1x mass_erase 0
    echo "MASS_ERASE_DONE"
    flash write_image erase build/lcd8h.elf
    verify_image build/lcd8h.elf
    echo "FLASH_VERIFIED_OK"
    reset run
}
