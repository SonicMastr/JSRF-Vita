#!/usr/bin/env python3
"""Compares two 32-bit top-down BMPs written by the port's --shot-frames.

    python -I tools/jet2shaders/shot_diff.py <a.bmp> <b.bmp> [<difference.bmp>]

Prints the number of differing pixels, the largest difference of one channel and the box around them; exit code 1 when
they differ. The difference image is black where equal and shows each differing pixel's difference, times 16. Pictures
of the game stay outside the repository (AGENTS rule 3).
"""
import struct
import sys


def read(path):
    with open(path, 'rb') as stream:
        data = stream.read()
    offset = struct.unpack_from('<I', data, 10)[0]
    width, height = struct.unpack_from('<ii', data, 18)
    if data[:2] != b'BM' or struct.unpack_from('<H', data, 28)[0] != 32 or height >= 0:
        raise SystemExit('%s: not a 32-bit top-down BMP' % path)
    return width, -height, data[offset:offset + width * -height * 4]


def difference(a, b):
    """(differing pixels, largest channel difference, box or None, pixels of the difference image)."""
    width, height, first = a
    second = b[2]
    count, largest, box = 0, 0, None
    out = bytearray(len(first))
    out[3::4] = b'\xff' * (width * height)
    for y in range(height):
        row = slice(y * width * 4, (y + 1) * width * 4)
        if first[row] == second[row]:
            continue
        for x in range(width):
            at = (y * width + x) * 4
            deltas = [abs(first[at + c] - second[at + c]) for c in range(3)]
            worst = max(deltas)
            if not worst:
                continue
            count += 1
            largest = max(largest, worst)
            box = (x, y, x, y) if box is None else (min(box[0], x), box[1], max(box[2], x), y)
            out[at:at + 3] = bytes(min(255, d * 16) for d in deltas)
    return count, largest, box, bytes(out)


def main(arguments):
    if len(arguments) not in (2, 3):
        raise SystemExit(__doc__)
    a, b = read(arguments[0]), read(arguments[1])
    if a[:2] != b[:2]:
        raise SystemExit('the pictures differ in size')
    count, largest, box, pixels = difference(a, b)
    print('%d of %d pixels differ, largest channel difference %d%s'
          % (count, a[0] * a[1], largest, ', inside x %d..%d y %d..%d' % (box[0], box[2], box[1], box[3]) if box else ''))
    if len(arguments) == 3:
        with open(arguments[0], 'rb') as stream:
            header = stream.read(54)
        with open(arguments[2], 'wb') as stream:
            stream.write(header + pixels)
    return 1 if count else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
