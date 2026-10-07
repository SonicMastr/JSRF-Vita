"""Writes the smoke app's placeholder LiveArea images (spec M13 section 3, M15): plain colour fields with a simple
pattern and no game art (AGENTS rule 3), so no image is committed and the VPK's sce_sys folder is generated at build
time. The Vita wants 8-bit palette PNGs at fixed sizes (VitaSDK's pretty_livearea sample uses the same): icon0.png
128x128, and in livearea/contents bg.png 840x500 and startup.png 280x158.

    python3 make_placeholder_art.py <output folder>

writes <output folder>/icon0.png, bg.png and startup.png. Only the standard library is used.
"""
import struct
import sys
import zlib
from pathlib import Path

# The palette: a dark blue field, a lighter blue stripe and a white border.
PALETTE = [(16, 24, 64), (48, 96, 160), (240, 240, 240)]


def chunk(kind, data):
    body = kind + data
    return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)


def pixel(x, y, width, height):
    """The palette index at (x, y): a border two pixels wide, diagonal stripes inside."""
    if x < 2 or y < 2 or x >= width - 2 or y >= height - 2:
        return 2
    return 1 if (x + y) // 16 % 2 == 0 else 0


def write_png(path, width, height):
    rows = bytearray()
    for y in range(height):
        rows.append(0)  # filter type 0 (none) for every row
        rows.extend(pixel(x, y, width, height) for x in range(width))
    header = struct.pack(">IIBBBBB", width, height, 8, 3, 0, 0, 0)  # 8-bit depth, colour type 3 (palette)
    palette = b"".join(struct.pack("BBB", *rgb) for rgb in PALETTE)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"PLTE", palette)
    png += chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + chunk(b"IEND", b"")
    path.write_bytes(png)


def main():
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    write_png(out / "icon0.png", 128, 128)
    write_png(out / "bg.png", 840, 500)
    write_png(out / "startup.png", 280, 158)


if __name__ == "__main__":
    main()
