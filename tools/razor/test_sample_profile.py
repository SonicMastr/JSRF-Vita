import shutil
import sqlite3
import struct
import subprocess
import tempfile
import unittest
from contextlib import closing
from pathlib import Path

import sample_profile
from sample_profile import Frame, Profile, base_discriminator, frames_of_answer, hits_of, text_of

CLANG = shutil.which("clang++-18")
SYMBOLIZER = sample_profile.find_tool("llvm-symbolizer")
PROFDATA = sample_profile.find_tool("llvm-profdata")


def frame(name, line, start_line, discriminator=0):
    return Frame(name, line, start_line, discriminator)


class BaseDiscriminator(unittest.TestCase):
    def test_no_discriminator_is_zero(self):
        self.assertEqual(base_discriminator(0), 0)

    def test_an_odd_value_says_the_base_is_zero(self):
        # LLVM writes a zero component as the single bit 1 (DILocation::encodeComponent).
        self.assertEqual(base_discriminator(1), 0)
        self.assertEqual(base_discriminator(0x301), 0)

    def test_a_small_base_is_the_five_bits_after_the_first(self):
        self.assertEqual(base_discriminator(2), 1)
        self.assertEqual(base_discriminator(4), 2)
        self.assertEqual(base_discriminator(62), 31)

    def test_a_base_past_31_has_its_high_bits_after_a_flag_bit(self):
        # 32 is written as the prefix 0x60 (flag 0x20, high bits one place up), shifted by the first bit.
        self.assertEqual(base_discriminator(0xC0), 32)
        self.assertEqual(base_discriminator(0xC2), 33)

    def test_the_bits_of_a_duplication_factor_are_not_part_of_it(self):
        self.assertEqual(base_discriminator(0x302), 1)   # base 1, then the factor 3 from bit 7


class ProfileText(unittest.TestCase):
    def test_a_line_takes_its_largest_address_and_the_function_the_sum(self):
        profile = Profile()
        profile.add([frame("f", 12, 10)], 5)
        profile.add([frame("f", 12, 10)], 9)
        profile.add([frame("f", 13, 10)], 2)
        self.assertEqual(text_of(profile, {"f": 4}), "f:16:4\n 2: 9\n 3: 2\n")

    def test_an_inlined_frame_is_a_block_under_its_call_line(self):
        profile = Profile()
        profile.add([frame("f", 12, 10)], 9)
        # innermost first: g's line 4 (g starts at 3), inlined where f's line 14 calls it
        profile.add([frame("g", 4, 3), frame("f", 14, 10)], 7)
        profile.add([frame("g", 5, 3), frame("f", 14, 10)], 1)
        self.assertEqual(text_of(profile, {}), "f:17:0\n 2: 9\n 4: g:8\n  1: 7\n  2: 1\n")

    def test_two_levels_of_inlining_nest_twice(self):
        profile = Profile()
        profile.add([frame("h", 31, 30), frame("g", 6, 3), frame("f", 14, 10)], 3)
        self.assertEqual(text_of(profile, {}), "f:3:0\n 4: g:3\n  3: h:3\n   1: 3\n")

    def test_the_same_callee_at_two_call_lines_is_two_blocks(self):
        profile = Profile()
        profile.add([frame("g", 4, 3), frame("f", 14, 10)], 7)
        profile.add([frame("g", 4, 3), frame("f", 15, 10)], 2)
        self.assertEqual(text_of(profile, {}), "f:9:0\n 4: g:7\n  1: 7\n 5: g:2\n  1: 2\n")

    def test_a_discriminator_is_written_after_a_dot(self):
        profile = Profile()
        profile.add([frame("f", 12, 10, 4)], 6)             # base 2
        profile.add([frame("g", 4, 3), frame("f", 14, 10, 2)], 7)   # the call's base 1
        self.assertEqual(text_of(profile, {}), "f:13:0\n 2.2: 6\n 4.1: g:7\n  1: 7\n")

    def test_line_zero_counts_for_the_function_only(self):
        profile = Profile()
        profile.add([frame("f", 0, 10)], 5)
        profile.add([frame("f", 11, 10)], 1)
        self.assertEqual(text_of(profile, {}), "f:6:0\n 1: 1\n")

    def test_a_call_from_line_zero_ends_the_chain_there(self):
        profile = Profile()
        profile.add([frame("g", 4, 3), frame("f", 0, 10)], 5)
        self.assertEqual(text_of(profile, {}), "f:5:0\n")

    def test_a_line_before_the_function_start_wraps_as_llvm_does(self):
        profile = Profile()
        profile.add([frame("f", 5, 10)], 1)   # (5 - 10) & 0xffff
        self.assertEqual(text_of(profile, {}), "f:1:0\n 65531: 1\n")

    def test_an_address_of_no_function_is_left_out(self):
        profile = Profile()
        profile.add([frame("", 0, 0)], 5)
        profile.add([frame("??", 0, 0)], 5)
        profile.add([], 5)
        self.assertEqual(text_of(profile, {}), "")

    def test_functions_come_by_their_samples_then_by_name(self):
        profile = Profile()
        profile.add([frame("b", 2, 1)], 1)
        profile.add([frame("a", 2, 1)], 1)
        profile.add([frame("c", 2, 1)], 8)
        self.assertEqual(text_of(profile, {"a": 1}), "c:8:0\n 1: 8\na:1:1\n 1: 1\nb:1:0\n 1: 1\n")


