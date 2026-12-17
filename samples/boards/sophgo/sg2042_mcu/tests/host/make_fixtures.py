#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Create update packages with synthetic applications for the host tests."""

import os
import random
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "scripts"))
import mkpackage  # noqa: E402


def app(seed, size):
    rnd = random.Random(seed)
    body = bytearray(rnd.randbytes(size))
    # Initial stack pointer and a Thumb reset vector inside the image.
    body[0:8] = struct.pack("<II", 0x20018000, 0x08008000 + 0x101)
    return bytes(body)


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    boot = random.Random(1).randbytes(2000)
    fixtures = {
        "a.bin": mkpackage.build(boot, app(2, 60 * 1024 + 12), 9, 0),
        "b.bin": mkpackage.build(boot, app(3, mkpackage.APP_MAX_SIZE), 10, 0),
        "c.bin": mkpackage.build(boot, app(4, 30 * 1024), 11, 0),
    }
    for name, data in fixtures.items():
        with open(os.path.join(out, name), "wb") as f:
            f.write(data)


if __name__ == "__main__":
    main()
