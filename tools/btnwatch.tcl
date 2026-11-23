proc btnwatch {secs} {
    halt
    set last ""
    set t0 [ms]
    while {[ms] - $t0 < $secs*1000} {
        set c [format %04x [expr {[read_memory 0x40011008 32 1] & 0x00C7}]]
        set a [format %04x [expr {[read_memory 0x40010808 32 1] & 0x1F0F}]]
        set s "PC=$c PA=$a"
        if {$s ne $last} { echo "[expr {([ms]-$t0)/100/10.0}]s $s"; set last $s }
        sleep 20
    }
}
