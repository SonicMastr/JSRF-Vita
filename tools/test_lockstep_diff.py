"""Unit tests for tools/lockstep_diff.py (spec M4b section 1 criterion 6). Run: python tools/test_lockstep_diff.py"""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lockstep_diff  # noqa: E402


def write_dump(folder, regions, stacks=()):
    """regions: {name: [(address, bytes), ...]}; writes <name>.bin and map.txt the way jsrf.exe --dump-frame does."""
    lines = ["# jsrf-lockstep-dump 1", "# frame 3 tick 7"]
    for name in lockstep_diff.REGIONS:
        data = b""
        for address, content in regions.get(name, []):
            lines.append(f"{name} 0x{len(data):08X} 0x{address:08X} 0x{len(content):08X}")
            data += content
        (folder / f"{name}.bin").write_bytes(data)
    for thread_id, low, high in stacks:
        lines.append(f"stack {thread_id} 0x{low:08X} 0x{high:08X}")
    (folder / "map.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")


class LockstepDiffTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.a = self.root / "a"
        self.b = self.root / "b"
        self.a.mkdir()
        self.b.mkdir()

    def tearDown(self):
        self.tmp.cleanup()

    def run_main(self, *args):
        return lockstep_diff.main(["lockstep_diff.py", *[str(a) for a in args]])

    def test_equal_dumps(self):
        regions = {"game_globals": [(0x001EB760, bytes(range(16)))], "heap": [(0x12000000, b"\x01" * 8)]}
        write_dump(self.a, regions)
        write_dump(self.b, regions)
        self.assertIsNone(lockstep_diff.first_difference(self.a, self.b))
        self.assertEqual(self.run_main(self.a, self.b), 0)

    def test_first_difference_names_address_region_offset_and_values(self):
        changed = bytearray(16)
        changed[8:12] = (0x12345678).to_bytes(4, "little")
        write_dump(self.a, {"heap": [(0x12000000, bytes(8)), (0x12010000, bytes(16))]})
        write_dump(self.b, {"heap": [(0x12000000, bytes(8)), (0x12010000, bytes(changed))]})
        self.assertEqual(lockstep_diff.first_difference(self.a, self.b),
                         "first difference at 0x12010008 (heap +0x10): 0x00000000 vs 0x12345678")
        self.assertEqual(self.run_main(self.a, self.b), 1)

    def test_an_earlier_region_is_reported_first(self):
        write_dump(self.a, {"game_globals": [(0x001EB760, bytes(8))], "heap": [(0x12000000, bytes(8))]})
        write_dump(self.b, {"game_globals": [(0x001EB760, bytes(4) + b"\xff" * 4)], "heap": [(0x12000000, b"\x01" * 8)]})
        self.assertEqual(lockstep_diff.first_difference(self.a, self.b),
                         "first difference at 0x001EB764 (game_globals +0x4): 0x00000000 vs 0xFFFFFFFF")

    def test_a_different_layout_is_reported(self):
        write_dump(self.a, {"heap": [(0x12000000, bytes(8))]})
        write_dump(self.b, {"heap": [(0x12010000, bytes(8))]})
        self.assertEqual(lockstep_diff.first_difference(self.a, self.b),
                         "layout differs in heap: 0x12000000+0x8 vs 0x12010000+0x8")
        self.assertEqual(self.run_main(self.a, self.b), 1)

    def test_stack_lines_in_the_map_are_ignored(self):
        # The stacks sit at different addresses in the two runs; the normalised bytes are equal, so the dumps are equal.
        write_dump(self.a, {"heap": [(0x12000000, bytes(8))]}, stacks=[(5, 0x0B000000, 0x0B100000)])
        write_dump(self.b, {"heap": [(0x12000000, bytes(8))]}, stacks=[(5, 0x0A3F0000, 0x0A4F0000), (6, 0x0C000000, 0x0C040000)])
        self.assertIsNone(lockstep_diff.first_difference(self.a, self.b))
        self.assertEqual(self.run_main(self.a, self.b), 0)

    def test_usage_and_missing_files(self):
        self.assertEqual(lockstep_diff.main(["lockstep_diff.py"]), 2)
        self.assertEqual(self.run_main(self.a, self.root / "missing"), 2)


if __name__ == "__main__":
    unittest.main()