class Answers(unittest.TestCase):
    ANSWER = ('{"Address":"0x8100002c","ModuleName":"x.elf","Symbol":['
              '{"Column":3,"Discriminator":4,"FileName":"/s/a.cpp","FunctionName":"_Z1gv","Line":4,"StartAddress":"",'
              '"StartFileName":"/s/a.cpp","StartLine":3},'
              '{"Column":9,"Discriminator":0,"FileName":"/s/a.cpp","FunctionName":"_Z1fv","Line":14,'
              '"StartAddress":"0x81000020","StartFileName":"/s/a.cpp","StartLine":10}]}')

    def test_an_answer_is_its_frames_and_the_outer_function_start(self):
        address, frames, start = frames_of_answer(self.ANSWER)
        self.assertEqual(address, 0x8100002C)
        self.assertEqual(frames, [frame("_Z1gv", 4, 3, 4), frame("_Z1fv", 14, 10, 0)])
        self.assertEqual(start, 0x81000020)

    def test_an_answer_without_symbols_has_no_frames(self):
        address, frames, start = frames_of_answer('{"Address":"0x10","ModuleName":"x.elf","Symbol":[]}')
        self.assertEqual((address, frames, start), (0x10, [], None))

    def test_the_head_of_a_function_is_the_largest_count_in_its_first_bytes(self):
        heads = {}
        sample_profile.note_head(heads, "f", start=0x100, address=0x100, count=3)
        sample_profile.note_head(heads, "f", start=0x100, address=0x10E, count=7)
        sample_profile.note_head(heads, "f", start=0x100, address=0x110, count=90)   # past the first 16 bytes
        sample_profile.note_head(heads, "g", start=None, address=0x200, count=5)     # no start known
        self.assertEqual(heads, {"f": 7})


