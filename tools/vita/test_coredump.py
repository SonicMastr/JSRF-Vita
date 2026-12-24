"""Tests of coredump.py on streams written here.

Usage: python3 -m unittest discover -s tools/vita -p 'test_*.py'
"""
import gzip
import struct
import tempfile
import unittest
import zlib
from pathlib import Path

from coredump import read_dump

# Words that compress to Huffman codes, so that the damage below is in coded data as in a real dump.
CONTENT = b''.join(struct.pack('<I', number) for number in range(200_000))


def damaged_stream(content):
    """A gzip stream of content, whole up to there, then a block of a type deflate does not have (bits 11)."""
    packer = zlib.compressobj(9, zlib.DEFLATED, 16 + zlib.MAX_WBITS)
    return packer.compress(content) + packer.flush(zlib.Z_FULL_FLUSH) + b'\x07' + bytes(100)


class ReadDump(unittest.TestCase):
    def read(self, raw):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'core.psp2dmp'
            path.write_bytes(raw)
            return read_dump(path)

    def test_a_whole_stream_and_a_plain_file_are_read_to_their_end(self):
        self.assertEqual(self.read(gzip.compress(CONTENT)), CONTENT)
        self.assertEqual(self.read(CONTENT), CONTENT)

    def test_a_stream_cut_off_gives_what_it_holds(self):
        read = self.read(gzip.compress(CONTENT)[:-2000])
        self.assertGreater(len(read), len(CONTENT) // 2)
        self.assertEqual(read, CONTENT[:len(read)])

    def test_a_damaged_stream_gives_everything_before_the_damage(self):
        self.assertEqual(self.read(damaged_stream(CONTENT)), CONTENT)


if __name__ == '__main__':
    unittest.main()
