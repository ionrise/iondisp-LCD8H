"""Flash build/lcd8h_full.bin (bootloader + application) over SWD without a vendor flash algorithm, for both chips seen in KT-LCD8H
displays (MM32F103 and the Cortex-M4 one, see src/mm32f103.h). Both have the STM32F1-style FLASH block.

    python tools/swd_flash.py [seconds] [bin]       (switch the display on, POWER held, while it runs)

Retries the SWD connection every few milliseconds and halts the core right after power-up, before a
broken or half-erased firmware can get in the way. Then erases only the pages it writes (never a chip
erase, never the option bytes), programs through a small RAM routine (the Cortex-M4 chip corrupts
back-to-back debugger writes into busy flash), verifies and resets.
On the Cortex-M4 chip the CPU runs from a copy of the flash made at power-up: a new image only runs
after a real power cut (unplug the ST-Link too, its 3.3 V pin keeps the chip alive), and a read-back
before that may show the copy rather than the flash. Read the flash back after the power cut to be sure.
"""
import sys
import time

from pyocd.probe.stlink.stlink import STLink
from pyocd.probe.stlink.usb import STLinkUSBInterface
from pyocd.utility import conversion as cv

DHCSR, DEMCR, AIRCR, CPUID = 0xE000EDF0, 0xE000EDFC, 0xE000ED0C, 0xE000ED00
KEYR, SR, CR, AR = 0x40022004, 0x4002200C, 0x40022010, 0x40022014
BASE, PAGE, CHUNK = 0x08000000, 0x400, 0x2000
DCRSR, DCRDR = 0xE000EDF4, 0xE000EDF8
# tools/loader/ramprog.c built with tools/loader/loader.ld (programs one chunk from RAM, BSY wait per halfword)
RAMPROG = bytes.fromhex("4ff00052d2f8003fd2f8040f34221f4980b5ca60012200240a614ff6ff771a464ff0140cc3f1005503eb400005f58055824213d1002215490a61c3f1005101f5805183421ad14ff00053c3f8084fc3f80c2f0f4ac3f8102f00befde7ae5abe420ad01680ce68f607fcd4ce6816f0140f1cbf0134c1f80cc00232d9e71d88ce5aadb2ae4218bf01320233dae7002002400df00d60")
PARAMS, BUF = 0x20000F00, 0x20001000


def say(*a):
    print(*a, flush=True)


def main():
    secs = float(sys.argv[1]) if len(sys.argv) > 1 else 30.0
    path = sys.argv[2] if len(sys.argv) > 2 else "build/lcd8h_full.bin"
    img = open(path, "rb").read()
    img += b"\xff" * (-len(img) % 4)
    devs = STLinkUSBInterface.get_all_connected_devices()
    if not devs:
        say("no ST-Link on USB")
        return 2
    st = STLink(devs[0])
    st.open()
    st.set_swd_frequency(1000000)
    w32 = lambda a, v: st.write_mem32(a, cv.u32le_list_to_byte_list([v]), 0, 0)
    r32 = lambda a: cv.byte_list_to_u32le_list(st.read_mem32(a, 4, 0, 0))[0]

    say(f"waiting for the display (up to {secs:.0f} s): switch it on and hold POWER ...")
    end, n, last = time.time() + secs, 0, 0
    while True:
        if time.time() > end:
            say(f"not caught: {n} tries")
            return 1
        n += 1
        try:
            st.enter_debug(STLink.Protocol.SWD)
            try:
                st.open_ap(0)
            except Exception:
                pass
            w32(DHCSR, 0xA05F0003)                 # debug on + halt
            if r32(DHCSR) & (1 << 17):
                break
        except Exception:
            try:
                st.enter_idle()
            except Exception:
                pass
        if time.time() - last > 2:
            last = time.time()
            say(f"  ... {int(end - time.time())} s left, {n} tries")
    say(f"HALTED after {n} tries. CPUID {r32(CPUID):08X}")

    def wait(what):
        for _ in range(5000):
            s = r32(SR)
            if not (s & 1):
                if s & 0x14:
                    raise RuntimeError(f"{what}: flash error SR={s:08X}")
                return
            time.sleep(0.0005)
        raise RuntimeError(f"{what}: flash busy timeout")

    w32(0x40021004, 0)                             # run from HSI, PLL settings don't matter
    w32(0xE0042004, 0x100)                         # freeze the watchdog while halted (STM32 location)
    w32(0x40003000, 0x5555); w32(0x40003004, 6); w32(0x40003008, 0xFFF); w32(0x40003000, 0xAAAA)
    w32(KEYR, 0x45670123); w32(KEYR, 0xCDEF89AB)

    t0 = time.time()
    for a in range(BASE, BASE + len(img), PAGE):
        w32(SR, 0x34); w32(CR, 0x2); w32(AR, a); w32(CR, 0x42)
        wait(f"erase {a:08X}")
    w32(CR, 0)
    say(f"erased {len(img) // 1024 + 1} KB in {time.time() - t0:.1f} s")

    def wbytes(a, data):
        data = bytes(data) + bytes([0xFF]) * (-len(data) % 4)
        st.write_mem32(a, list(data), 0, 0)

    def wreg(sel, val):
        w32(DCRDR, val)
        w32(DCRSR, sel | (1 << 16))
        for _ in range(100):
            if r32(DHCSR) & (1 << 16):
                return
        raise RuntimeError("core register write timeout")

    wbytes(0x20000000, RAMPROG)
    t0 = time.time()
    for off in range(0, len(img), CHUNK):
        part = img[off:off + CHUNK]
        wbytes(BUF, part)
        for i, v in enumerate((BASE + off, len(part) // 2, 0, 0, 0)):
            w32(PARAMS + 4 * i, v)
        wreg(13, 0x20004000)                       # SP
        wreg(15, 0x20000000)                       # PC
        wreg(16, 0x01000000)                       # xPSR: Thumb
        wreg(20, 1)                                # PRIMASK: no interrupts
        w32(DHCSR, 0xA05F0001)                     # run until the BKPT
        for _ in range(2000):
            if r32(DHCSR) & (1 << 17) and r32(PARAMS + 16) == 0x600DF00D:
                break
            time.sleep(0.002)
        else:
            raise RuntimeError(f"RAM programmer did not finish at {BASE + off:08X}")
        err, mis = r32(PARAMS + 8), r32(PARAMS + 12)
        if err or mis:
            raise RuntimeError(f"program {BASE + off:08X}: {err} errors, {mis} mismatches")
        say(f"  programmed {(off + len(part)) // 1024} / {len(img) // 1024} KB")
    w32(CR, 0x80)                                  # LOCK
    say(f"programmed in {time.time() - t0:.1f} s, verifying ...")

    for off in range(0, len(img), CHUNK):
        got = bytes(st.read_mem32(BASE + off, min(CHUNK, len(img) - off), 0, 0))
        if got != img[off:off + CHUNK]:
            bad = next(i for i in range(len(got)) if got[i] != img[off + i])
            say(f"VERIFY FAILED at {BASE + off + bad:08X}")
            return 3
    say(f"verified {len(img)} bytes OK. Resetting (keep holding POWER) ...")
    w32(DEMCR, 0)
    w32(DHCSR, 0xA05F0000)
    try:
        w32(AIRCR, 0x05FA0004)
    except Exception:
        pass
    st.close()
    say("DONE")
    return 0


if __name__ == "__main__":
    sys.exit(main())
