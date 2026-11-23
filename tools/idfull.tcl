source tools/rdscan.tcl
proc lo {p} { setodr $p 0 } ; proc hi {p} { setodr $p 1 }
proc bus_out {v} { mww 0x40010C0C $v; mww 0x40010C00 0x33333333; mww 0x40010C04 0x33333333 }
proc bus_in {} { mww 0x40010C0C 0xFFFF; mww 0x40010C00 0x88888888; mww 0x40010C04 0x88888888 }
proc cmd {c} { lo C10; bus_out $c; lo C9; hi C9; hi C10 }
proc rd {n} { bus_in; set r {}; for {set k 0} {$k < $n} {incr k} { lo C8; lappend r [format %04x [expr {[read_memory 0x40010C08 32 1] & 0xFFFF}]]; hi C8 }; return $r }
proc idfull {} {
    halt
    mww 0x40010004 0x02000000
    foreach p {C8 C9 C10 C11} { hi $p; setmode $p 3 }
    lo C11
    foreach c {0x04 0xD3 0xDA 0xDB 0xDC 0x0A 0x0C 0x00 0xBF 0xEF 0xA1} {
        cmd $c; echo [format "cmd 0x%02X -> %s" $c [rd 5]]
    }
    hi C11
}
