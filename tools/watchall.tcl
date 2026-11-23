# Watch IDR of ports A-D for changes without halting the CPU
proc watchall {secs} {
    set last ""; set t0 [ms]
    while {[ms] - $t0 < $secs*1000} {
        set a [expr {[read_memory 0x40010808 32 1] & 0x1DFF}]
        set c [expr {[read_memory 0x40011008 32 1] & 0xF0FF}]
        set d [expr {[read_memory 0x40011408 32 1] & 0x0004}]
        set s [format "PA=%04x PC=%04x PD=%04x" $a $c $d]
        if {$s ne $last} { echo "[expr {([ms]-$t0)/100/10.0}]s $s"; set last $s }
        sleep 10
    }
    echo "WATCH_DONE"
}
