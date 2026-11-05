"""Unit tests for the static recompiler, tools/recomp (spec M13). Run: python tools/recomp/test_recomp.py

They translate hand-assembled functions (tests/recomp/fixtures.py, and small ones written here) and check what the
translator decided: which flags it computes, where the x87 stack lives, how calls and jumps are written, and what it
refuses. What the translations compute is checked in C++, by tests/game/test_recomp_fixtures.cpp.
"""
import re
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
                                     "--out tests/recomp/generated --shards 1 (and when the translation of the XBE "
                                     "changes too, raise recomp.TRANSLATION_FORMAT)")

    def test_the_header_is_stamped_with_the_format_the_build_checks(self):
        # A translation built from JSRF_RECOMP_DIR was written earlier, perhaps by an older recompiler, and would
        # still compile; tools/recomp/format.cmake (game/CMakeLists.txt) refuses one whose stamp is missing or is
        # not recomp.py's TRANSLATION_FORMAT. It reads that number from recomp.py's own line, so the line keeps
        # the shape its regular expression matches.
        self.assertGreaterEqual(recomp.TRANSLATION_FORMAT, 1)
        source = (HERE / "recomp.py").read_text(encoding="utf-8")
        self.assertEqual(re.findall(r"^TRANSLATION_FORMAT = ([0-9]+)$", source, re.M),
                         [str(recomp.TRANSLATION_FORMAT)])
        stamp = f"\n#define JSRF_RECOMP_FORMAT {recomp.TRANSLATION_FORMAT}\n"
        self.assertIn(stamp, (GENERATED / "recomp_generated.h").read_text(encoding="utf-8"))
        with tempfile.TemporaryDirectory() as out:
            t, bodies = translate(FIXTURES)
            recomp.write_outputs(out, t, bodies, 1)   # the XBE's banner and namespace: the same stamp
            self.assertIn(stamp, (Path(out) / "recomp_generated.h").read_text(encoding="utf-8"))

    def test_a_native_build_calls_each_function_through_its_slot_which_the_dispatch_table_holds(self):
        # Spec M14-D11: a direct call by name would skip an override (an XDK replacement, a decompiled row).
        header = (GENERATED / "recomp_generated.h").read_text(encoding="utf-8")
        self.assertIn("extern Function f_00011000_slot;", header)
        self.assertIn("#define JSRF_RC_CALL(target, fn, ret) do { c.esp -= 4; mem.store32(c.esp, ret); fn##_slot(c); } "
                      "while (0)", header)
        self.assertIn("#define JSRF_RC_TAIL(target, fn) fn##_slot(c)", header)
        dispatch = (GENERATED / "recomp_dispatch.cpp").read_text(encoding="utf-8")
        self.assertIn("Function f_00011000_slot = f_00011000;", dispatch)
        # The fifth field is the bytes the function's RET pops besides the return address: add_args's RET pops none,
        # sum_dwords's RET 8 eight. A host checks an override's pops against it (spec M14-D11). The last is the bytes
        # of code its translation decoded from the entry with no gap (9 and 25), inside which the hybrid host
        # patches no other start.
        self.assertIn("{0x00011000u, f_00011000, 3u, &f_00011000_slot, 0u, 9u},", dispatch)
        self.assertIn("{0x00011200u, f_00011200, 3u, &f_00011200_slot, 8u, 25u},", dispatch)

    def test_a_native_indirect_call_reads_its_target_first_and_finds_it_at_the_call_site(self):
        # Spec M18-D7 (Task T5.3). CALL reads its operand before it pushes the return address, which can overwrite the
        # dword the operand names (call_below_stack). The target's bucket of the indirect-call table is checked at the
        # site (game/recomp/runtime.h call_indirect_at_site), so each site makes its own call of the target's slot.
        header = (GENERATED / "recomp_generated.h").read_text(encoding="utf-8")
        self.assertIn("#define JSRF_RC_CALL_INDIRECT(target, ret) do { const uint32_t jsrf_rc_target = (target); "
                      "c.esp -= 4; mem.store32(c.esp, ret); call_indirect_at_site(c, jsrf_rc_target); } while (0)",
                      header)
        self.assertIn("#define JSRF_RC_TAIL_INDIRECT(target) call_indirect_at_site(c, target)", header)
        # The hybrid host's are unchanged: a real x86 call of whatever is at the address, which reads the operand first.
        self.assertIn("#define JSRF_RC_CALL_INDIRECT(target, ret) ::game::recomp::call_guest(c, target, ret)", header)
        self.assertIn("#define JSRF_RC_TAIL_INDIRECT(target) ::game::recomp::tail_guest(c, target)", header)

    def test_every_function_reaches_guest_memory_through_its_own_memory_value(self):
        # Spec M16-D9: a native build holds the guest base in a local, so a guest store cannot make the compiler
        # reload it; the hybrid host and the tests keep the tracked accessors, which A/B's write log needs.
        header = (GENERATED / "recomp_generated.h").read_text(encoding="utf-8")
        self.assertIn("#if defined(JSRF_RECOMP_DIRECT_MEMORY)\nusing Memory = ::game::recomp::DirectMemory;\n#else\n"
                      "using Memory = ::game::recomp::TrackedMemory;\n#endif", header)
        text = (GENERATED / "recomp_00.cpp").read_text(encoding="utf-8")
        # The Cpu is host memory no guest address reaches, so a guest store cannot change it (JSRF_RC_RESTRICT,
        # game/recomp/cpu.h): the compiler may keep its fields in registers between calls.
        self.assertEqual(text.count("(Cpu& c) {"), 0)
        functions = text.count("(Cpu& JSRF_RC_RESTRICT c) {")
        self.assertGreater(functions, 0)
        # Each declares its Memory, or ShadowMemory (Memory with each store into the D3D shadow region reported, spec
        # M26-D6) when it names that region: the two fixtures shadow_stores and shadow_fill.
        head = ("(Cpu& JSRF_RC_RESTRICT c) {{\n    uint32_t eax = c.eax, ecx = c.ecx, edx = c.edx, ebx = c.ebx, "
                "esp = c.esp, ebp = c.ebp, esi = c.esi, edi = c.edi;\n    const {}Memory mem;\n")
        self.assertEqual(text.count(head.format("")) + text.count(head.format("Shadow")), functions)
        self.assertEqual(text.count(head.format("Shadow")), 2)
        self.assertIn("using ShadowMemory = ::game::recomp::ShadowAccess<Memory>;", header)
        # No access bypasses it: every load and store of a width the emitter writes is a member call.
        bare = re.findall(r"(?<![A-Za-z0-9_.])(?:load|store)(?:8|16|32|64|128|_f32|_f64)\(", text)
        self.assertEqual(bare, [])
        # Nor does an x87 store: the runtime's x87_store_f32 and x87_store_f64 write through the tracked accessors
        # whatever Memory is, so FST/FSTP m32 and m64 convert the value (x87_fst_f32, x87_fst_f64) and store it
        # through mem (spec M18 T5.2).
        self.assertEqual(re.findall(r"x87_store_f(?:32|64)\(", text), [])

    def test_the_fixture_translation_is_marked_as_test_code_in_its_own_namespace(self):
        text = (GENERATED / "recomp_00.cpp").read_text(encoding="utf-8")
        self.assertIn("test programs, not game code", text.splitlines()[0])
        self.assertIn("namespace game::recomp::fixtures {", text)


