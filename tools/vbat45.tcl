source tools/vbat67.tcl
proc vbat5 {} {
    halt
    mww 0x40021018 [expr {[read_memory 0x40021018 32 1] | 0x200}]
    mww 0x40012404 0x1C71
    echo "ch5 (PA5): [rdch 5]"
    resume
}
proc vbat4 {} {
    halt
    mww 0x40021018 [expr {[read_memory 0x40021018 32 1] | 0x200}]
    mww 0x40012404 0x1C71
    echo "ch4 (PA4): [rdch 4]"
    resume
}
