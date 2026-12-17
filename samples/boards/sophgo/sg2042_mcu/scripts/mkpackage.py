#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Build the SG2042 MCU update package.

The package is a raw image of the first 128 KiB of MCU flash. The
original mcu-util tool accepts it for "upgrade" and "upgrade-full".
"""

import argparse
import hashlib
import os
import struct
import sys
import zlib

PACKAGE_SIZE = 0x20000
BOOT_SIZE = 0x2000
EFIT_OFFSET = 0x6000
APP_OFFSET = 0x8000
FWINFO_OFFSET = PACKAGE_SIZE - 128
APP_MAX_SIZE = FWINFO_OFFSET - APP_OFFSET
FW_TYPE = 0x80
MCU_FAMILY = 1
DESC_MAGIC = 0x55434D50


def build(bootloader, app, version, timestamp):
    if len(bootloader) > BOOT_SIZE:
        raise ValueError(f"bootloader is {len(bootloader)} bytes, limit {BOOT_SIZE}")
    if len(app) > APP_MAX_SIZE:
        raise ValueError(f"application is {len(app)} bytes, limit {APP_MAX_SIZE}")
    app = app + b"\xff" * (-len(app) % 4)

    image = bytearray(b"\xff" * PACKAGE_SIZE)
    image[0:len(bootloader)] = bootloader
    efie = struct.pack("<II16sBB", APP_OFFSET, len(app), hashlib.md5(app).digest(), 0, 0)
    efie += b"application".ljust(102, b"\0")
    image[EFIT_OFFSET:EFIT_OFFSET + len(efie)] = efie
    image[APP_OFFSET:APP_OFFSET + len(app)] = app

    desc = struct.pack("<IIII", DESC_MAGIC, len(app), zlib.crc32(app), version)
    desc += struct.pack("<I", zlib.crc32(desc))
    tail = b"MCUF" + struct.pack("<BB2xI", FW_TYPE, MCU_FAMILY, timestamp) + desc
    tail = tail.ljust(112, b"\0")
    md5 = hashlib.md5(bytes(image[:FWINFO_OFFSET])).digest()
    image[FWINFO_OFFSET:] = md5 + tail
    assert len(image) == PACKAGE_SIZE
    return bytes(image)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bootloader", required=True, help="bootloader binary")
    parser.add_argument("--app", required=True, help="application binary linked at 0x08008000")
    parser.add_argument("--version", type=int, required=True, help="firmware version")
    parser.add_argument("--output", required=True, help="package file")
    args = parser.parse_args()

    timestamp = int(os.environ.get("SOURCE_DATE_EPOCH", "0"))
    with open(args.bootloader, "rb") as f:
        bootloader = f.read()
    with open(args.app, "rb") as f:
        app = f.read()
    try:
        package = build(bootloader, app, args.version, timestamp)
    except ValueError as err:
        sys.exit(f"mkpackage: {err}")
    with open(args.output, "wb") as f:
        f.write(package)


if __name__ == "__main__":
    main()