class HotList(unittest.TestCase):
    def test_the_hottest_translated_functions_up_to_the_share_asked_for_by_samples_across_captures(self):
        # tools/recomp/hot_list.py: Razor reports (report.json's "functions": name, samples) of one or more captures,
        # summed per translated function; the list keeps the hottest until they hold `share` of the translated samples.
        import hot_list
        a = {"functions": [{"name": "game::recomp::generated::f_00011000(game::recomp::Cpu&)", "samples": 60},
                           {"name": "game::recomp::generated::f_00022000(game::recomp::Cpu&)", "samples": 30},
                           {"name": "rhi::validate(rhi::FrameList const&)", "samples": 500}]}
        b = {"functions": [{"name": "game::recomp::generated::f_00022000(game::recomp::Cpu&)", "samples": 40},
                           {"name": "game::recomp::generated::f_00033000(game::recomp::Cpu&)", "samples": 10}]}
        self.assertEqual(hot_list.hottest([a, b], 0.99), [(0x00022000, 70), (0x00011000, 60), (0x00033000, 10)])
        self.assertEqual(hot_list.hottest([a, b], 0.5), [(0x00022000, 70)])
        self.assertEqual(hot_list.hottest([a, b], 0.8), [(0x00022000, 70), (0x00011000, 60)])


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

    def test_a_loop_back_edge_rereads_guest_memory(self):
        # Spec M16-D9: with the base in a register, a loop whose body has no call could keep a guest dword in a
        # register for good (CRI's idle-counter thread 0x0013B180 polls a flag another thread sets, and became `b .`).
        # x86 reads memory on every iteration, so every backward jump passes a compiler barrier; a forward one does not.
        text = body(self.bodies, 0x00011200)
        self.assertIn("if (!zf) { JSRF_RC_LOOP_BARRIER(); goto L_0001120E; }", text)
        self.assertIn("if (zf) goto L_00011216;", text)

    def test_a_call_free_spin_on_a_guest_flag_passes_the_barrier_on_every_iteration(self):
        # spin_on_flag: CMP of the guest flag, then a backward JE. Nothing else in the loop makes the compiler read
        # memory again, so the barrier is all that keeps the load inside it (tests/game/test_recomp_fixtures.cpp sets
        # the flag from another thread).
        text = body(self.bodies, 0x00012C00)
        self.assertIn("if (zf) { JSRF_RC_LOOP_BARRIER(); goto L_00012C06; }", text)
        self.assertEqual(text.count("JSRF_RC_LOOP_BARRIER()"), 1)
        loop = text[text.index("L_00012C06:"):text.index("JSRF_RC_LOOP_BARRIER()")]
        self.assertIn("mem.load32(", loop)

    def test_every_fixture_translates(self):
        self.assertEqual(self.t.failures, {})
        # 65 fixture entries, and outside_case: a jump table's row outside its function, a function of its own.
        self.assertEqual(len(self.bodies), 66)

    def test_a_function_that_names_the_shadow_region_reports_its_stores(self):
        # Spec M26-D6: a function with an operand in the D3D shadow region (0x0019DCE0-0x0019E340), as a displacement
        # or an immediate, reaches memory through ShadowMemory, whose stores report to the runtime's hook; every other
        # function keeps Memory, at no cost.
        for address in (0x00013D00, 0x00013D40):
            self.assertIn("    const ShadowMemory mem;\n", body(self.bodies, address))
        self.assertIn("    const Memory mem;\n", body(self.bodies, 0x00012C00))
        self.assertEqual(sum(text.count("const ShadowMemory mem;") for text in self.bodies.values()), 2)
        import emit as em
        self.assertEqual(em.SHADOW_REGION, (0x0019DCE0, 0x0019E340))

    def test_a_start_inside_another_functions_instruction_is_demoted(self):
        # overlapped: 0x00013701 lies inside the MOV at 0x00013700, as Ghidra's FUN_00100000 lies inside
        # 0x000FFFD0's MOVZX. It keeps its translation (x86 code that reached it would run those bytes so), but is
        # neither a function start nor call-only, so the hybrid host never patches a JMP into the other's MOV.
        self.assertEqual(self.t.demoted, {0x00013701: (0x00013700, 0x00013700)})
        self.assertEqual(self.t.entry_flags_of(0x00013701), 0)
        self.assertEqual(self.t.entry_flags_of(0x00013700), 3)
        self.assertIn(0x00013701, self.bodies)
        with tempfile.TemporaryDirectory() as out:
            recomp.write_outputs(out, self.t, self.bodies, 1)
            manifest = (Path(out) / "recomp_manifest.txt").read_text(encoding="utf-8")
            self.assertIn("demoted 0x00013701: inside the instruction at 0x00013700 of 0x00013700", manifest)

    def test_a_hot_function_is_marked_for_the_linker_to_place_first(self):
        # Spec M18-D6's function ordering: a function a profile found hot is written as JSRF_RC_HOT (a .text.hot.*
        # section on an ELF target, which the default linker script places ahead of the rest of .text), so the hot
        # code lies together instead of across the whole translation. The others are written as before, and a listed
        # address that is not a translated function is ignored.
        with tempfile.TemporaryDirectory() as out:
            recomp.write_outputs(out, self.t, self.bodies, 1, hot={0x00011100, 0x7FFFFFF0})
            shard = (Path(out) / "recomp_00.cpp").read_text(encoding="utf-8")
            manifest = (Path(out) / "recomp_manifest.txt").read_text(encoding="utf-8")
        self.assertIn("JSRF_RC_HOT void f_00011100(Cpu& JSRF_RC_RESTRICT c) {", shard)
        self.assertEqual(shard.count("JSRF_RC_HOT void "), 1)
        self.assertIn("void f_00013700(Cpu& JSRF_RC_RESTRICT c) {", shard)
        self.assertNotIn("JSRF_RC_HOT void f_00013700", shard)
        self.assertIn("hot: 1 functions placed first (2 listed)", manifest)

    def test_each_entry_gives_the_bytes_of_code_decoded_from_it_with_no_gap(self):
        self.assertEqual(self.t.code_bytes_of(0x00013700), 6)    # MOV, RET
        self.assertEqual(self.t.code_bytes_of(0x00013701), 1)    # RET
        self.assertEqual(self.t.code_bytes_of(0x00011800), 0x25)  # switch3, its cases and its default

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

    def test_stmxcsr_reports_the_precision_flag_set(self):
        self.assertIn("store32(eax, c.mxcsr | kMxcsrPrecision);", body(self.bodies, 0x00012B80))

    def test_x87_arithmetic_uses_masked_invalid_result_helpers(self):
        text = body(self.bodies, 0x00011400)
        self.assertIn("x87_multiply(", text)
        self.assertIn("x87_add(", text)

    def test_an_x87_store_converts_its_value_and_writes_it_through_the_functions_memory(self):
        # x87_narrow: FLD m64, FST m32, FSTP m64. The conversion (and its UE, game/recomp/ops.h) is x87_fst_f32 or
        # x87_fst_f64; the write is the function's own mem, DirectMemory's base register in a native build, so the
        # store neither reloads the global base nor checks a write hook there (spec M16-D9, M18 T5.2).
        text = body(self.bodies, 0x00013B00)
        self.assertIn("x0 = x87_f64(c, mem.load64(eax));", text)
        self.assertIn("mem.store_f32(uint32_t(eax + 0x00000008u), x87_fst_f32(c, x0));", text)
        self.assertIn("mem.store_f64(uint32_t(eax + 0x00000010u), x87_fst_f64(c, x0));", text)
        self.assertIn("mem.store_f32(eax, x87_fst_f32(c, x0));", body(self.bodies, 0x00011500))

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

    def test_a_split_entry_inside_a_function_is_tail_called_through_its_slot(self):
        # Spec M19-D4 (the D2 amendment): recomp.SPLIT_ENTRIES adds addresses inside game functions to the translated
        # set. The function's flow stops where it falls into one and tail-calls it, through its slot on a native build;
        # the split entry's translation runs on to the function's RET. Here the split is at 0x11004 (mov eax, ebx).
        fixtures = [{"name": "head_tail", "address": 0x11000, "code": "53 33DB 43 8BC3 5B C3",
                     "asm": ["push ebx", "xor ebx, ebx", "inc ebx", "mov eax, ebx", "pop ebx", "ret"]}]
        with FixtureFile(fixtures) as path:
            image, program, functions = fx.load(path)
            t = recomp.Translation(image, program, functions | {0x11004})
            t.build_flows()
            t.summarise_x87()
            bodies = t.emit_all()
        head, tail = bodies[0x11000], bodies[0x11004]
        self.assertIn("JSRF_RC_TAIL(0x00011004u, f_00011004)", head)
        self.assertNotIn("// 00011004:", head)
        self.assertIn("// 00011006: pop ebx", tail)
        self.assertEqual(t.ret_bytes_of(0x11004), 0)

    def test_the_split_list_names_the_turn_functions_tail_present_decision_and_end(self):
        # Spec M19-D4: 0x00013A80's render tail, its Present decision and its end (disassembly, 2026-10-20).
        self.assertEqual(sorted(recomp.SPLIT_ENTRIES), [0x00013B24, 0x00013F1C, 0x00013F5C])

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

    def test_an_indirect_call_passes_its_operand_and_return_address_to_the_macro(self):
        # The operand is read through the local ESP, which the push leaves alone, and the macro evaluates it first.
        self.assertIn("JSRF_RC_CALL_INDIRECT(mem.load32(uint32_t(esp + 0xFFFFFFFCu)), 0x00013C0Cu);",
                      body(self.bodies, 0x00013C00))

    # --- jump tables (docs/superpowers/notes/2026-10-18-recomp-table-coverage.md) ---

    def test_a_dominating_bound_check_gives_the_rows_the_jump_can_select(self):
        # (function, jump): (row indices, ascending, and how they were bounded). JA and JBE take n + 1 rows, JAE and
        # JB n; a byte table's bytes are the rows; AND bounds by its mask; NEG and SUB's borrow select rows before the
        # table.
        expected = {
            (0x00011800, 0x00011809): ([0, 1, 2], "cmp eax, 2; ja"),
            (0x00013100, 0x00013109): ([0, 1, 2], "cmp eax, 3; jae"),
            (0x00013200, 0x00013210): ([0, 1, 2], "cmp eax, edx = 2; jbe"),
            (0x00013300, 0x00013310): ([0, 1], "cmp eax, 4; ja; movzx ecx, byte ptr [eax + 0x20160]"),
            (0x00013400, 0x00013407): ([0, 1, 2, 3], "and eax, 3"),
            (0x00013500, 0x0001350E): ([-2, -1, 0], "cmp ecx, 3; jb; neg ecx"),
            (0x00013600, 0x0001360C): ([-2, -1], "sub ecx, 2; jb"),
        }
        for (fn, site), (indices, how) in expected.items():
            with self.subTest(jump=f"0x{site:08X}"):
                sw = self.t.flows[fn].switches[site]
                self.assertEqual([k for k, _ in sw.rows], indices)
                self.assertEqual(sw.bound, how)
                self.assertTrue(sw.bounded)

    def test_every_row_a_bound_check_allows_is_a_case_whether_the_export_marks_it_or_not(self):
        # The export marks a row only where Ghidra has an instruction (0x0021FF8C's 0x00100AB0 was not), so the bound
        # counts them; switch_jbe has no marked row at all.
        jae = body(self.bodies, 0x00013100)
        for target in (0x00013110, 0x00013116):
            self.assertIn(f"case 0x{target:08X}u: goto L_{target:08X};", jae)
        jbe = body(self.bodies, 0x00013200)
        for target in (0x00013217, 0x0001321D, 0x00013223):
            self.assertIn(f"case 0x{target:08X}u: goto L_{target:08X};", jbe)
        two_level = body(self.bodies, 0x00013300)
        for target in (0x00013317, 0x0001331D):
            self.assertIn(f"case 0x{target:08X}u: goto L_{target:08X};", two_level)
        backward = body(self.bodies, 0x00013500)
        for target in (0x00013515, 0x0001351B, 0x00013521):
            self.assertIn(f"case 0x{target:08X}u: goto L_{target:08X};", backward)

    def test_a_row_outside_its_function_is_a_tail_call_of_a_function_of_its_own(self):
        # switch_jae's third row lies past the function's end, where no known function starts: it becomes an entry,
        # reached by a jump, so never a function start or call-only (the hybrid host never patches it).
        self.assertIn(0x00013180, self.bodies)
        self.assertEqual(self.t.entry_flags_of(0x00013180), 0)
        self.assertEqual(self.t.flows[0x00013100].switches[0x00013109].outside, [0x00013180])
        self.assertIn("case 0x00013180u: { c.returns_float = 0u; c.eax = eax;", body(self.bodies, 0x00013100))
        self.assertIn("JSRF_RC_TAIL(0x00013180u, f_00013180); return; }", body(self.bodies, 0x00013100))

    def test_a_row_that_is_not_code_is_no_case(self):
        sw = self.t.flows[0x00013400].switches[0x00013407]
        self.assertEqual(sw.not_code, [0x900017CF])
        self.assertNotIn("0x900017CFu", body(self.bodies, 0x00013400))

    def test_a_jump_with_no_bound_check_takes_the_marked_rows_known_functions_and_zeros(self):
        # state_dispatch (as 0x00100770): the marked first row, then rows that are known functions or zero, up to the
        # first that is neither (0xFFFFFFFF).
        sw = self.t.flows[0x00013000].switches[0x00013003]
        self.assertFalse(sw.bounded)
        self.assertEqual(sw.bound, "unbounded")
        self.assertEqual([v for _, v in sw.rows], [0x00013040, 0x00013050, 0, 0x00013060])
        text = body(self.bodies, 0x00013000)
        for state in (0x00013040, 0x00013050, 0x00013060):
            self.assertIn(f"JSRF_RC_TAIL(0x{state:08X}u, f_{state:08X}); return; }}", text)
        self.assertIn('case 0x00000000u: stop(0x00013003u, "a zero row of the jump table");', text)

    def test_a_row_the_table_did_not_hold_when_translated_goes_through_the_dispatch_table(self):
        # The tables are in .data, which the game may write: every table jump reads the live row, and one that is no
        # case is an indirect tail call (state_d through state_dispatch's table, in test_recomp_fixtures.cpp).
        for fn in (0x00011800, 0x00013000, 0x00013100, 0x00013200, 0x00013300, 0x00013400, 0x00013500, 0x00013600):
            text = body(self.bodies, fn)
            with self.subTest(function=f"0x{fn:08X}"):
                self.assertNotIn("a switch target outside its table", text)
                self.assertRegex(text, r"default: \{ c\.returns_float = 0u; c\.eax = eax; c\.ecx = ecx; c\.edx = edx; "
                                       r"c\.ebx = ebx; c\.esp = esp; c\.ebp = ebp; c\.esi = esi; c\.edi = edi; "
                                       r"JSRF_RC_TAIL_INDIRECT\(jt[0-9]+\); return; \}")

    def test_a_bound_check_another_path_jumps_past_is_no_bound(self):
        # cmp eax, 2; ja; jmp [eax*4 + table], with a JNE from before the check straight to the jump: that path's index
        # is unbounded, so the jump is too (its rows are then read by their evidence: here, code near the function).
        fixtures = [{"name": "bypassed", "address": 0x11000,
                     "code": "8B442404 85C9 7505 83F802 7707 FF248500000200 33C0 C3",
                     "asm": ["mov eax, dword ptr [esp + 4]", "test ecx, ecx", "jne 0x1100d", "cmp eax, 2",
                             "ja 0x11014", "jmp dword ptr [eax*4 + 0x20000]", "xor eax, eax", "ret"],
                     "data": {0x20000: [0x11014, 0x11014, 0x11014]}}]
        with FixtureFile(fixtures) as path:
            t, bodies = translate(path)
            sw = t.flows[0x11000].switches[0x1100D]
            self.assertFalse(sw.bounded)
            self.assertEqual(sw.bound, "unbounded")
            self.assertEqual([v for _, v in sw.rows], [0x11014, 0x11014, 0x11014])

    def test_each_path_into_a_table_jump_is_bounded_and_the_rows_are_their_union(self):
        # Two checks reach one jump: cmp eax, 1; jbe L on one path, cmp eax, 2; jbe L on the other (as the CRT's
        # memmove reaches 0x0017CF1C from four). The rows are 0-2.
        fixtures = [{"name": "two_checks", "address": 0x11000,
                     "code": "8B442404 85C9 7407 83F801 760B EB05 83F802 7604 33C0 C3 90 FF248500000200 33C0 C3",
                     "asm": ["mov eax, dword ptr [esp + 4]", "test ecx, ecx", "je 0x1100f", "cmp eax, 1",
                             "jbe 0x11018", "jmp 0x11014", "cmp eax, 2", "jbe 0x11018", "xor eax, eax", "ret", "nop",
                             "jmp dword ptr [eax*4 + 0x20000]", "xor eax, eax", "ret"],
                     "data": {0x20000: [0x1101F, 0x1101F, 0x1101F]}}]
        with FixtureFile(fixtures) as path:
            t, bodies = translate(path)
            sw = t.flows[0x11000].switches[0x11018]
            self.assertTrue(sw.bounded)
            self.assertEqual([k for k, _ in sw.rows], [0, 1, 2])
            self.assertEqual(sw.bound, "cmp eax, 1; jbe | cmp eax, 2; jbe")


