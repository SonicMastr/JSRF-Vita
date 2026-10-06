"""Unit tests for tools/bisect_replacements.py (spec M7 section 1 criterion 4). Run: python tools/test_bisect_replacements.py"""
import io
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bisect_replacements  # noqa: E402

# A stand-in for jsrf.exe: exits 3 (a hash difference) when the replacements file turns on `bad`, 0 otherwise, and 7
# when its --userdata folder lacks the snapshot's marker file. It also checks the file starts with -*.
FAKE_GAME = r'''
import sys
from pathlib import Path
args = sys.argv[1:]
listing = Path(args[args.index("--replacements") + 1]).read_text(encoding="utf-8").splitlines()
if listing[0] != "-*" or not Path(args[args.index("--hash-compare") + 1]).is_file():
    sys.exit(9)
if "--userdata" in args and not (Path(args[args.index("--userdata") + 1]) / "marker.txt").is_file():
    sys.exit(7)
sys.exit(3 if "bad" in listing[1:] else 0)
'''


class Recorder:
    """A fake diverges(names) for bisect: diverges when `rule(names)` is true, and records each call."""

    def __init__(self, rule):
        self.rule = rule
        self.calls = []

    def __call__(self, names):
        self.calls.append(list(names))
        return self.rule(names)


class BisectTest(unittest.TestCase):
    def setUp(self):
        self.lines = []

    def bisect(self, suspects, rule):
        recorder = Recorder(rule)
        culprit = bisect_replacements.bisect(suspects, recorder, report=self.lines.append)
        return culprit, recorder.calls

    def test_suspects_skip_blank_and_comment_lines(self):
        self.assertEqual(bisect_replacements.read_suspects("# real ones\nrng_seed\n\n  rng_next15  \n"),
                         ["rng_seed", "rng_next15"])

    def test_replacements_file_turns_on_exactly_the_names(self):
        self.assertEqual(bisect_replacements.replacements_text(["a", "b"]), "-*\na\nb\n")

    def test_finds_the_culprit_in_log2_n_plus_2_runs(self):
        suspects = ["a", "b", "c", "d", "e", "f", "g", "h"]
        culprit, calls = self.bisect(suspects, lambda names: "f" in names)
        self.assertEqual(culprit, "f")
        self.assertEqual(calls, [suspects, ["a", "b", "c", "d"], ["e", "f"], ["e"], ["f"]])
        self.assertEqual(self.lines[-1], "culprit: f")
        self.assertEqual(self.lines[0], "8 of 8: a, b, c, d, e, f, g, h: diverged")

    def test_a_culprit_that_diverged_alone_needs_no_confirmation_run(self):
        suspects = ["a", "b", "c", "d", "e", "f", "g", "h"]
        culprit, calls = self.bisect(suspects, lambda names: "e" in names)
        self.assertEqual(culprit, "e")
        self.assertEqual(calls, [suspects, ["a", "b", "c", "d"], ["e", "f"], ["e"]])

    def test_an_odd_count_still_ends_on_one(self):
        culprit, calls = self.bisect(["a", "b", "c"], lambda names: "c" in names)
        self.assertEqual(culprit, "c")
        self.assertEqual(calls, [["a", "b", "c"], ["a"], ["b"], ["c"]])

    def test_a_single_suspect_needs_only_the_first_run(self):
        culprit, calls = self.bisect(["only"], lambda names: True)
        self.assertEqual(culprit, "only")
        self.assertEqual(calls, [["only"]])

    def test_no_divergence(self):
        culprit, calls = self.bisect(["a", "b"], lambda names: False)
        self.assertIsNone(culprit)
        self.assertEqual(calls, [["a", "b"]])
        self.assertEqual(self.lines[-1], "no divergence")

    def test_a_divergence_that_needs_two_replacements_is_not_blamed_on_one(self):
        culprit, _ = self.bisect(["a", "b", "c", "d"], lambda names: "b" in names and "d" in names)
        self.assertIsNone(culprit)
        self.assertEqual(self.lines[-1], "no single culprit among: a, b, c, d")


class MainTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.reference = self.root / "pristine.hashes"
        self.reference.write_text("# jsrf-lockstep-hashes 1\n", encoding="utf-8")
        self.suspects = self.root / "suspects.txt"
        self.suspects.write_text("rng_seed\nbad\nrng_next15\n", encoding="utf-8")
        self.game = self.root / "fake_jsrf.py"
        self.game.write_text(FAKE_GAME, encoding="utf-8")
        self.snapshot = self.root / "warm"
        self.snapshot.mkdir()
        (self.snapshot / "marker.txt").write_text("warm", encoding="utf-8")

    def tearDown(self):
        self.tmp.cleanup()

    def main(self, *args):
        out, err = io.StringIO(), io.StringIO()
        with redirect_stdout(out), redirect_stderr(err):
            code = bisect_replacements.main(["bisect_replacements.py", *[str(a) for a in args]])
        return code, out.getvalue(), err.getvalue()

    def test_runs_the_game_with_each_half_and_prints_the_culprit(self):
        code, out, _ = self.main("--reference", self.reference, "--suspects", self.suspects, "--snapshot",
                                 self.snapshot, "--", sys.executable, self.game, "--deterministic")
        self.assertEqual(code, 0)
        self.assertEqual(out.splitlines()[-1], "culprit: bad")

    def test_a_run_with_another_exit_code_stops_the_bisection(self):
        (self.snapshot / "marker.txt").unlink()   # the fake game exits 7
        code, _, err = self.main("--reference", self.reference, "--suspects", self.suspects, "--snapshot",
                                 self.snapshot, "--", sys.executable, self.game)
        self.assertEqual(code, 2)
        self.assertIn("run 1 (rng_seed, bad, rng_next15) exited with 7", err)

    def test_no_divergence_exits_1(self):
        self.suspects.write_text("rng_seed\nrng_next15\n", encoding="utf-8")
        code, out, _ = self.main("--reference", self.reference, "--suspects", self.suspects, "--", sys.executable,
                                 self.game)
        self.assertEqual(code, 1)
        self.assertEqual(out.splitlines()[-1], "no divergence")

    def test_usage_errors_exit_2(self):
        self.assertEqual(self.main("--reference", self.reference, "--suspects", self.suspects)[0], 2)   # no --
        self.assertEqual(self.main("--suspects", self.suspects, "--", "jsrf.exe")[0], 2)
        self.assertEqual(self.main("--reference", self.root / "missing", "--suspects", self.suspects, "--",
                                   "jsrf.exe")[0], 2)
        self.suspects.write_text("# nothing\n", encoding="utf-8")
        code, _, err = self.main("--reference", self.reference, "--suspects", self.suspects, "--", "jsrf.exe")
        self.assertEqual(code, 2)
        self.assertIn("names no replacement", err)


if __name__ == "__main__":
    unittest.main()
