#!/usr/bin/env python3
"""Wrap a PNG image into a single-entry Windows Vista+ ICO file (stdlib only)."""

import struct
import sys
from pathlib import Path


def png_dimensions(data: bytes) -> tuple[int, int]:
    if len(data) < 24 or data[:8] != b"\x89PNG\r\n\x1a\n" or data[12:16] != b"IHDR":
        raise ValueError("Input is not a valid PNG file")
    width, height = struct.unpack(">II", data[16:24])
    return width, height


def main() -> int:
    if len(sys.argv) != 3:
        print(f"Usage: {sys.argv[0]} <input.png> <output.ico>", file=sys.stderr)
        return 2
    src = Path(sys.argv[1])
    dst = Path(sys.argv[2])
    png = src.read_bytes()
    width, height = png_dimensions(png)
    w_byte = 0 if width >= 256 else width
    h_byte = 0 if height >= 256 else height

    # ICONDIR (6 bytes) + ICONDIRENTRY (16 bytes) + raw PNG payload
    header = struct.pack("<HHH", 0, 1, 1)
    entry = struct.pack("<BBBBHHII", w_byte, h_byte, 0, 0, 1, 32, len(png), 22)
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_bytes(header + entry + png)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
