source tools/idfull.tcl
proc st {} { cmd 0x0A; return [lindex [rd 2] 1] }
proc rstscan {} {
    halt
    mww 0x40010004 0x02000000
    foreach p {C8 C9 C10 C11} { hi $p; setmode $p 3 }
    lo C11
    foreach p {C12 D2 A8 A11 A12 C3 C4 C5 A0 A1 A2 A3 A10 C6 C7 C0 C1 C2} {
        cmd 0x11; sleep 130
        set s1 [st]
        setodr $p 0; setmode $p 3; sleep 20; setodr $p 1; sleep 130; setmode $p 8
        set s2 [st]
        echo "pin $p: after sleep-out $s1, after pulse $s2"
    }
    hi C11
}