def rel32_at(site, target):
    return ((target - (site + 5)) & 0xFFFFFFFF).to_bytes(4, "little").hex()


class GapImage(fx.FixtureImage):
    """A fixture image with sections: .text at 0x11000 and .data at 0x20000, as the XBE's are named."""

    def __init__(self, blobs):
        super().__init__(blobs)
        self.sections = [(0x11000, 0x200, 0, 0x200, ".text"), (0x20000, 0x40, 0, 0x40, ".data")]

    def read(self, va, n):
        # As image.Image: an address in no section is an error, so a walk off .text's end stops.
        if not any(vaddr <= va < vaddr + vsize for vaddr, vsize, _, _, _ in self.sections):
            raise ValueError(f"0x{va:08X} is in no section")
        return super().read(va, n)


def gap_program():
    """Four functions Ghidra knows (A, B, C, D) and code it never disassembled (spec M14-D12):
         0x11000 A (known, crt)    xor eax, eax; ret
         0x11010 U1                mov eax, 1; ret          a data pointer, after padding
         0x11016 U2                mov eax, 2; ret          a data pointer, right after U1's RET (CRT code is packed)
         0x11020 B (known, game)   xor eax, eax; inc eax; ret   Ghidra's size says 2: its last two run past it
         0x11030 U3                test eax, eax; je 0x11035; ret; mov eax, 3; ret
         0x11050 U4                mov eax, 4; ret          only C's PUSH immediate points at it
         0x11060 U5                jmp 0x11022              into B's code: not a function of its own
         0x11080 D (known, game)   xor eax, eax; ret        Ghidra's size says 0x40: past the function after it
         0x11090 U6                mov eax, 6; ret          a data pointer, inside D's range
         0x110C0 E (known, game)   mov eax, [esp+4]; jmp [eax*4 + 0x110D0]; ret, then its jump table at 0x110D0
         0x110D8 U7                mov eax, 7; ret          right after E's table: the table is not code
         0x110DE                   2D 63 0B 00, NOPs        data that eats a NOP when swept as code (0x000B6754)
         0x110F0 U8                mov eax, 8; ret          16-aligned after padding, where the sweep is lost
         0x11100 C (known, game)   push 0x11050; pop eax; ret
         0x11140 U9                mov eax, 9; jmp 0x11180  a tail jump into the gap after F
         0x11160 F (known, game)   ret
         0x11180 U10               call 0x11188; ret        reached only by U9's jump
         0x11186                   mov eax, eax             dead bytes that fall through: no boundary after them
         0x11188 U11               inc eax; ret             reached only by U10's call, which is evidence enough
         0x11190 V                 mov eax, [esp+4]; jmp [eax*4 + 0x111A0]; cases: inc eax; ret / dec eax; ret
         0x111A0                   V's jump table: 0x1119B, 0x1119D
         0x111B0 U12               jmp 0x11190              a thunk: a jump back before its entry is a tail call
                                                            (0x00082770 to 0x00081860)
       The data also points at 0x11011 (inside U1's MOV), 0x11035 (U3's inner code after its first RET), 0x11021
       (inside B) and 0x11022 (past B's size, but code B's flow reaches)."""
    code = bytearray(b"\xCC" * 0x200)   # the whole .text section

    def place(address, hex_bytes):
        b = bytes.fromhex(hex_bytes)
        code[address - 0x11000:address - 0x11000 + len(b)] = b

    place(0x11000, "33C0 C3")
    place(0x11010, "B801000000 C3")
    place(0x11016, "B802000000 C3")
    place(0x11020, "33C0 40 C3")
    place(0x11030, "85C0 7401 C3 B803000000 C3")
    place(0x11050, "B804000000 C3")
    place(0x11060, "E9" + rel32_at(0x11060, 0x11022))
    place(0x11080, "33C0 C3")
    place(0x11090, "B806000000 C3")
    place(0x110C0, "8B442404 FF2485D0100100 C3")
    place(0x110D0, "CB100100 CB100100")
    place(0x110D8, "B807000000 C3")
    place(0x110DE, "2D630B00" + "90" * 14)
    place(0x110F0, "B808000000 C3")
    place(0x11100, "6850100100 58 C3")
    place(0x11140, "B809000000 E9" + rel32_at(0x11145, 0x11180))
    place(0x11160, "C3")
    place(0x11180, "E8" + rel32_at(0x11180, 0x11188) + " C3 8BC0")
    place(0x11188, "40 C3")
    place(0x11190, "8B442404 FF2485A0110100 40C3 48C3")
    place(0x111A0, "9B110100 9D110100")
    place(0x111B0, "E9" + rel32_at(0x111B0, 0x11190))
    pointers = [0x11010, 0x11016, 0x11011, 0x11030, 0x11035, 0x11021, 0x11060, 0x11022, 0x11090, 0x110D8, 0x110F0,
                0x11140, 0x111B0]
    data = b"".join(p.to_bytes(4, "little") for p in pointers)
    image = GapImage([(0x11000, bytes(code)), (0x20000, data)])
    from image import Function
    functions = {0x11000: Function(0x11000, 3, "crt", "A", ".text"),
                 0x11020: Function(0x11020, 2, "game", "B", ".text"),
                 0x11080: Function(0x11080, 0x40, "game", "D", ".text"),
                 0x110C0: Function(0x110C0, 0x18, "game", "E", ".text"),
                 0x11100: Function(0x11100, 7, "game", "C", ".text"),
                 0x11160: Function(0x11160, 1, "game", "F", ".text")}
    return image, fx.FixtureProgram(functions, {})


