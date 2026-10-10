"""Unit tests for tools/decomp_progress.py (spec M9 criterion 6). Run: python tools/test_decomp_progress.py"""
import io
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import decomp_progress  # noqa: E402

FUNCTIONS = """address,size,name,section,origin
0x00011000,100,FUN_00011000,.text,game
0x00011100,50,FUN_00011100,.text,game
0x00012000,30,crt__x,.text,crt
0x001BA8A0,72,FUN_001ba8a0,MMATRIX,game
0x001BA8F0,28,FUN_001ba8f0,MMATRIX,game
"""

DISCOVERED = """address,size,section,origin,evidence
0x00013000,40,.text,game,data@0x001C5000
0x00013100,40,.text,game,imm@0x00011010
"""

TABLE = """
        JSRF_REPLACE(0x00011000, rng_seed, "8B442404A38CE52200C3"),
        JSRF_REPLACE_PLANTED(0x00011100, planted, "A18CE5"),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BA8A0, matrix::load,
                                             "A1044C2600"),
                       matrix_footprints::current_matrix),
        JSRF_REPLACE_STDCALL(0x001ba8f0, matrix::restore_stack, "8B44240466"),
        JSRF_REPLACE_METHOD(0x00011000, Object, method, "55"),
"""


class ProgressTest(unittest.TestCase):
    def test_rows_count_once_and_planted_rows_not_at_all(self):
        self.assertEqual(decomp_progress.replaced_addresses(TABLE), [0x00011000, 0x001BA8A0, 0x001BA8F0])

    def test_override_list_rows_count(self):
        # The rows live in the override lists both hosts expand (game/overrides/<area>.inc, spec M14-D11); the lists'
        # header comment names the macro's parameters and is not a row.
        text = ('// JSRF_ROW(convention, address, function, ...)\n'
                'JSRF_ROW(THISCALL, 0x0003E6F0, graffiti::queue_query, "8B911C080000", footprints::query_queued, nullptr)\n'
                'JSRF_ROW(CDECL, 0x0014C2A0, rng_seed,\n         "8B442404A38CE52200C3", nullptr, nullptr)\n')
        self.assertEqual(decomp_progress.replaced_addresses(text), [0x0003E6F0, 0x0014C2A0])

    def test_the_default_table_is_the_override_lists(self):
        self.assertTrue(str(decomp_progress.DEFAULT_TABLE).replace("\\", "/").endswith("game/overrides"))
        self.assertGreater(len(decomp_progress.replaced_addresses(decomp_progress.table_text(decomp_progress.DEFAULT_TABLE))),
                           300)

    def test_thiscall_rows_count(self):
        self.assertEqual(decomp_progress.replaced_addresses('JSRF_REPLACE_THISCALL(0x00039CF0, progress::f, "8B")'),
                         [0x00039CF0])

    def test_functions_keep_their_origin(self):
        functions = decomp_progress.functions_by_address(FUNCTIONS)
        self.assertEqual(sorted(functions), [0x00011000, 0x00011100, 0x00012000, 0x001BA8A0, 0x001BA8F0])
        self.assertEqual(functions[0x001BA8A0], ("MMATRIX", 72, "game"))
        self.assertEqual(functions[0x00012000], (".text", 30, "crt"))

    def test_report_totals_and_sections(self):
        lines = decomp_progress.report(decomp_progress.functions_by_address(FUNCTIONS),
                                       decomp_progress.replaced_addresses(TABLE))
        self.assertEqual(lines, [
            "decomp: 3 of 4 game functions (75.00%), 200 of 250 bytes of game code (80.00%)",
            "  .text    1 of 2 functions, 100 of 150 bytes",
            "  MMATRIX  2 of 2 functions, 100 of 100 bytes",
            "  library  0 xdk/crt functions replaced, 0 bytes",
        ])

    def test_library_rows_count_apart_from_the_game(self):
        # A row may replace a CRT or XDK function the game calls (spec M11-D5): it does not count toward the game.
        lines = decomp_progress.report(decomp_progress.functions_by_address(FUNCTIONS),
                                       decomp_progress.replaced_addresses(TABLE + 'JSRF_REPLACE(0x00012000, f, "C3")'))
        self.assertEqual(lines[0], "decomp: 3 of 4 game functions (75.00%), 200 of 250 bytes of game code (80.00%)")
        self.assertEqual(lines[-1], "  library  1 xdk/crt functions replaced, 30 bytes")

    def test_discovered_functions_count_toward_the_game(self):
        # Spec M12-D2: functions Ghidra never defined are game code too, and rows may name them.
        functions = decomp_progress.functions_by_address(FUNCTIONS)
        functions.update(decomp_progress.discovered_by_address(DISCOVERED))
        lines = decomp_progress.report(functions,
                                       decomp_progress.replaced_addresses(TABLE + 'JSRF_REPLACE(0x00013000, d, "C3")'))
        self.assertEqual(lines[0], "decomp: 4 of 6 game functions (66.67%), 240 of 330 bytes of game code (72.73%)")
        self.assertEqual(lines[1], "  .text    2 of 4 functions, 140 of 230 bytes")

    def test_main_reads_the_discovered_functions(self):
        with tempfile.TemporaryDirectory() as tmp:
            functions = Path(tmp) / "functions.csv"
            functions.write_text(FUNCTIONS, encoding="utf-8")
            discovered = Path(tmp) / "discovered_functions.csv"
            discovered.write_text(DISCOVERED, encoding="utf-8")
            table = Path(tmp) / "replacements.cpp"
            table.write_text('JSRF_REPLACE(0x00013000, d, "C3")', encoding="utf-8")
            out = io.StringIO()
            with redirect_stdout(out):
                code = decomp_progress.main(["--functions", str(functions), "--discovered", str(discovered),
                                             "--table", str(table)])
        self.assertEqual(code, 0)
        self.assertTrue(out.getvalue().startswith("decomp: 1 of 6 game functions"))

    def test_an_address_that_is_not_a_function_is_an_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            functions = Path(tmp) / "functions.csv"
            functions.write_text(FUNCTIONS, encoding="utf-8")
            table = Path(tmp) / "replacements.cpp"
            table.write_text('JSRF_REPLACE(0x00012345, nowhere, "C3")', encoding="utf-8")
            err = io.StringIO()
            with redirect_stderr(err):
                code = decomp_progress.main(["--functions", str(functions), "--table", str(table)])
        self.assertEqual(code, 1)
        self.assertIn("0x00012345", err.getvalue())

    def test_the_repository_table_names_only_known_functions(self):
        out = io.StringIO()
        with redirect_stdout(out):
            code = decomp_progress.main([])
        self.assertEqual(code, 0)
        self.assertTrue(out.getvalue().startswith("decomp: "))

    def test_usage_error(self):
        with redirect_stderr(io.StringIO()):
            self.assertEqual(decomp_progress.main(["--bogus"]), 2)


if __name__ == "__main__":
    unittest.main()
