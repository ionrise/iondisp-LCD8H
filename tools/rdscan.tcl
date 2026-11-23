# Find the TFT RD (and CS) pin: all candidates input pull-up; drive X (and Y) low; see which pins the panel drives.
set base(A) 0x40010800; set base(B) 0x40010C00; set base(C) 0x40011000; set base(D) 0x40011400
set cand {A0 A1 A2 A3 A8 A10 A11 A12 B0 B1 B2 B5 B6 B7 B8 B9 B10 B11 B12 B13 B14 B15 C0 C1 C2 C3 C4 C5 C6 C7 C8 C9 C10 C11 C12 D2}
proc pp {s} { return [list [string index $s 0] [string range $s 1 end]] }
proc setmode {pin mode} {
    global base
    lassign [pp $pin] p i
    set a [expr {$base($p) + ($i >= 8 ? 4 : 0)}]; set sh [expr {($i & 7) * 4}]
    set v [read_memory $a 32 1]; mww $a [expr {($v & ~(0xF << $sh)) | ($mode << $sh)}]
}
proc setodr {pin v} { global base; lassign [pp $pin] p i; mww [expr {$base($p)+0x10}] [expr {$v ? (1<<$i) : (1<<($i+16))}] }
proc snap {} { global base; return [list [read_memory [expr {$base(A)+8}] 32 1] [read_memory [expr {$base(B)+8}] 32 1] [read_memory [expr {$base(C)+8}] 32 1] [read_memory [expr {$base(D)+8}] 32 1]] }
proc diff {a b skip} {
    set out {}
    foreach p {A B C D} x $a y $b {
        set d [expr {$x ^ $y}]
        for {set i 0} {$i < 16} {incr i} { if {($d >> $i) & 1} { set n "$p$i"; if {[lsearch $skip $n] < 0} { lappend out "$n:[expr {($y>>$i)&1}]" } } }
    }
    return $out
}
proc rdscan {pairs} {
    global cand
    halt
    mww 0x40021018 [expr {[read_memory 0x40021018 32 1] | 0x3D}]
    foreach c $cand { setodr $c 1; setmode $c 0x8 }
    sleep 30
    set base0 [snap]
    echo "baseline A/B/C/D IDR: $base0"
    foreach x $cand {
        setodr $x 0; setmode $x 0x3; sleep 2
        set d [diff $base0 [snap] [list $x]]
        if {[llength $d]} { echo "X=$x -> $d" }
        if {$pairs} {
            foreach y $cand {
                if {$y eq $x} continue
                setodr $y 0; setmode $y 0x3; sleep 1
                set d [diff $base0 [snap] [list $x $y]]
                if {[llength $d] >= 3} { echo "X=$x Y=$y -> $d" }
                setodr $y 1; setmode $y 0x8
            }
        }
        setodr $x 1; setmode $x 0x8; sleep 1
    }
    echo "RDSCAN_DONE"
}