FOUND = [0x11010, 0x11016, 0x11030, 0x11050, 0x11090, 0x110D8, 0x110F0, 0x11140, 0x11180, 0x11188, 0x11190,
         0x111B0]


class GapDiscovery(unittest.TestCase):
    def test_code_ghidra_never_disassembled_is_found_from_the_pointers_that_reach_it(self):
        import flow as fl
        import gaps
        image, program = gap_program()
        # The known code: the flows of B, D and E, and E's jump table (A and C count by their ranges here).
        found = gaps.discover(image, program, fl.Decoder(image), [(0x11100, 0x11050)],
                              known_code={0x11020, 0x11022, 0x11023, 0x11080, 0x11082, 0x110C0, 0x110C4, 0x110CB},
                              known_data=[(0x110D0, 0x110D8)])
        self.assertEqual(sorted(found), FOUND)
        self.assertEqual((found[0x11010].size, found[0x11010].evidence), (6, "data@0x00020000"))
        self.assertEqual(found[0x11016].evidence, "data@0x00020004")
        self.assertEqual(found[0x11030].size, 0xB)
        self.assertEqual(found[0x11050].evidence, "imm@0x00011100")
        self.assertEqual(found[0x11090].evidence, "data@0x00020020")
        # U9's jump into another gap is a tail call of a function of its own.
        self.assertEqual((found[0x11140].size, found[0x11180].evidence), (10, "jump@0x00011145"))
        # Ghidra never saw a found function's calls either.
        self.assertEqual(found[0x11188].evidence, "call@0x00011180")
        self.assertEqual((found[0x111B0].size, found[0x11190].evidence), (5, "jump@0x000111B0"))
        # The origin is the known function's before it: CRT code is linked as one block.
        self.assertEqual(found[0x11010].origin, "crt")
        self.assertEqual(found[0x11030].origin, "game")

    def test_the_translation_takes_the_found_functions_and_lists_them(self):
        image, program = gap_program()
        t = recomp.Translation(image, program, set(program.functions), discover_origins={"game", "crt"})
        t.build_flows()
        t.summarise_x87()
        bodies = t.emit_all()
        self.assertEqual(sorted(t.found), FOUND)
        for a in t.found:
            self.assertIn(a, bodies)
            # A function start, never call-only: the hybrid host patches only what Ghidra's evidence backs (review M3).
            self.assertEqual(t.entry_flags_of(a), 1)
        self.assertIn("case 0x0001119Bu: goto L_0001119B;", bodies[0x11190])   # V's own switch
        self.assertIn("JSRF_RC_TAIL(0x00011190u, f_00011190)", bodies[0x111B0])
        self.assertEqual(program.functions[0x11050].name, "sub_00011050")
        with tempfile.TemporaryDirectory() as out:
            recomp.write_outputs(out, t, bodies, 1)
            manifest = (Path(out) / "recomp_manifest.txt").read_text(encoding="utf-8")
            self.assertIn("found 0x00011016 size 6 origin crt data@0x00020004", manifest)

    def test_without_discover_origins_nothing_is_added(self):
        image, program = gap_program()
        t = recomp.Translation(image, program, set(program.functions))
        t.build_flows()
        self.assertEqual(t.found, {})
        self.assertEqual(sorted(t.flows), [0x11000, 0x11020, 0x11080, 0x110C0, 0x11100, 0x11160])

    def test_a_found_function_that_cannot_be_translated_is_listed_but_does_not_fail_the_run(self):
        # Found functions rest on weaker evidence than Ghidra's: one the translator refuses (XLATB here) is listed in
        # the manifest; a native run that reaches it stops there, naming it.
        image, program = gap_program()
        code = bytearray(image.blobs[0][1])
        code[0x90:0x92] = bytes.fromhex("D7C3")   # U6: xlatb; ret
        image.blobs[0] = (0x11000, bytes(code))
        t = recomp.Translation(image, program, set(program.functions), discover_origins={"game", "crt"})
        t.build_flows()
        t.summarise_x87()
        bodies = t.emit_all()
        self.assertIn(0x11090, t.failures)
        self.assertNotIn(0x11090, bodies)
        self.assertEqual(t.fatal_failures(), {})


