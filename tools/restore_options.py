"""Restore the MM32F103 option bytes to the factory pattern (no read protection):
   0x1FFFF800: RDP A5 / nRDP 5A, USER FF / nUSER 00, Data0/1 FF/00, WRP0..3 FF/00.
Needed after the option page was erased (all FF = read protection on). Power-cycle afterwards
(the unprotect also mass-erases the flash), then flash the firmware again.
    python tools/restore_options.py
"""
import time
from pyocd.probe.stlink.stlink import STLink
from pyocd.probe.stlink.usb import STLinkUSBInterface
from pyocd.utility import conversion as cv

st = STLink(STLinkUSBInterface.get_all_connected_devices()[0]); st.open()
st.set_swd_frequency(1000000)
for _ in range(300):
    try:
        st.enter_debug(STLink.Protocol.SWD)
        try: st.open_ap(0)
        except Exception: pass
        break
    except Exception:
        try: st.enter_idle()
        except Exception: pass
        time.sleep(0.01)
w32 = lambda a, v: st.write_mem32(a, cv.u32le_list_to_byte_list([v]), 0, 0)
r32 = lambda a: cv.byte_list_to_u32le_list(st.read_mem32(a, 4, 0, 0))[0]
w16 = lambda a, v: st.write_mem16(a, cv.u16le_list_to_byte_list([v]), 0, 0)
w32(0xE000EDF0, 0xA05F0003)                                    # halt

def wait():
    for _ in range(5000):
        try:
            if not (r32(0x4002200C) & 1): return True
        except Exception: pass
        time.sleep(0.002)
    return False

print("OBR before %08X (bit1 = read protection)" % r32(0x4002201C))
for a in (0x40022004, 0x40022008):
    w32(a, 0x45670123); w32(a, 0xCDEF89AB)
w32(0x4002200C, 0x34)
w32(0x40022010, 0x220); w32(0x40022014, 0x1FFFF800); w32(0x40022010, 0x260)   # OPTER
print("option erase:", "ok" if wait() else "timeout")
w32(0x40022010, 0x210)                                          # OPTPG
for off, val in ((0, 0x5AA5), (2, 0x00FF), (4, 0x00FF), (6, 0x00FF),
                 (8, 0x00FF), (10, 0x00FF), (12, 0x00FF), (14, 0x00FF)):
    for k in range(20):
        try:
            w16(0x1FFFF800 + off, val); break
        except Exception:
            time.sleep(0.02)
    wait()
w32(0x40022010, 0x80)
print("SR %08X  - now power-cycle the display, then flash again" % r32(0x4002200C))
st.close()
