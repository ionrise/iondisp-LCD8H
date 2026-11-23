source tools/rdscan.tcl
set wcand {C9 C10 C12 D2 C3 C4 C5 A8 A10 A11 A12 A0 A1 A2 A3 C6 C7 C0 C1 C2}
proc pin_lo {p} { setodr $p 0 } ; proc pin_hi {p} { setodr $p 1 }
proc idread {cs rd wr dc cmd} {
    # control pins as outputs
    foreach p [list $cs $rd $wr $dc] { setmode $p 0x3 }
    pin_hi $rd; pin_hi $wr; pin_lo $dc; pin_lo $cs
    # data bus out
    mww 0x40010C0C [expr {([read_memory 0x40010C0C 32 1] & ~0xFFE7) | ($cmd & 0xFFE7)}]
    mww 0x40010C00 0x33333333; mww 0x40010C04 0x33333333
    pin_lo $wr; pin_hi $wr
    pin_hi $dc
    mww 0x40010C0C [expr {[read_memory 0x40010C0C 32 1] | 0xFFE7}]
    mww 0x40010C00 0x88888888; mww 0x40010C04 0x88888888
    set r {}
    for {set k 0} {$k < 4} {incr k} { pin_lo $rd; lappend r [format %04x [expr {[read_memory 0x40010C08 32 1] & 0xFFE7}]]; pin_hi $rd }
    pin_hi $cs
    foreach p [list $cs $rd $wr $dc] { setodr $p 1; setmode $p 0x8 }
    return $r
}
proc wrscan {} {
    global cand wcand
    halt
    mww 0x40021018 [expr {[read_memory 0x40021018 32 1] | 0x3D}]
    foreach c $cand { setodr $c 1; setmode $c 0x8 }
    mww 0x40010C0C [expr {[read_memory 0x40010C0C 32 1] | 0xFFE7}]
    mww 0x40010C00 0x88888888; mww 0x40010C04 0x88888888
    sleep 20
    foreach {cs rd} {C8 C11 C11 C8} {
        foreach wr $wcand {
            foreach dc $wcand {
                if {$wr eq $dc} continue
                set a [idread $cs $rd $wr $dc 0x04]
                set b [idread $cs $rd $wr $dc 0x00]
                echo "CS=$cs RD=$rd WR=$wr DC=$dc  04:$a  00:$b"
            }
        }
    }
    echo "WRSCAN_DONE"
}