def claim_program():
    """A function Ghidra made from a constant, as FUN_00100000 from `test eax, 0x100000` at 0x0001350E: its start
    lies inside an instruction of a function only a data pointer reaches, as 0x000FFFD0 from the vtable 0x001D1CB0.
         0x11000 A (known)   xor eax, eax; ret
         0x11010 V           mov eax, 0xc3; ret          the MOV's immediate begins with C3
         0x11011 B (known)   ret                         Ghidra's function, inside V's MOV
         0x11020 C (known)   push 0x11011; pop eax; ret  the constant that made B (an immediate, not a call)"""
    code = bytearray(b"\xCC" * 0x200)
    for address, hex_bytes in ((0x11000, "33C0 C3"), (0x11010, "B8C3000000 C3"), (0x11020, "6811100100 58 C3")):
        b = bytes.fromhex(hex_bytes.replace(" ", ""))
        code[address - 0x11000:address - 0x11000 + len(b)] = b
    image = GapImage([(0x11000, bytes(code)), (0x20000, (0x11010).to_bytes(4, "little"))])
    from image import Function
    functions = {0x11000: Function(0x11000, 3, "game", "A", ".text"),
                 0x11011: Function(0x11011, 1, "game", "B", ".text"),
                 0x11020: Function(0x11020, 7, "game", "C", ".text")}
    return image, fx.FixtureProgram(functions, {})


