source tools/idfull.tcl
proc dat {d} { bus_out $d; lo C9; hi C9 }
proc panel_on {} {
    halt
    mww 0x40010004 0x02000000
    foreach p {C8 C9 C10 C11} { hi $p; setmode $p 3 }
    lo C11
    cmd 0x01; sleep 130
    cmd 0x11; sleep 130
    cmd 0x3A; dat 0x55
    cmd 0x36; dat 0x48
    cmd 0x29; sleep 20
    cmd 0x0A; echo "status: [rd 2]"
}
proc bl {pin v} { setodr $pin $v; setmode $pin 3; echo "$pin = $v" }
