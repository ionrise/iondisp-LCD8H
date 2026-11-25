"""Catch a stock KT-LCD8H (MM32F103) right after power-up and halt it before its firmware turns SWD off,
then clear the MindMotion protection word page (0x1FFE0000), keep RDP = 0x5AA5 and mass-erase the flash.

    python tools/catch_halt.py [seconds]        (power-cycle the display, POWER held, while it runs)

Opens the ST-Link once and retries the SWD connection every few milliseconds (OpenOCD needs ~200 ms per
attempt, too slow for the short window after power-up). After the erase the chip has no firmware, so SWD
stays available and `make flash` works (hold POWER: an empty chip does not latch the power).
Then power-cycle once (the cleared protection takes effect only after a power cycle).
Never chip-erase with the MindMotion flash algorithm (pyOCD "erase"): on some chips it also erases the
option bytes and turns read protection on. tools/pyocd_flash.txt only erases the pages it writes.
"""
import sys
import time

from pyocd.probe.stlink.stlink import STLink
from pyocd.probe.stlink.usb import STLinkUSBInterface
from pyocd.utility import conversion as cv

DHCSR, DEMCR = 0xE000EDF0, 0xE000EDFC
KEYR, OPTKEYR, SR, CR, AR = 0x40022004, 0x40022008, 0x4002200C, 0x40022010, 0x40022014


def main():
    secs = float(sys.argv[1]) if len(sys.argv) > 1 else 60.0
    devs = STLinkUSBInterface.get_all_connected_devices()
    if not devs:
        print("no ST-Link")
        return 2
    st = STLink(devs[0])
    st.open()
    try:
        st.set_swd_frequency(1800000)
    except Exception:
        pass

    w32 = lambda a, v: st.write_mem32(a, cv.u32le_list_to_byte_list([v]), 0, 0)
    r32 = lambda a: cv.byte_list_to_u32le_list(st.read_mem32(a, 4, 0, 0))[0]
    w16 = lambda a, v: st.write_mem16(a, cv.u16le_list_to_byte_list([v]), 0, 0)
    r16 = lambda a: cv.byte_list_to_u16le_list(st.read_mem16(a, 2, 0, 0))[0]

    end, n, seen = time.time() + secs, 0, 0
    while time.time() < end:
        n += 1
        try:
            st.enter_debug(STLink.Protocol.SWD)
            seen += 1
            try:
                st.open_ap(0)
            except Exception:
                pass
            w32(DHCSR, 0xA05F0003)                 # C_DEBUGEN | C_HALT
            w32(DEMCR, 0x01000001)                 # halt on reset too
            if r32(DHCSR) & (1 << 17):
                print(f"HALTED after {n} tries ({seen} SWD answers)")
                break
        except Exception:
            try:
                st.enter_idle()
            except Exception:
                pass
    else:
        print(f"not caught: {n} tries, {seen} SWD answers")
        return 1

    def wait():
        for _ in range(2000):
            if not (r32(SR) & 1):
                return
            time.sleep(0.001)
        print("flash busy timeout")

    for name, addr in (("CPUID", 0xE000ED00), ("IDCODE", 0xE0042000), ("OPT", 0x1FFFF800), ("PROT", 0x1FFE0000)):
        try:
            print("%s %08X" % (name, r32(addr)))
        except Exception:
            print("%s (not readable: protected)" % name)
    for a in (KEYR, OPTKEYR):
        w32(a, 0x45670123)
        w32(a, 0xCDEF89AB)
    w32(SR, 0x34)
    w32(CR, 0x220)                                 # OPTWRE | OPTER
    w32(AR, 0x1FFE0000)
    w32(CR, 0x260)                                 # + STRT
    wait()
    w32(CR, 0x200)
    # On some chips erasing the protection page also erases the user option bytes (all FF = read protection
    # on after the next reset). Always write the complete factory pattern back: RDP A5/5A, the rest FF/00.
    w32(SR, 0x34)
    w32(CR, 0x220)
    w32(AR, 0x1FFFF800)
    w32(CR, 0x260)                                 # option erase
    wait()
    w32(CR, 0x210)                                 # OPTPG
    for off, val in ((0, 0x5AA5),) + tuple((o, 0x00FF) for o in range(2, 16, 2)):
        for _ in range(20):
            try:
                w16(0x1FFFF800 + off, val)
                break
            except Exception:
                time.sleep(0.02)
        wait()
    w32(CR, 0x200)
    print("option bytes restored to the factory pattern")
    w32(SR, 0x34)
    w32(CR, 0x204)                                 # MER
    w32(CR, 0x244)
    wait()
    w32(CR, 0x80)                                  # LOCK
    print("SR %08X  -> protection word cleared, flash erased. Power-cycle, then flash." % r32(SR))
    st.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