class ClaimedStarts(unittest.TestCase):
    def test_a_pointer_target_whose_instruction_runs_over_a_known_start_claims_that_start_s_code(self):
        import flow as fl
        import gaps
        image, program = claim_program()
        code_of = {0x11000: {0x11000, 0x11002}, 0x11011: {0x11011}, 0x11020: {0x11020, 0x11025, 0x11026}}
        known_code = set().union(*code_of.values())
        claimed = {}
        found = gaps.discover(image, program, fl.Decoder(image), [], known_code=known_code, code_of=code_of,
                              claimed=claimed)
        self.assertEqual(sorted(found), [0x11010])
        self.assertEqual(found[0x11010].size, 6)
        self.assertEqual(claimed, {0x11011: (0x11010, 0x11010)})
        # Without the known functions' code by start, the MOV runs into known code and V is no function.
        self.assertEqual(gaps.discover(image, program, fl.Decoder(image), [], known_code=known_code), {})

    def test_the_translation_finds_the_function_and_demotes_the_start_inside_it(self):
        image, program = claim_program()
        t = recomp.Translation(image, program, set(program.functions), discover_origins={"game"})
        t.build_flows()
        t.summarise_x87()
        bodies = t.emit_all()
        self.assertIn(0x11010, bodies)
        self.assertEqual(t.demoted, {0x11011: (0x11010, 0x11010)})
        self.assertEqual(t.entry_flags_of(0x11011), 0)
        self.assertEqual(t.entry_flags_of(0x11010), 1)   # found: a start, never call-only
        self.assertEqual(t.code_bytes_of(0x11010), 6)


