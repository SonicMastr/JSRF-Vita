"""Writes the smoke app's placeholder LiveArea images (spec M13 section 3, M15): plain colour fields with a simple
pattern and no game art (AGENTS rule 3), so no image is committed and the VPK's sce_sys folder is generated at build
time. The Vita wants 8-bit palette PNGs at fixed sizes (VitaSDK's pretty_livearea sample uses the same): icon0.png
128x128, and in livearea/contents bg.png 840x500 and startup.png 280x158.

    python3 make_placeholder_art.py <output folder> [label]

writes <output folder>/icon0.png, bg.png and startup.png. Only the standard library is used.
"""
import struct
import sys
import zlib
from pathlib import Path

# The palette: a dark blue field, a lighter blue stripe and a white border.
PALETTE = [(16, 24, 64), (48, 96, 160), (240, 240, 240)]

# A small original bitmap alphabet for the two placeholder labels; no font or game assets are needed.
FONT = {
    " ": ["00000"] * 7,
    "A": ["01110", "10001", "10001", "11111", "10001", "10001", "10001"],
    "E": ["11111", "10000", "10000", "11110", "10000", "10000", "11111"],
    "F": ["11111", "10000", "10000", "11110", "10000", "10000", "10000"],
    "I": ["11111", "00100", "00100", "00100", "00100", "00100", "11111"],
    "J": ["00111", "00010", "00010", "00010", "00010", "10010", "01100"],
    "K": ["10001", "10010", "10100", "11000", "10100", "10010", "10001"],
    "M": ["10001", "11011", "10101", "10101", "10001", "10001", "10001"],
    "N": ["10001", "11001", "10101", "10011", "10001", "10001", "10001"],
    "O": ["01110", "10001", "10001", "10001", "10001", "10001", "01110"],
    "R": ["11110", "10001", "10001", "11110", "10100", "10010", "10001"],
    "S": ["01111", "10000", "10000", "01110", "00001", "00001", "11110"],
    "T": ["11111", "00100", "00100", "00100", "00100", "00100", "00100"],
    "V": ["10001", "10001", "10001", "10001", "10001", "01010", "00100"],
}


def chunk(kind, data):
    body = kind + data
    return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)


def pixel(x, y, width, height):
    """The palette index at (x, y): a border two pixels wide, diagonal stripes inside."""
    if x < 2 or y < 2 or x >= width - 2 or y >= height - 2:
        return 2
    return 1 if (x + y) // 16 % 2 == 0 else 0


def write_png(path, width, height, label):
    text_width = len(label) * 6 - 1
    scale = max(1, min(4, (width - 16) // text_width))
    left = (width - text_width * scale) // 2
    top = (height - 7 * scale) // 2
    rows = bytearray()
    for y in range(height):
        rows.append(0)  # filter type 0 (none) for every row
        for x in range(width):
            color = pixel(x, y, width, height)
            if top - scale <= y < top + 8 * scale and 2 <= x < width - 2:
                color = 0
            if left <= x < left + text_width * scale and top <= y < top + 7 * scale:
                column = (x - left) // scale
                glyph = FONT[label[column // 6]]
                if column % 6 < 5 and glyph[(y - top) // scale][column % 6] == "1":
                    color = 2
            rows.append(color)
    header = struct.pack(">IIBBBBB", width, height, 8, 3, 0, 0, 0)  # 8-bit depth, colour type 3 (palette)
    palette = b"".join(struct.pack("BBB", *rgb) for rgb in PALETTE)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"PLTE", palette)
    png += chunk(b"tEXt", b"Title\0" + label.encode("ascii"))
    png += chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + chunk(b"IEND", b"")
    path.write_bytes(png)


def main():
    out = Path(sys.argv[1])
    label = sys.argv[2].upper() if len(sys.argv) > 2 else "JSRF SMOKE"
    if not label or len(label) > 18 or any(letter not in FONT for letter in label):
        raise ValueError("label must be 1-18 characters from the placeholder alphabet")
    out.mkdir(parents=True, exist_ok=True)
    write_png(out / "icon0.png", 128, 128, label)
    write_png(out / "bg.png", 840, 500, label)
    write_png(out / "startup.png", 280, 158, label)


if __name__ == "__main__":
    main()
