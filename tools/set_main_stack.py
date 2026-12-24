#!/usr/bin/env python3
"""Writes the size of the main thread's stack into a 64-bit Mach-O program: set_main_stack.py PROGRAM KB

For tests in a simulator, whose 8 MB hide what ends an app on a telephone. The program must be signed again.
"""

import struct
import sys

MAGIC_64 = 0xFEEDFACF
LC_MAIN = 0x80000028


def main():
    path, size = sys.argv[1], int(sys.argv[2]) * 1024
    program = bytearray(open(path, "rb").read())

    if struct.unpack_from("<I", program)[0] != MAGIC_64:
        sys.exit(f"{path} is not a 64-bit program for one processor")

    at = 32

    for _ in range(struct.unpack_from("<I", program, 16)[0]):
        command, length = struct.unpack_from("<II", program, at)

        if command == LC_MAIN:
            struct.pack_into("<Q", program, at + 16, size)
            open(path, "wb").write(program)
            print(f"{path}: main thread stack {size // 1024} KB")
            return

        at += length

    sys.exit(f"{path} has no LC_MAIN")


if __name__ == "__main__":
    main()
