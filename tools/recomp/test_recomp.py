"""Unit tests for the static recompiler, tools/recomp (spec M13). Run: python tools/recomp/test_recomp.py

They translate hand-assembled functions (tests/recomp/fixtures.py, and small ones written here) and check what the
translator decided: which flags it computes, where the x87 stack lives, how calls and jumps are written, and what it
refuses. What the translations compute is checked in C++, by tests/game/test_recomp_fixtures.cpp.
"""
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
sys.path.insert(0, str(HERE))

import fixtures as fx  # noqa: E402
import recomp  # noqa: E402

FIXTURES = REPO / "tests" / "recomp" / "fixtures.py"
GENERATED = REPO / "tests" / "recomp" / "generated"


def translate(path):
    image, program, functions = fx.load(path)
    t = recomp.Translation(image, program, functions)
    t.build_flows()
    t.summarise_x87()
    return t, t.emit_all()


def body(bodies, address):
    return bodies[address]


class FixtureFile:
    """A fixtures module written to a temporary file, for the cases built here."""

    def __init__(self, fixtures):
        self.dir = tempfile.TemporaryDirectory()
        self.path = Path(self.dir.name) / "fixtures.py"
        self.path.write_text(f"FIXTURES = {fixtures!r}\n", encoding="utf-8")

    def __enter__(self):
        return self.path

    def __exit__(self, *exc):
        self.dir.cleanup()


class CommittedTranslation(unittest.TestCase):
    def test_the_committed_fixture_translation_is_what_the_translator_writes_now(self):
        with tempfile.TemporaryDirectory() as out:
            self.assertEqual(recomp.main(["--fixtures", str(FIXTURES), "--out", out, "--shards", "1"]), 0)
            for name in ("recomp_generated.h", "recomp_00.cpp", "recomp_dispatch.cpp", "recomp_manifest.txt"):
                with self.subTest(file=name):
                    self.assertEqual((Path(out) / name).read_bytes(), (GENERATED / name).read_bytes(),
                                     "regenerate: python tools/recomp/recomp.py --fixtures tests/recomp/fixtures.py "
                                     "--out tests/recomp/generated --shards 1")

    def test_a_native_build_calls_each_function_through_its_slot_which_the_dispatch_table_holds(self):
        # Spec M14-D11: a direct call by name would skip an override (an XDK replacement, a decompiled row).
        header = (GENERATED / "recomp_generated.h").read_text(encoding="utf-8")
        self.assertIn("extern Function f_00011000_slot;", header)
        self.assertIn("#define JSRF_RC_CALL(target, fn, ret) do { c.esp -= 4; store32(c.esp, ret); fn##_slot(c); } "
                      "while (0)", header)
        self.assertIn("#define JSRF_RC_TAIL(target, fn) fn##_slot(c)", header)
        dispatch = (GENERATED / "recomp_dispatch.cpp").read_text(encoding="utf-8")
        self.assertIn("Function f_00011000_slot = f_00011000;", dispatch)
        self.assertIn("{0x00011000u, f_00011000, 3u, &f_00011000_slot},", dispatch)

    def test_the_fixture_translation_is_marked_as_test_code_in_its_own_namespace(self):
        text = (GENERATED / "recomp_00.cpp").read_text(encoding="utf-8")
        self.assertIn("test programs, not game code", text.splitlines()[0])
        self.assertIn("namespace game::recomp::fixtures {", text)


class FixtureLoading(unittest.TestCase):
    def test_bytes_that_decode_to_other_instructions_are_refused(self):
        with FixtureFile([{"name": "wrong", "address": 0x11000, "code": "8B442404 C3",
                           "asm": ["mov eax, dword ptr [esp + 8]", "ret"]}]) as path:
            with self.assertRaisesRegex(ValueError, "wrong"):
                fx.load(path)


