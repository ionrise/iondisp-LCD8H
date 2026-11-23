proc conv1 {} { mww 0x40012414 1; mww 0x40012408 [expr {[read_memory 0x40012408 32 1] | 0x100}]; sleep 2; return [expr {[read_memory 0x40012400 32 1] & 0xFFF}] }
proc rdch {ch} {
    set a [read_memory 0x40010800 32 1]
    mww 0x40010800 [expr {$a & ~(0xF << ($ch*4))}]
    mww 0x4001240C [expr {1 << $ch}]
    set r {}; for {set k 0} {$k < 10} {incr k} { set v [conv1]; if {$k >= 6} { lappend r $v } }
    mww 0x40010800 $a
    return $r
}
proc vbat67 {} {
    halt
    mww 0x40021018 [expr {[read_memory 0x40021018 32 1] | 0x200}]
    mww 0x40012404 0x1C71
    echo "ch6 (PA6, power key): [rdch 6]"
    echo "ch7 (PA7, BL enable): [rdch 7]"
    echo "ch6 again: [rdch 6]"
    resume
}
