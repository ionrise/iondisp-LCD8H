"""Build the flash images (layout in src/bootshare.h).

    python tools/mkimage.py app  build/lcd8h.raw  build/lcd8h.bin        application + CRC-32 trailer
    python tools/mkimage.py full build/boot.bin   build/lcd8h.bin  build/lcd8h_full.bin
                                                                        bootloader + application, for SWD
"""
import struct
import sys
import zlib

BOOT_SIZE, APP_START, APP_MAX, HDR_OFF, APP_MAGIC = 0x2000, 0x08002000, 116 * 1024, 0x140, 0x50504149


def app(raw_path, out_path):
    img = open(raw_path, "rb").read()
    magic, end = struct.unpack_from("<II", img, HDR_OFF)
    if magic != APP_MAGIC:
        sys.exit(f"{raw_path}: no application header at +0x{HDR_OFF:X}")
    if end - APP_START != len(img):
        sys.exit(f"{raw_path}: header end 0x{end:08X} but the image is {len(img)} bytes")
    out = img + struct.pack("<I", zlib.crc32(img) & 0xFFFFFFFF)
    if len(out) > APP_MAX:
        sys.exit(f"{raw_path}: {len(out)} bytes, the application area is {APP_MAX}")
    open(out_path, "wb").write(out)
    print(f"{out_path}: {len(out)} bytes ({100 * len(out) // APP_MAX} % of {APP_MAX // 1024} KB), "
          f"crc {zlib.crc32(img) & 0xFFFFFFFF:08X}")


def full(boot_path, app_path, out_path):
    boot, img = open(boot_path, "rb").read(), open(app_path, "rb").read()
    if len(boot) > BOOT_SIZE:
        sys.exit(f"{boot_path}: {len(boot)} bytes, the bootloader area is {BOOT_SIZE}")
    open(out_path, "wb").write(boot + b"\xff" * (BOOT_SIZE - len(boot)) + img)
    print(f"{out_path}: bootloader {len(boot)} B + application {len(img)} B")


if __name__ == "__main__":
    {"app": lambda a: app(*a), "full": lambda a: full(*a)}[sys.argv[1]](sys.argv[2:])
