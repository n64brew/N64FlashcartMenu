#!/usr/bin/env python3
"""Create SummerCart64 hardware-test fixtures."""

import argparse
from pathlib import Path

MIB = 1024 * 1024
PATTERN = bytes((i * 29 + (i >> 8) * 17 + 0x53) & 0xFF for i in range(65536))


def write_fixture(path, size, *, rom=False, byteswap=False, variant=0):
    with path.open("wb") as output:
        for offset in range(0, size, len(PATTERN)):
            block = bytearray(PATTERN[: min(len(PATTERN), size - offset)])
            if rom:
                if offset == 0:
                    block[:4] = bytes.fromhex("80371240")
                    block[4:8] = (0).to_bytes(4, "big")
                else:
                    block[:4] = offset.to_bytes(4, "big")
                if variant:
                    for index in range(8, len(block)):
                        block[index] ^= variant & 0xFF
            if byteswap:
                block[::2], block[1::2] = block[1::2], block[::2]
            output.write(block)
    print(f"{path}: {size} bytes")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    args.directory.mkdir(parents=True, exist_ok=True)
    write_fixture(args.directory / "load.z64", 8 * MIB, rom=True)
    write_fixture(args.directory / "load.v64", 8 * MIB, rom=True, byteswap=True, variant=0x5C)
    write_fixture(args.directory / "load-offset.bin", MIB + 512)
    (args.directory / "save.srm").write_bytes(bytes([0xA5]) * 32768)


if __name__ == "__main__":
    main()
