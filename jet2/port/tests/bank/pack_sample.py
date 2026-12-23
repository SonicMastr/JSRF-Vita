"""Writes a bank with tools/jet2shaders/build_bank.py's own packer, of programs that are a GXP header and nothing else,
so that test_bank.cpp can check that the loader reads what the builder writes.

    python3 pack_sample.py <out file>
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / 'tools' / 'jet2shaders'))

import build_bank  # noqa: E402


def program(tag, size=0x52):
    return b'GXP\0' + bytes([1, 4, 0, 0]) + size.to_bytes(4, 'little') + bytes([tag]) + bytes(size - 13)


def entry(name_hash, stage, variant, mask, tag, attributes=(), samplers=(), outputs=build_bank.translate.ALL_OUTPUTS):
    return {'ok': True, 'name': name_hash, 'hash': name_hash, 'stage': stage, 'variant': variant,
            'attribute_mask': mask, 'outputs': outputs, 'compiler_sha256': '11' * 32, 'buffer_bytes': 64,
            'discard': False,
            'depth_write': True, 'samplers': [list(item) for item in samplers],
            'attributes': [['input', 'ATTR%d' % number, 'float4', 4 * index]
                           for index, number in enumerate(attributes)],
            'gxp': program(tag)}


def main():
    entries = [entry('%016x' % identifier, stage, 'fallback', mask, identifier,
                     [n for n in range(16) if mask >> n & 1])
               for identifier, stage, mask, _, _ in build_bank.FALLBACKS]
    entries.append(entry('fedcba9876543210', 'vertex', 'full', 0x020B, 0x10, [0, 3, 9]))
    entries.append(entry('fedcba9876543210', 'vertex', 'outputs', 0x020B, 0x11, [0, 3, 9], outputs=0x605))
    entries.append(entry('0000000000005000', 'pixel', 'noblur', 0, 0x21, (), [('s', 'CUBE', 2), ('t', '2D', 0)],
                         outputs=0x605))
    Path(sys.argv[1]).write_bytes(build_bank.pack(entries))


if __name__ == '__main__':
    main()
