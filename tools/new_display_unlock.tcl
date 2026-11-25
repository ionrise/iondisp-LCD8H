# New (stock) LCD8H: identify, clear the MindMotion protection word page (0x1FFE0000), keep RDP = 0x5AA5,
# mass-erase the main flash. Run right after power-up (the stock firmware turns SWD off after boot).
proc wait_bsy {} { for {set i 0} {$i < 500} {incr i} { if {([read_memory 0x4002200C 32 1] & 1) == 0} return; sleep 1 } ; echo "BSY TIMEOUT" }
proc new_unlock {} {
    halt
    echo "CPUID: [read_memory 0xE000ED00 32 1]  DBGMCU_IDCODE: [read_memory 0xE0042000 32 1]  FLASH_SIZE: [read_memory 0x1FFFF7E0 16 1]"
    echo "OPT 1FFFF800: [read_memory 0x1FFFF800 32 2]  PROT 1FFE0000: [read_memory 0x1FFE0000 32 1]  OBR: [read_memory 0x4002201C 32 1]"
    mww 0x40022004 0x45670123
    mww 0x40022004 0xCDEF89AB
    mww 0x40022008 0x45670123
    mww 0x40022008 0xCDEF89AB
    mww 0x4002200C 0x34
    mww 0x40022010 0x220
    mww 0x40022014 0x1FFE0000
    mww 0x40022010 0x260
    wait_bsy
    mww 0x40022010 0x200
    if {[read_memory 0x1FFFF800 16 1] != 0x5AA5} {
        mww 0x40022010 0x210
        mwh 0x1FFFF800 0x5AA5
        wait_bsy
        mww 0x40022010 0x200
        echo "RDP rewritten"
    }
    mww 0x4002200C 0x34
    mww 0x40022010 0x204
    mww 0x40022010 0x244
    wait_bsy
    mww 0x40022010 0x80
    echo "SR: [read_memory 0x4002200C 32 1]"
    echo "NEW_UNLOCK_DONE"
}
