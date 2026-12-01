"""Update the display firmware over the cable's TX/RX wires (UART bootloader, src/bootshare.h).

    python tools/uart_flash.py COM5 [build/lcd8h.bin] [--baud 115200]

Wiring (USB-UART adapter, 3.3 V or 5 V logic): adapter TX -> display RX (controller TX wire),
adapter RX -> display TX, GND -> GND. The display needs its own supply on the cable's V+ (battery
voltage, or a bench supply) - the adapter's 5 V can't power it. Don't connect the controller at
the same time.

The running firmware reboots into the bootloader when it receives the "IONBOOT" sequence. If that
doesn't work (old or broken firmware): switch the display off, hold UP and press POWER.
Needs pyserial (pip install pyserial).
"""
import argparse
import struct
import sys
import time

import serial

ENTER = b"\x7eIONBOOT"
CMD_INFO, CMD_BAUD, CMD_ERASE, CMD_WRITE, CMD_CHECK, CMD_RUN = 1, 2, 3, 4, 5, 6
STATUS = {0: "OK", 1: "unknown command", 2: "bad argument", 3: "flash error", 4: "verify failed"}
CHUNK = 256


def crc16(data):
    c = 0xFFFF
    for b in data:
        c ^= b << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) & 0xFFFF if c & 0x8000 else (c << 1) & 0xFFFF
    return c


def crc32(data):
    import zlib
    return zlib.crc32(data) & 0xFFFFFFFF


class Link:
    def __init__(self, port):
        self.s = serial.Serial(port, 9600, timeout=0)
        self.rx = b""

    def baud(self, b):
        self.s.baudrate = b

    def send(self, cmd, payload=b""):
        body = bytes([cmd]) + struct.pack("<H", len(payload)) + payload
        self.s.reset_input_buffer()
        self.rx = b""
        self.s.write(b"\xa5" + body + struct.pack("<H", crc16(body)))

    def recv(self, timeout):
        end = time.time() + timeout
        while time.time() < end:
            self.rx += self.s.read(512)
            while True:
                i = self.rx.find(b"\x5a")
                if i < 0:
                    self.rx = b""
                    break
                self.rx = self.rx[i:]
                if len(self.rx) < 4:
                    break
                n = self.rx[2] | self.rx[3] << 8
                if n > 64:                         # not a reply header: skip this byte
                    self.rx = self.rx[1:]
                    continue
                if len(self.rx) < 6 + n:
                    break
                frame, self.rx = self.rx[:6 + n], self.rx[6 + n:]
                if crc16(frame[1:4 + n]) == (frame[4 + n] | frame[5 + n] << 8):
                    return frame[1], frame[4:4 + n]
                self.rx = frame[1:] + self.rx
            time.sleep(0.002)
        return None

    def call(self, cmd, payload=b"", timeout=None, tries=4):
        if timeout is None:
            timeout = 0.25 + (len(payload) + 16) * 10 / self.s.baudrate * 2
        for _ in range(tries):
            self.send(cmd, payload)
            r = self.recv(timeout)
            if r:
                return r
        return None


def info(link, tries=1):
    r = link.call(CMD_INFO, timeout=0.35, tries=tries)
    if not r or r[0] != 0 or len(r[1]) < 13:
        return None
    d = r[1]
    return {"boot": d[0], "chip": "AT32" if d[1] else "MM32", "page": d[2] | d[3] << 8,
            "start": struct.unpack_from("<I", d, 4)[0], "max": struct.unpack_from("<I", d, 8)[0],
            "app_ok": d[12], "ver": d[13:36].split(b"\0")[0].decode(errors="replace")}


def enter_bootloader(link, secs):
    end, hint = time.time() + secs, time.time() + 6
    print(f"looking for the bootloader (up to {secs:.0f} s) ...", flush=True)
    while time.time() < end:
        i = info(link)
        if i:
            return i
        for b in (9600, 1200):                    # KT / IONRISE run at 9600, Bafang at 1200
            link.baud(b)
            link.s.write(ENTER * 2)
            link.s.flush()
            time.sleep(len(ENTER) * 2 * 10 / b + 0.02)
        link.baud(9600)
        time.sleep(0.6)                          # reboot + screen init
        if hint and time.time() > hint:
            print("  no answer yet: switch the display off, hold UP and press POWER", flush=True)
            hint = None
    return None


