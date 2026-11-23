# Find the battery divider: settled multi-conversion ADC read of free analog pins.
# Leaves PA4/PA5 (power latch), PA6-8 and the LCD bus alone.
proc conv1 {} { mww 0x40012414 1; mww 0x40012408 [expr {[read_memory 0x40012408 32 1] | 0x100}]; sleep 2; return [read_memory 0x40012400 32 1] }
proc vbatscan {cfg} {
    halt
    mww 0x40021018 [expr {[read_memory 0x40021018 32 1] | 0x23D}]
    set a [read_memory 0x40010800 32 1]; set c [read_memory 0x40011000 32 1]
    mww 0x40010800 [expr {$a & ~0xFFFF}]              ;# PA0-3 analog
    mww 0x40011000 [expr {$c & ~0xFFF00F}]            ;# PC0, PC3-5 analog
    mww 0x40012404 $cfg
    foreach ch {0 1 2 3 10 13 14 15} {
        mww 0x4001240C [expr {1 << $ch}]
        set r {}
        for {set k 0} {$k < 10} {incr k} { set v [conv1]; if {$k >= 7} { lappend r [format "%d(ch%d)" [expr {$v & 0xFFF}] [expr {($v >> 16) & 0xF}]] } }
        echo "ch$ch: $r"
    }
    mww 0x40010800 $a; mww 0x40011000 $c
    resume
}
