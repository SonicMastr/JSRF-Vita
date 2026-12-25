"""The program as an installable package, JSRF-Vita.vpk: the eboot, its shader bank, its param.sfo, and the pictures of
its bubble and LiveArea: the builder's own (config.livearea_of), or drawn here (plain bands and a label, nothing of the
game). None of the game's files, but the bank's programs are made from the game's shaders, so a package is never
committed."""
import shutil
import struct
import subprocess
import zlib

# The title ID is four letters and five digits. JSRF00001, 2 and 4 were this repository's earlier programs.
TITLE, TITLE_ID, VERSION = 'JSRF-Vita', 'JSRF00005', '01.00'
FILE = 'JSRF-Vita.vpk'
BANK = 'bank.jet2gxm'   # in the package's root, which the program sees as app0: (gxm/bank_place.h)

# Large memory mode, +109 MiB of main memory (SDK reference, Development Environment guide, "Resource budgets"). It is
# headroom: a retail Vita gives a program 256 MiB without it, and the most the port has used is 193 MiB, 134 of them its
# own blocks (jet2::log_memory_use; 99th Street, and the same within 10 MiB elsewhere).
LARGE_MEMORY = 12

LIVEAREA = """<?xml version="1.0" encoding="utf-8"?>
<livearea style="psmobile" format-ver="01.00" content-rev="1">
    <livearea-background><image>bg.png</image></livearea-background>
    <gate><startup-image>startup.png</startup-image></gate>
</livearea>
"""

# The Vita takes pictures of these sizes only, with a palette: package path, width, height, label.
PICTURES = (('sce_sys/icon0.png', 128, 128, 'JSRF'),
            ('sce_sys/livearea/contents/bg.png', 840, 500, 'JSRF-VITA'),
            ('sce_sys/livearea/contents/startup.png', 280, 158, 'JSRF-VITA'))

PALETTE = ((24, 26, 38), (240, 122, 32), (64, 178, 92), (52, 120, 200), (250, 250, 244))
FIELD, LABEL = 0, 4
BANDS = (1, 2, 3)

LETTERS = {   # five wide, seven high; a row's bits from the left
    'A': (0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11), 'F': (0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10),
    'I': (0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x1F), 'J': (0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C),
    'R': (0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11), 'S': (0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E),
    'T': (0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04), 'V': (0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04),
    '-': (0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00),
}


def pixels(width, height, label):
    """Rows of palette indices: three slanting bands across the lower third, the label above them."""
    band = max(height // 24, 2)
    rows = []
    for y in range(height):
        slanted = [(y * 3 + x - height * 2 - width // 2) // (band * 3) for x in range(width)]
        rows.append(bytearray(BANDS[s] if 0 <= s < len(BANDS) else FIELD for s in slanted))
    columns = len(label) * 6 - 1
    scale = max(1, (width * 3 // 4) // columns)
    left, top = (width - columns * scale) // 2, (height * 3 // 4 - 7 * scale) // 2
    for i, letter in enumerate(label):
        for line, bits in enumerate(LETTERS[letter]):
            for column in range(5):
                if bits >> (4 - column) & 1:
                    x = left + (i * 6 + column) * scale
                    for y in range(top + line * scale, top + (line + 1) * scale):
                        rows[y][x:x + scale] = bytes([LABEL]) * scale
    return rows


def png(rows):
    """The picture as an 8-bit palette PNG."""
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    head = struct.pack('>IIBBBBB', len(rows[0]), len(rows), 8, 3, 0, 0, 0)
    body = b''.join(b'\0' + bytes(row) for row in rows)   # a row begins with its filter: 0, none
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', head) + chunk(b'PLTE', bytes(c for rgb in PALETTE for c in rgb)) +
            chunk(b'IDAT', zlib.compress(body, 9)) + chunk(b'IEND', b''))


def draw_pictures(parts):
    """Draws the icon and the LiveArea into the folder. Returns them as (package path, file)."""
    added = []
    for name, width, height, label in PICTURES:
        path = parts / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(png(pixels(width, height, label)))
        added.append((name, path))
    template = 'sce_sys/livearea/contents/template.xml'
    (parts / template).write_text(LIVEAREA, newline='\n')
    return [*added, (template, parts / template)]


def make(sdk, eboot, bank, out, livearea=None):
    """Writes the package `out` from `eboot`, the shader bank and the pictures in the folder `livearea` (without one,
    the drawn ones), with the parts made here in the folder package/ beside it."""
    parts = out.parent / 'package'
    parts.mkdir(exist_ok=True)
    if livearea is None:
        pictures = draw_pictures(parts)
    else:
        pictures = [(path.relative_to(livearea).as_posix(), path)
                    for path in sorted((livearea / 'sce_sys').rglob('*'))
                    if path.is_file() and path.name != 'param.sfo']   # the package has its own
    sfo = parts / 'param.sfo'
    out.unlink(missing_ok=True)
    subprocess.run([sdk / 'bin' / 'vita-mksfoex', '-s', f'TITLE_ID={TITLE_ID}', '-s', f'APP_VER={VERSION}',
                    '-d', f'ATTRIBUTE2={LARGE_MEMORY}', TITLE, sfo], check=True, stdout=subprocess.DEVNULL)
    subprocess.run([sdk / 'bin' / 'vita-pack-vpk', '-s', sfo, '-b', eboot, '-a', f'{bank}={BANK}',
                    *[part for name, path in pictures for part in ('-a', f'{path}={name}')], out],
                   check=True, stdout=subprocess.DEVNULL)
    return out


def of_build(sdk, eboot, bank, livearea=None):
    """The package of a build, beside its eboot, and the bank there too: app0: is the eboot's folder when it runs by
    itself on a development kit. The program does not draw without its bank, so without one there is no package, and
    none of an earlier build stays. Returns the line for the log."""
    out, beside = eboot.with_name(FILE), eboot.with_name(BANK)
    if bank is None:
        for old in (out, beside):
            old.unlink(missing_ok=True)
        return f'{FILE} is not made: JET2_SHADER_BANK names no shader bank'
    shutil.copyfile(bank, beside)
    return str(make(sdk, eboot, beside, out, livearea))
