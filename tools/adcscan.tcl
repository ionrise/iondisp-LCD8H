proc adcscan {} {
    halt
    mww 0x40021018 [expr {[read_memory 0x40021018 32 1] | 0x23D}]   ;# GPIOA-D, AFIO, ADC1
    # analog mode on PA0-7, PB0-1, PC0-5 (temporarily)
    set saveA [read_memory 0x40010800 32 1]; set saveB [read_memory 0x40010C00 32 1]; set saveC [read_memory 0x40011000 32 1]
    mww 0x40010800 0x00000000
    mww 0x40010C00 [expr {$saveB & ~0xFF}]
    mww 0x40011000 [expr {$saveC & ~0xFFFFFF}]
    mww 0x40012404 0x31            ;# ADCFG: ADEN, prescaler
    set out {}
    for {set ch 0} {$ch < 16} {incr ch} {
        mww 0x4001240C [expr {1<<$ch}]
        mww 0x40012414 1
        mww 0x40012408 0x100
        sleep 5
        set d [read_memory 0x40012400 32 1]
        lappend out [format "ch%d=0x%08x" $ch $d]
    }
    echo "ADC: $out"
    echo "ADCFG/ADCR/ADCHS/ADSTA: [read_memory 0x40012404 32 4]"
    echo "ADDR0-15: [read_memory 0x40012418 32 16]"
    mww 0x40010800 $saveA; mww 0x40010C00 $saveB; mww 0x40011000 $saveC
}
