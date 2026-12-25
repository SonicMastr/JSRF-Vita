"""buttons/*.png are the pictures game/button_pictures.h draws, and PrepareGame puts them where that does.

    test_button_files.py <print_buttons>            compares
    test_button_files.py <print_buttons> --write    makes the pictures again, after a change of the header
"""
import re
import struct
import subprocess
import sys
import zlib
from pathlib import Path

REPO = Path(__file__).resolve().parents[4]
NAMES = ['pair.png', 'row.png']   # BUTTON_BORDERS' order
SIGNATURE = b'\x89PNG\r\n\x1a\n'


def drawn(program):
    """The groups as (x, y, width, height, texels)."""
    out, at, groups = subprocess.run([program], check=True, stdout=subprocess.PIPE).stdout, 0, []
    while at < len(out):
        end = out.index(b'\n', at)
        x, y, width, height = map(int, out[at:end].split())
        at = end + 1 + width * height * 3
        groups.append((x, y, width, height, out[end + 1:at]))
    return groups


def chunk(kind, data):
    return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))


def png(width, height, texels):
    rows = b''.join(b'\0' + texels[y * width * 3:(y + 1) * width * 3] for y in range(height))
    head = struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)
    return SIGNATURE + chunk(b'IHDR', head) + chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b'')


def read(path):
    """A picture as png() writes it: width, height, texels."""
    data, at, parts = path.read_bytes(), len(SIGNATURE), {}
    assert data.startswith(SIGNATURE), path
    while at < len(data):
        size, kind = struct.unpack_from('>I4s', data, at)
        parts[kind] = parts.get(kind, b'') + data[at + 8:at + 8 + size]
        at += 12 + size
    width, height, *form = struct.unpack('>IIBBBBB', parts[b'IHDR'])
    assert form == [8, 2, 0, 0, 0], f'{path}: write it with --write, not with another program'
    rows, line = zlib.decompress(parts[b'IDAT']), width * 3 + 1
    assert all(rows[y * line] == 0 for y in range(height)), path
    return width, height, b''.join(rows[y * line + 1:(y + 1) * line] for y in range(height))


groups = drawn(sys.argv[1])
assert len(groups) == len(NAMES)
if '--write' in sys.argv:
    (REPO / 'buttons').mkdir(exist_ok=True)
    for name, (_, _, width, height, texels) in zip(NAMES, groups):
        (REPO / 'buttons' / name).write_bytes(png(width, height, texels))

tool = (REPO / 'tools/prepare_game/src/ButtonPictures.cs').read_text()
placed = [tuple(map(int, found)) for found in re.findall(r'new Picture\("\w+\.png", (\d+), (\d+)\)', tool)]
assert placed == [group[:2] for group in groups], placed
header = (REPO / 'jet2/port/game/button_pictures.h').read_text()
for name in ['HUD_SHEET_KEY', 'HUD_SHEET_SIZE', 'HUD_SHEET_FLAGS']:
    value = re.search(rf'{name} = (\w+);', header).group(1)
    other = re.search(rf'{name} = (\w+);', tool.replace('SheetKey', 'HUD_SHEET_KEY').replace(
        'SheetSize', 'HUD_SHEET_SIZE').replace('SheetFlags', 'HUD_SHEET_FLAGS')).group(1)
    assert int(value, 0) == int(other, 0), name
for name, (_, _, width, height, texels) in zip(NAMES, groups):
    assert read(REPO / 'buttons' / name) == (width, height, texels), f'buttons/{name}: make it again with --write'
print('button pictures: ok')
