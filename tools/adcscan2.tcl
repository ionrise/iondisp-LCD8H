proc conv {ch} { mww 0x4001240C [expr {1<<$ch}]; mww 0x40012414 1; mww 0x40012408 0x100; sleep 3; return [expr {[read_memory 0x40012400 32 1] & 0xFFF}] }
proc adcscan2 {} {
    halt
    mww 0x40021018 [expr {[read_memory 0x40021018 32 1] | 0x23D}]
    set saveA [read_memory 0x40010800 32 1]; set saveB [read_memory 0x40010C00 32 1]; set saveC [read_memory 0x40011000 32 1]
    mww 0x40012404 0x31
    foreach {lvl odr} {LOW 0 HIGH 1} {
        # precharge: input pull on PA0-3,PB0-1,PC0-5 then analog
        set oa [read_memory 0x4001080C 32 1]; set ob [read_memory 0x40010C0C 32 1]; set oc [read_memory 0x4001100C 32 1]
        if {$odr} { mww 0x4001080C [expr {$oa|0x0F}]; mww 0x40010C0C [expr {$ob|0x3}]; mww 0x4001100C [expr {$oc|0x38}] } else { mww 0x4001080C [expr {$oa&~0x0F}]; mww 0x40010C0C [expr {$ob&~0x3}]; mww 0x4001100C [expr {$oc&~0x38}] }
        mww 0x40010800 [expr {($saveA & ~0xFFFF) | 0x8888}]
        mww 0x40010C00 [expr {($saveB & ~0xFF) | 0x88}]
        mww 0x40011000 [expr {($saveC & ~0xFFF000) | 0x888000}]
        sleep 30
        mww 0x40010800 [expr {$saveA & ~0xFFFFFFFF}]
        mww 0x40010C00 [expr {$saveB & ~0xFF}]
        mww 0x40011000 [expr {$saveC & ~0xFFF000}]
        sleep 50
        set r {}
        foreach ch {0 1 2 3 7 8 9 13 14 15} { lappend r "ch$ch=[conv $ch]" }
        echo "precharge $lvl: $r"
    }
    mww 0x40010800 $saveA; mww 0x40010C00 $saveB; mww 0x40011000 $saveC
}