class Hits(unittest.TestCase):
    def test_hits_are_moved_to_the_link_address_and_kept_inside_the_image(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "cpu.db"
            with closing(sqlite3.connect(path, isolation_level=None)) as db:
                db.executescript("""
                CREATE TABLE HitCount(Address, HitCount);
                INSERT INTO HitCount VALUES(2281705473, 4), ('0x88001000', 6), (2281705472, 1), (3758096384, 9);
                """)
            # the image was loaded at 0x88000000 (2281701376) and linked at 0x81000000; its code is 0x2000 bytes
            found = hits_of(path, image_base=0x88000000, linked_at=0x81000000, size=0x2000)
        # 0x88001001 and 0x88001000 are one Thumb address, given as a number and as text; 0xe0000000 is outside
        self.assertEqual(found, {0x81001000: 11})


class CodeRange(unittest.TestCase):
    @staticmethod
    def elf(segments):
        """An ELF32 header with its program headers right after it; a segment is (type, address, bytes, flags)."""
        header = bytearray(0x34)
        header[:6] = b"\x7fELF\x01\x01"
        struct.pack_into("<I", header, 0x1C, 0x34)
        struct.pack_into("<HH", header, 0x2A, 32, len(segments))
        return bytes(header) + b"".join(struct.pack("<8I", kind, 0, address, address, size, size, flags, 4)
                                        for kind, address, size, flags in segments)

    def test_it_is_the_loaded_segment_that_may_be_executed(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "x.elf"
            # a note, the data (read and write), then the code (read and execute)
            path.write_bytes(self.elf([(4, 0x100, 0x20, 4), (1, 0x81500000, 0x9000, 6), (1, 0x81000000, 0x4F0000, 5)]))
            self.assertEqual(sample_profile.code_range(path), (0x81000000, 0x4F0000))

    def test_a_file_that_is_no_elf_is_refused(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "x.bin"
            path.write_bytes(b"MZ" + bytes(0x40))
            with self.assertRaises(SystemExit):
                sample_profile.code_range(path)


SOURCE = """
static inline int twice(int v) {
    return v * 2 + 1;
}
__attribute__((noinline)) int hot(const int * values, int count) {
    int sum = 0;
    for (int i = 0; i < count; i++) {
        if (values[i] & 1) {
            sum += twice(values[i]);
        }
    }
    return sum;
}
__attribute__((noinline)) int cold(int v) {
    return v - 3;
}
"""


@unittest.skipUnless(CLANG and SYMBOLIZER and PROFDATA, "needs clang++-18, llvm-symbolizer and llvm-profdata")
class WithClang(unittest.TestCase):
    """The whole way round on a small program: its addresses, a profile, and clang reading that profile."""

    def test_clang_takes_the_profile_and_marks_the_sampled_function(self):
        with tempfile.TemporaryDirectory() as folder:
            folder = Path(folder)
            (folder / "t.cpp").write_text(SOURCE)
            flags = ["-O2", "-g", "-fno-vectorize", "-fno-unroll-loops", "-c", "t.cpp"]
            subprocess.run([CLANG, *flags, "-o", "t.o"], cwd=folder, check=True)
            # every even offset of the object's code, 1000 samples where hot() is the outer function
            answers = sample_profile.symbolize(SYMBOLIZER, folder / "t.o", range(0, 0x100, 2))
            hits = {a: 1000 for a, (frames, start) in answers.items() if frames and frames[-1].name == "_Z3hotPKii"}
            self.assertGreater(len(hits), 4)
            profile, heads = sample_profile.build(hits, answers)
            text = text_of(profile, heads)
            self.assertTrue(text.startswith("_Z3hotPKii:%d:1000\n" % (1000 * len(hits))), text)
            self.assertNotIn("_Z4coldi", text)
            (folder / "t.prof").write_text(text)
            shown = subprocess.run([PROFDATA, "show", "--sample", "t.prof"], cwd=folder, capture_output=True, text=True)
            self.assertEqual(shown.returncode, 0, shown.stderr)
            self.assertIn("_Z3hotPKii", shown.stdout)
            ir = subprocess.run([CLANG, *flags, "-fprofile-sample-use=t.prof", "-S", "-emit-llvm", "-o", "-"],
                                cwd=folder, capture_output=True, text=True, check=True).stdout
            hot = ir[ir.index("define dso_local noundef i32 @_Z3hotPKii"):]
            hot = hot[:hot.index("\n}\n")]
            self.assertIn("!prof", hot.splitlines()[0])        # an entry count from the head samples
            self.assertIn("br i1", hot)
            self.assertRegex(hot, r"br i1 [^\n]*!prof")        # branch weights from the lines' samples
            self.assertIn('"function_entry_count", i64 1001', ir)


class Refusal(unittest.TestCase):
    def test_the_profile_is_not_written_inside_the_repository(self):
        inside = Path(sample_profile.__file__).resolve().parent / "x.prof"
        with self.assertRaises(SystemExit):
            sample_profile.check_output(inside)
        sample_profile.check_output(Path(tempfile.gettempdir()) / "x.prof")   # outside: accepted


if __name__ == "__main__":
    unittest.main()