class Translation(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.t, cls.bodies = translate(FIXTURES)

    def test_every_fixture_translates(self):
        self.assertEqual(self.t.failures, {})
        self.assertEqual(len(self.bodies), 37)

    def test_only_the_flags_a_later_instruction_reads_are_computed(self):
        # compare_both: CMP, then SETL (SF, OF) and SETB (CF). ZF and PF are never read.
        text = body(self.bodies, 0x00011100)
        for live in ("cf =", "sf =", "of ="):
            self.assertIn(live, text)
        for dead in ("zf =", "pf ="):
            self.assertNotIn(dead, text)
        # add_args: ADD's flags are dead at RET, since no function here is entered with live flags.
        self.assertNotIn("bool ", body(self.bodies, 0x00011000))

    def test_a_shift_by_cl_keeps_the_flags_before_it_live(self):
        # shift_keeps_flags: SHL EAX, CL leaves ZF alone when CL is 0, so CMP's ZF stays live past it.
        text = body(self.bodies, 0x00011A00)
        cmp, shl = text.index("cmp eax, eax"), text.index("shl eax, cl")
        self.assertIn("zf =", text[cmp:shl])

    def test_flags_cross_a_jump_into_another_entry_through_eflags(self):
        # less_than_5 jumps to flags_entry, which reads SF and OF before writing them (spec M13-D4).
        self.assertEqual(self.t.flows[0x00011E80].flags_in, frozenset({"sf", "of"}))
        jumper = body(self.bodies, 0x00011E00)
        self.assertIn("c.eflags = 0x2u", jumper)
        self.assertLess(jumper.index("c.eflags = "), jumper.index("JSRF_RC_TAIL(0x00011E80u, f_00011E80)"))
        self.assertIn("(c.eflags & 0x800u)", body(self.bodies, 0x00011E80))

    def test_the_x87_stack_is_static_and_a_float_result_crosses_the_call_in_st0(self):
        self.assertIn(0x00011400, self.t.float_returners)
        for a in (0x00011400, 0x00011500):
            self.assertTrue(self.t.flows[a].x87_static)
            self.assertNotIn("c.st[", body(self.bodies, a))
        self.assertIn("c.st0 = x0; c.returns_float = 1u;", body(self.bodies, 0x00011400))
        self.assertIn("c.st0", body(self.bodies, 0x00011500))   # the caller takes ST0 after the call

    def test_fs_0_is_the_tib_and_other_offsets_the_kpcr(self):
        text = body(self.bodies, 0x00012100)
        self.assertIn("load32(uint32_t(c.tib_base))", text)
        self.assertIn("load32(uint32_t(c.fs_base + 0x00000028u))", text)

    def test_a_function_that_takes_its_argument_in_st0_keeps_a_dynamic_stack(self):
        self.assertFalse(self.t.flows[0x00012300].x87_static)
        self.assertFalse(self.t.flows[0x00012380].x87_static)   # it calls with two values on the stack
        self.assertIn("c.st_top -= 1;", body(self.bodies, 0x00012300))   # the result leaves, the rest stays

    def test_a_tail_call_leaves_the_dynamic_stack_to_its_target(self):
        text = body(self.bodies, 0x00012400)
        tail = text.index("JSRF_RC_TAIL(0x00012300u, f_00012300)")
        self.assertNotIn("c.st0 =", text[:tail])   # the value stays in Cpu::st for the target to take

    def test_entries_jumped_into_are_not_call_only(self):
        self.assertEqual(self.t.entry_flags_of(0x00011000), 3)   # a start, called only
        self.assertEqual(self.t.entry_flags_of(0x00011E80), 1)   # less_than_5 jumps into it
        self.assertEqual(self.t.entry_flags_of(0x00012300), 1)   # tail_st0 jumps into it

    def test_a_call_of_ftol_is_inlined_with_its_return_address_and_frame(self):
        text = body(self.bodies, 0x00011D00)
        self.assertIn("crt_ftol(x0, esp, 0x00011D0Bu, ebp, c.x87_control, eax, ecx, edx);", text)
        self.assertNotIn("JSRF_RC_CALL", text)

    def test_a_lock_prefix_takes_the_runtime_lock_with_calls_not_a_guard_object(self):
        # A guard object would give the translated function an MSVC exception record in fs:[0]'s list (runtime.h).
        text = body(self.bodies, 0x00012000)
        self.assertLess(text.index("atomic_begin();"), text.index("store32(ma"))
        self.assertLess(text.index("store32(ma"), text.index("atomic_end();"))

    def test_a_jump_table_becomes_a_switch_over_the_labels(self):
        text = body(self.bodies, 0x00011800)
        self.assertIn("switch (", text)
        for target in (0x00011810, 0x00011816, 0x0001181C):
            self.assertIn(f"case 0x{target:08X}u: goto L_{target:08X};", text)

    def test_a_call_to_a_translated_function_names_it_and_pushes_the_original_return_address(self):
        self.assertIn("JSRF_RC_CALL(0x00011000u, f_00011000, 0x0001130Du);", body(self.bodies, 0x00011300))


class Refusals(unittest.TestCase):
    def test_an_instruction_with_no_translation_fails_its_function_and_the_run(self):
        fixtures = [{"name": "uses_xlat", "address": 0x11000, "code": "D7 C3", "asm": ["xlatb", "ret"]},
                    {"name": "fine", "address": 0x11100, "code": "33C0 C3", "asm": ["xor eax, eax", "ret"]}]
        with FixtureFile(fixtures) as path:
            t, bodies = translate(path)
            self.assertIn(0x11000, t.failures)
            self.assertIn("xlatb", t.failures[0x11000])
            self.assertIn(0x11100, bodies)
            with tempfile.TemporaryDirectory() as out:
                self.assertEqual(recomp.main(["--fixtures", str(path), "--out", out, "--shards", "1"]), 1)
                self.assertIn("failed 0x00011000", (Path(out) / "recomp_manifest.txt").read_text(encoding="utf-8"))

    def test_flags_read_after_a_call_are_refused(self):
        # cmp; call f; setl al: the flags after the call are the callee's, which the translation does not keep.
        fixtures = [{"name": "callee", "address": 0x11000, "code": "C3", "asm": ["ret"]},
                    {"name": "reads_after", "address": 0x11100,
                     "code": "3BC1 E8" + ((0x11000 - 0x11107) & 0xFFFFFFFF).to_bytes(4, "little").hex() + " 0F9CC0 C3",
                     "asm": ["cmp eax, ecx", "call 0x11000", "setl al", "ret"]}]
        with FixtureFile(fixtures) as path:
            t, bodies = translate(path)
            self.assertIn(0x11100, t.failures)
            self.assertIn("live after the call", t.failures[0x11100])

    def test_a_usage_error_exits_2(self):
        self.assertEqual(recomp.main(["--out"]), 2)


if __name__ == "__main__":
    unittest.main()