def switch_baud(link, want):
    for b in [want] + [x for x in (57600, 38400, 19200) if x < want]:
        r = link.call(CMD_BAUD, struct.pack("<I", b), tries=2)
        if not r or r[0] != 0:
            continue
        time.sleep(0.05)
        link.baud(b)
        if info(link, tries=3):
            return b
        link.baud(9600)
        time.sleep(1.7)                          # the bootloader falls back to 9600 by itself
        if not info(link, tries=3):
            sys.exit("lost the bootloader after a speed change")
    return 9600


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("port")
    ap.add_argument("image", nargs="?", default="build/lcd8h.bin")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--wait", type=float, default=60)
    a = ap.parse_args()

    img = open(a.image, "rb").read()
    magic, end = struct.unpack_from("<II", img, 0x140)
    if magic != 0x50504149 or end - 0x08002000 != len(img) - 4 or crc32(img[:-4]) != struct.unpack("<I", img[-4:])[0]:
        sys.exit(f"{a.image} is not an application image with a CRC trailer (build/lcd8h.bin, not lcd8h_full.bin)")
    new_ver = img[0x148:0x160].split(b"\0")[0].decode(errors="replace")

    link = Link(a.port)
    i = enter_bootloader(link, a.wait)
    if not i:
        sys.exit("no bootloader found - check the wiring (TX<->RX crossed, GND) and the display's supply")
    print(f"bootloader v{i['boot']} on {i['chip']}, installed firmware: {i['ver'] if i['app_ok'] else 'none / invalid'}")
    if len(img) > i["max"]:
        sys.exit(f"image {len(img)} B > application area {i['max']} B")

    b = switch_baud(link, a.baud) if a.baud != 9600 else 9600
    print(f"link {b} baud, writing {new_ver} ({len(img)} B)")

    r = link.call(CMD_ERASE, struct.pack("<II", 0, len(img)), timeout=30, tries=2)
    if not r or r[0]:
        sys.exit(f"erase failed: {STATUS.get(r[0], r[0]) if r else 'no answer'}")
    t0 = time.time()
    img_w = img + b"\xff" * (len(img) & 1)
    for off in range(0, len(img_w), CHUNK):
        part = img_w[off:off + CHUNK]
        r = link.call(CMD_WRITE, struct.pack("<I", off) + part, tries=5)
        if not r or r[0]:
            sys.exit(f"write at {off:#x} failed: {STATUS.get(r[0], r[0]) if r else 'no answer'}")
        if off // CHUNK % 16 == 0 or off + CHUNK >= len(img_w):
            done = min(off + CHUNK, len(img))
            print(f"\r  {done // 1024:4d} / {len(img) // 1024} KB  {time.time() - t0:5.1f} s", end="", flush=True)
    print()

    r = link.call(CMD_CHECK, timeout=2)
    if not r or r[0]:
        sys.exit("check: no answer")
    ok, crc, hend = r[1][0], *struct.unpack_from("<II", r[1], 1)
    want = struct.unpack("<I", img[-4:])[0]
    if ok and crc == want:
        print(f"verified: CRC {crc:08X}")
    elif i["chip"] == "AT32":
        print("written (the AT32 shows the new flash only after a power cycle: the bootloader checks the CRC "
              "at the next switch-on and stays in update mode if it doesn't match)")
    else:
        sys.exit(f"VERIFY FAILED: CRC {crc:08X}, expected {want:08X} - run the update again")

    link.call(CMD_RUN, timeout=1, tries=1)
    if i["chip"] == "AT32":
        print("DONE - the display switches off: switch it on again to start the new firmware")
    else:
        print("DONE - the display restarts with the new firmware")


if __name__ == "__main__":
    main()
