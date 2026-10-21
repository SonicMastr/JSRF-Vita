"""Unit tests for tools/decomp_frontier.py (spec M12-D3). Run: python tools/test_decomp_frontier.py"""
import io
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import decomp_frontier  # noqa: E402

# A: calls B (game) -> layer 2.        B: a leaf -> layer 1.
# C: calls the xdk function D -> blocked.   E: a virtual call -> layer 1 (the guest-call registry, spec M20-D2).
# N: an indirect call -> layer 1 too.   O: a call through the kernel thunk table -> blocked.
# F: calls itself and _ftol (mapped) -> layer 1.
# G: a 5-byte thunk to H (replaced) -> portable; I calls G -> layer 1.
# J: calls into the middle of B -> blocked.  K (discovered): a leaf -> layer 1.
# L: tail-jumps to C (blocked) -> blocked, and so is M, which calls L.
# B also takes C's address as an immediate (an exception frame's PUSH handler): that does not block (spec M12-D7).
FUNCTIONS = """address,size,name,section,origin
0x00011000,16,FUN_00011000,.text,game
0x00011010,16,FUN_00011010,.text,game
0x00011020,16,FUN_00011020,.text,game
0x00011030,16,D3D_thing,D3D,xdk
0x00011040,16,FUN_00011040,.text,game
0x00011050,16,FUN_00011050,.text,game
0x00011060,5,FUN_00011060,.text,game
0x00011070,16,FUN_00011070,.text,game
0x00011080,16,FUN_00011080,.text,game
0x00011090,16,FUN_00011090,.text,game
0x000110A0,16,FUN_000110a0,.text,game
0x000110B0,16,FUN_000110b0,.text,game
0x000110C0,16,FUN_000110c0,.text,game
0x000110D0,16,FUN_000110d0,.text,game
0x0017C3E8,117,FUN_0017c3e8,.text,crt
"""
DISCOVERED = """address,size,section,origin,evidence
0x00012000,16,.text,game,data@0x001C5000
"""
CALLS = """site,caller,target,kind,detail
0x00011002,0x00011000,0x00011010,call,entry
0x00011012,0x00011010,0x00011020,imm,
0x00011022,0x00011020,0x00011030,call,entry
0x00011042,0x00011040,,vcall,0x10
0x00011052,0x00011050,0x00011050,call,entry
0x00011054,0x00011050,0x0017C3E8,call,entry
0x00011060,0x00011060,0x00011070,tail,entry
0x00011082,0x00011080,0x00011060,call,entry
0x00011092,0x00011090,0x00011014,call,inside
0x000110A2,0x000110A0,0x00011020,tail,entry
0x000110B2,0x000110B0,0x000110A0,call,entry
0x000110C2,0x000110C0,,indirect,
0x000110D2,0x000110D0,0x80000001,import,
0x001C5000,,0x00012000,data,table
"""
TABLE = 'JSRF_REPLACE(0x00011070, h, "C3"),\n'


class FrontierTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        d = Path(self.dir.name)
        (d / "functions.csv").write_text(FUNCTIONS, encoding="utf-8", newline="\n")
        (d / "discovered_functions.csv").write_text(DISCOVERED, encoding="utf-8", newline="\n")
        (d / "calls.csv").write_text(CALLS, encoding="utf-8", newline="\n")
        (d / "table.cpp").write_text(TABLE, encoding="utf-8", newline="\n")
        self.symbols = d
        self.frontier = decomp_frontier.Frontier(decomp_frontier.load_functions(d), decomp_frontier.load_references(d),
                                                 [0x00011070])

    def tearDown(self):
        self.dir.cleanup()

    def test_layers_follow_the_rules(self):
        self.assertEqual(self.frontier.layers(),
                         [[0x00011010, 0x00011040, 0x00011050, 0x00011060, 0x00011080, 0x000110C0, 0x00012000],
                          [0x00011000]])

    def test_a_thunk_to_a_replaced_function_is_portable(self):
        portable = self.frontier.portable_set({0x00011070})
        self.assertIn(0x00011060, portable)
        self.assertIn(0x0017C3E8, portable)   # _ftol, mapped (spec M11-D6)

    def test_blockers_name_what_blocks(self):
        portable = self.frontier.portable_set({0x00011070})
        self.assertEqual(self.frontier.blockers(0x00011020, portable), ["the xdk function 0x00011030"])
        self.assertEqual(self.frontier.blockers(0x00011040, portable), [])   # a virtual call: the registry (M20-D2)
        self.assertEqual(self.frontier.blockers(0x000110C0, portable), [])   # an indirect call too
        self.assertEqual(self.frontier.blockers(0x000110D0, portable), ["a kernel import"])
        self.assertEqual(self.frontier.blockers(0x00011090, portable),
                         ["a call into the middle of a function at 0x00011014"])
        self.assertEqual(self.frontier.blockers(0x000110A0, portable), ["the game function 0x00011020"])
        self.assertEqual(self.frontier.blockers(0x00011000, portable), ["the game function 0x00011010"])
        self.assertEqual(self.frontier.blockers(0x00011050, portable), [])   # a self-call does not block
        self.assertEqual(self.frontier.blockers(0x00011010, portable), [])   # nor C's address as an immediate

    def test_main_prints_the_window_and_the_blockers(self):
        out = io.StringIO()
        with redirect_stdout(out):
            code = decomp_frontier.main(["--symbols", str(self.symbols), "--table", str(self.symbols / "table.cpp"),
                                         "--layers", "--window", "0x00011000-0x00011060", "--blockers"])
        self.assertEqual(code, 0)
        text = out.getvalue()
        self.assertIn("layer 1: 3 functions, 48 bytes", text)
        self.assertIn("layer 2: 1 functions, 16 bytes", text)
        self.assertNotIn("a virtual call", text)
        self.assertNotIn("0x00011080", text)   # outside the window

    def test_strict_layers_count_only_the_window_as_done(self):
        # A (0x00011000) calls B (0x00011010). With the window [A, B) only, B stays outside: A is not closable, since a
        # batch of that window could not call B's C++.
        loose = self.frontier.layers()
        strict = self.frontier.layers(within=lambda a: 0x00011000 <= a < 0x00011010)
        self.assertIn(0x00011000, loose[1])
        self.assertEqual(strict, [])
        self.assertEqual(self.frontier.layers(within=lambda a: 0x00011000 <= a < 0x00011020),
                         [[0x00011010], [0x00011000]])

    def test_an_xdk_function_a_library_replaces_is_portable(self):
        # Spec M20-D3: decompiled code calls a replaced XDK function through the guest-call registry, so C (which calls
        # D3D_thing) is closable once a library's table has an xdk_row for it; an XDK function no table replaces still
        # blocks.
        libs = Path(self.dir.name) / "libs" / "xd3d8" / "src"
        libs.mkdir(parents=True)
        (libs / "replacements.cpp").write_text(
            'xkrnl::xdk_row<&D3D_thing, xkrnl::CallConv::Stdcall>("D3D_thing"),\n', encoding="utf-8", newline="\n")
        (self.symbols / "xdk.csv").write_text("address,name,library,callconv,redirect,prologue\n"
                                              "0x00011030,D3D_thing,D3D8,stdcall,yes,C3\n", encoding="utf-8",
                                              newline="\n")
        replaced = decomp_frontier.load_xdk_replaced(self.symbols, Path(self.dir.name) / "libs")
        self.assertEqual(replaced, {0x00011030})
        frontier = decomp_frontier.Frontier(decomp_frontier.load_functions(self.symbols),
                                            decomp_frontier.load_references(self.symbols), [0x00011070], replaced)
        portable = frontier.portable_set({0x00011070})
        self.assertEqual(frontier.blockers(0x00011020, portable), [])
        self.assertEqual(decomp_frontier.load_xdk_replaced(self.symbols, Path(self.dir.name) / "nothing"), set())

    def test_a_usage_error_exits_2(self):
        with redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
            self.assertEqual(decomp_frontier.main(["--window"]), 2)


if __name__ == "__main__":
    unittest.main()
