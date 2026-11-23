source tools/wrscan.tcl
proc wrtest {} {
    global cand
    halt
    foreach c $cand { setodr $c 1; setmode $c 0x8 }
    mww 0x40010C0C [expr {[read_memory 0x40010C0C 32 1] | 0xFFE7}]
    mww 0x40010C00 0x88888888; mww 0x40010C04 0x88888888
    sleep 20
    for {set i 0} {$i < 3} {incr i} {
        echo "try$i 04: [idread C11 C8 C9 C10 0x04]  00: [idread C11 C8 C9 C10 0x00]  swapWRDC 04: [idread C11 C8 C10 C9 0x04]"
    }
    # raw RD/CS drive test
    setodr C11 0; setmode C11 3; setodr C8 0; setmode C8 3; sleep 2
    echo "raw CS+RD low PB: [format %04x [read_memory 0x40010C08 32 1]]"
    setodr C8 1; sleep 1
    echo "raw CS low RD high PB: [format %04x [read_memory 0x40010C08 32 1]]"
    setodr C11 1; setmode C11 8; setmode C8 8
}
