# drive a list of pins (e.g. {A0 A1 C3}) as push-pull outputs to a level, CPU keeps running
source tools/rdscan.tcl
proc pins_out {lst lvl} {
    mww 0x40021018 [expr {[read_memory 0x40021018 32 1] | 0x3D}]
    foreach p $lst { setodr $p $lvl; setmode $p 3 }
    echo "set $lst = $lvl"
}
proc pins_in {lst} { foreach p $lst { setmode $p 4 } ; echo "released $lst" }
