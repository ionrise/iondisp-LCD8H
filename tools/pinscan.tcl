# Pull-up/pull-down scan of GPIO pins (skips SWD/JTAG PA13-15, PB3-4, PC13 power hold, PC14-15, PD0-1)
set ports {A 0x40010800 B 0x40010C00 C 0x40011000 D 0x40011400}
set skip(A) {13 14 15}; set skip(B) {3 4}; set skip(C) {13 14 15}; set skip(D) {0 1 3 4 5 6 7 8 9 10 11 12 13 14 15}
proc pinscan {} {
    global ports skip
    halt
    mww 0x40021018 [expr {[read_memory 0x40021018 32 1] | 0x3D}]
    foreach {p base} $ports {
        set crl [read_memory $base 32 1]; set crh [read_memory [expr {$base+4}] 32 1]
        set mask 0
        for {set i 0} {$i < 16} {incr i} {
            if {[lsearch $skip($p) $i] >= 0} continue
            set mask [expr {$mask | (1<<$i)}]
            if {$i < 8} { set crl [expr {($crl & ~(0xF<<($i*4))) | (0x8<<($i*4))}] } else { set crh [expr {($crh & ~(0xF<<(($i-8)*4))) | (0x8<<(($i-8)*4))}] }
        }
        set odr [read_memory [expr {$base+12}] 32 1]
        mww [expr {$base+12}] [expr {$odr | $mask}]
        mww $base $crl; mww [expr {$base+4}] $crh
        sleep 20
        set up [expr {[read_memory [expr {$base+8}] 32 1] & $mask}]
        mww [expr {$base+12}] [expr {($odr & ~$mask)}]
        sleep 20
        set dn [expr {[read_memory [expr {$base+8}] 32 1] & $mask}]
        set fl {}; set hi {}; set lo {}; set odd {}
        for {set i 0} {$i < 16} {incr i} {
            if {!($mask & (1<<$i))} continue
            set u [expr {($up>>$i)&1}]; set d [expr {($dn>>$i)&1}]
            if {$u && !$d} {lappend fl $i} elseif {$u && $d} {lappend hi $i} elseif {!$u && !$d} {lappend lo $i} else {lappend odd $i}
        }
        echo "P$p floating: $fl | ext HIGH: $hi | ext LOW: $lo | odd: $odd"
        mww [expr {$base+12}] [expr {$odr | $mask}]
    }
}