class Coverage(unittest.TestCase):
    """The coverage guard (tools/recomp/coverage.py): the manifest lists every table jump and every data reference to
    code, and a case or vtable row with no translation fails the generation."""

    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as out:
            cls.status = recomp.main(["--fixtures", str(FIXTURES), "--out", out, "--shards", "1"])
            cls.manifest = (Path(out) / "recomp_manifest.txt").read_text(encoding="utf-8")

    def test_the_committed_fixtures_have_every_target_translated(self):
        self.assertEqual(self.status, 0)
        self.assertNotIn("missing ", self.manifest)

    def test_every_table_jump_is_listed_with_its_rows_its_bound_and_its_cases(self):
        for line in ("table 0x00011809 in 0x00011800: 3 rows at 0x00020000, cmp eax, 2; ja; 3 cases, 0 tail calls",
                     "table 0x00013003 in 0x00013000: 4 rows at 0x00020100, unbounded; 0 cases, 3 tail calls, "
                     "a zero row",
                     "table 0x00013109 in 0x00013100: 3 rows at 0x00020120, cmp eax, 3; jae; 2 cases, 1 tail calls",
                     "table 0x00013407 in 0x00013400: 4 rows at 0x00020180, and eax, 3; 3 cases, 0 tail calls, "
                     "1 rows that are not code",
                     "table 0x0001350E in 0x00013500: 3 rows at 0x000201A8, cmp ecx, 3; jb; neg ecx; 3 cases, "
                     "0 tail calls"):
            self.assertIn(line + "\n", self.manifest)
        self.assertIn("coverage: 8 table jumps (7 bounded, 1 unbounded), 18 cases, 4 tail calls\n", self.manifest)

    def test_every_data_reference_to_code_is_listed_with_what_lies_there(self):
        for line in ("data 0x00020000 -> 0x00011810: table row of the jump at 0x00011809",
                     "data 0x00020104 -> 0x00013050: entry",
                     "data 0x00020184 -> 0x0001340E: table row of the jump at 0x00013407",
                     "data 0x00020200 -> 0x00013840: entry (vtable 0x00020200)",
                     "data 0x00020204 -> 0x00013850: entry (vtable 0x00020200)"):
            self.assertIn(line + "\n", self.manifest)
        self.assertRegex(self.manifest, r"coverage: [0-9]+ data references to entry, .*; 2 vtable rows\n")

    def test_a_vtable_row_with_no_translation_fails_the_generation_and_the_manifest_names_it(self):
        # The second row is code no function starts at, as 0x001D1CBC's 0x000FFFD0 was before discovery found it.
        fixtures = [{"name": "ctor", "address": 0x11000, "code": "C70100000200 C3",
                     "asm": ["mov dword ptr [ecx], 0x20000", "ret"], "data": {0x20000: [0x11040, 0x11050]}},
                    {"name": "method", "address": 0x11040, "code": "C3", "asm": ["ret"]},
                    {"name": "unknown", "address": 0x11050, "entries": [], "code": "C3", "asm": ["ret"]}]
        with FixtureFile(fixtures) as path, tempfile.TemporaryDirectory() as out:
            self.assertEqual(recomp.main(["--fixtures", str(path), "--out", out, "--shards", "1"]), 1)
            manifest = (Path(out) / "recomp_manifest.txt").read_text(encoding="utf-8")
            self.assertIn("missing 0x00011050: row 0x00020004 of the vtable at 0x00020000, with no translation\n",
                          manifest)
            self.assertNotIn("missing 0x00011040", manifest)

    def test_every_call_table_function_pointer_and_registered_routine_is_listed(self):
        for line in ("call table 0x00013909 in 0x00013900: 2 rows at 0x00020240, cmp eax, 1; ja",
                     "call table 0x00013923 in 0x00013920: 2 rows at 0x00020250, unbounded",
                     "function pointer 0x00020300 called at 0x0001394A: 2 values",
                     "routine 0x00013840 passed to _atexit at 0x00013975: entry"):
            self.assertIn(line + "\n", self.manifest)
        self.assertIn("coverage: 2 call tables (1 bounded, 1 unbounded), 4 rows; 1 function pointers, 2 values; "
                      "1 routines passed to registrars\n", self.manifest)

    def run_guard(self, fixtures):
        """The generation's exit status and manifest for `fixtures`."""
        with FixtureFile(fixtures) as path, tempfile.TemporaryDirectory() as out:
            status = recomp.main(["--fixtures", str(path), "--out", out, "--shards", "1"])
            return status, (Path(out) / "recomp_manifest.txt").read_text(encoding="utf-8")

    # A function the translation knows and code it does not: no function starts at 0x00011050.
    KNOWN_AND_UNKNOWN = [{"name": "method", "address": 0x11040, "code": "C3", "asm": ["ret"]},
                         {"name": "unknown", "address": 0x11050, "entries": [], "code": "C3", "asm": ["ret"]}]

    def test_a_call_table_row_with_no_translation_fails_the_generation(self):
        # A call through the row of state [ecx+0x10], with no bound, as 0x000213EE calls through 0x001EBD60: every row
        # of the run of code addresses is called by some state.
        status, manifest = self.run_guard(
            [{"name": "caller", "address": 0x11000, "code": "8B4110 FF148500000200 C3",
              "asm": ["mov eax, dword ptr [ecx + 0x10]", "call dword ptr [eax*4 + 0x20000]", "ret"],
              "data": {0x20000: [0x11040, 0x11050]}}] + self.KNOWN_AND_UNKNOWN)
        self.assertEqual(status, 1)
        self.assertIn("missing 0x00011050: row 0x00020004 of the call table at 0x00011003, with no translation\n",
                      manifest)
        self.assertNotIn("missing 0x00011040", manifest)

    def test_a_bound_check_limits_the_call_table_rows_that_must_be_translated(self):
        # cmp eax, 0 ; ja: only row 0 can be called.
        status, manifest = self.run_guard(
            [{"name": "caller", "address": 0x11000, "code": "8B442404 83F800 7707 FF148500000200 C3",
              "asm": ["mov eax, dword ptr [esp + 4]", "cmp eax, 0", "ja 0x11010", "call dword ptr [eax*4 + 0x20000]",
                      "ret"],
              "data": {0x20000: [0x11040, 0x11050]}}] + self.KNOWN_AND_UNKNOWN)
        self.assertEqual(status, 0)
        self.assertIn("call table 0x00011009 in 0x00011000: 1 rows at 0x00020000, cmp eax, 0; ja\n", manifest)

    def test_a_row_loaded_into_a_register_and_called_must_be_translated(self):
        # mov edx, [eax*4 + table] ; call edx, as 0x00025324 loads a row and calls it.
        status, manifest = self.run_guard(
            [{"name": "caller", "address": 0x11000, "code": "8B4110 8B148500000200 FFD2 C3",
              "asm": ["mov eax, dword ptr [ecx + 0x10]", "mov edx, dword ptr [eax*4 + 0x20000]", "call edx", "ret"],
              "data": {0x20000: [0x11040, 0x11050]}}] + self.KNOWN_AND_UNKNOWN)
        self.assertEqual(status, 1)
        self.assertIn("missing 0x00011050: row 0x00020004 of the call table at 0x00011003, with no translation\n",
                      manifest)

    def test_a_value_stored_into_a_called_function_pointer_must_be_translated(self):
        # CRI's callback variables (0x0026A480, called by jmp [0x0026A480]) hold what the code stores there.
        status, manifest = self.run_guard(
            [{"name": "caller", "address": 0x11000, "code": "C7050003020050100100 FF1500030200 C3",
              "asm": ["mov dword ptr [0x20300], 0x11050", "call dword ptr [0x20300]", "ret"],
              "data": {0x20300: [0x11040]}}] + self.KNOWN_AND_UNKNOWN)
        self.assertEqual(status, 1)
        self.assertIn("missing 0x00011050: stored into the function pointer 0x00020300 at 0x00011000 (called at "
                      "0x0001100A), with no translation\n", manifest)
        self.assertNotIn("missing 0x00011040", manifest)   # its initial value is a translated entry

    def test_a_routine_passed_to_a_registrar_must_be_translated(self):
        # _atexit, CreateThread and the kernel's KeInitializeDpc and the like call the routine they are given later.
        status, manifest = self.run_guard(
            [{"name": "caller", "address": 0x11000, "code": "6850100100 E816000000 83C404 C3",
              "asm": ["push 0x11050", "call 0x11020", "add esp, 4", "ret"]},
             {"name": "_atexit", "address": 0x11020, "code": "8B442404 C3",
              "asm": ["mov eax, dword ptr [esp + 4]", "ret"]}] + self.KNOWN_AND_UNKNOWN)
        self.assertEqual(status, 1)
        self.assertIn("missing 0x00011050: the routine passed to _atexit at 0x00011005, with no translation\n",
                      manifest)

    def test_a_tail_call_case_with_no_translation_fails_the_generation(self):
        # A state dispatch whose second row is a known function the translator refuses (XLATB): the failure already
        # fails the run, and the guard names the table jump that reaches it.
        fixtures = [{"name": "dispatch", "address": 0x11000, "code": "8B4160 FF248500000200",
                     "asm": ["mov eax, dword ptr [ecx + 0x60]", "jmp dword ptr [eax*4 + 0x20000]"],
                     "tables": {0x20000: [0x11040, 0x11050]}},
                    {"name": "state_a", "address": 0x11040, "code": "C3", "asm": ["ret"]},
                    {"name": "state_b", "address": 0x11050, "code": "D7 C3", "asm": ["xlatb", "ret"]}]
        with FixtureFile(fixtures) as path, tempfile.TemporaryDirectory() as out:
            self.assertEqual(recomp.main(["--fixtures", str(path), "--out", out, "--shards", "1"]), 1)
            manifest = (Path(out) / "recomp_manifest.txt").read_text(encoding="utf-8")
            self.assertIn("missing 0x00011050: tail call of the table jump at 0x00011003, with no translation\n",
                          manifest)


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
