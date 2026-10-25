import json
import sqlite3
import tempfile
import unittest
from contextlib import closing
from pathlib import Path

from thread_census import census, load_rules, markdown, owner_of, qualified

RULES = Path(__file__).with_name("thread_rules.csv")

TEXT = 0x81000000


def build_capture(folder):
    """A capture of 100 ticks at 1000 Hz (100 ms), 4 frames of 25 ms; the game thread runs it all on core 1, the
    recorder half of it on core 2, the render thread none (a thread of another process is ignored)."""
    folder = Path(folder)
    (folder / "capture.json").write_text(json.dumps({
        "runtime_module": {"name": "game", "fingerprint": 0, "segments": [{"base": TEXT, "size": 0x1000, "attributes": 5}]},
        "runtime_modules": [{"name": "SceLibKernel", "segments": [{"base": 0xE0001000, "size": 0x1000, "attributes": 5}]}],
    }), encoding="utf-8")
    with closing(sqlite3.connect(folder / "cpu.db", isolation_level=None)) as db:
        db.executescript("""
        CREATE TABLE CpuCapture(CaptureLength, GameProcessId, ClockRate);
        INSERT INTO CpuCapture VALUES(100, 7, 1000);
        CREATE TABLE Thread(ProcessThreadId, ProcessId, ThreadId, ThreadName, IsKernelIdle);
        INSERT INTO Thread VALUES(1, 7, 11, 'xbox thread ', 0), (2, 7, 12, 'd3d recorder', 0), (3, 8, 13, 'other', 0);
        CREATE TABLE ThreadBar(ProcessThreadId, CpuCoreId, Start, Stop);
        INSERT INTO ThreadBar VALUES(1, 1, 0, 100), (2, 2, 0, 50), (3, 0, 0, 100);
        CREATE TABLE Syscall(SyscallId, SyscallName);
        INSERT INTO Syscall VALUES(5, 'sceKernelWaitSema');
        CREATE TABLE SyscallBar(Start, Stop, ProcessThreadId, SyscallId);
        INSERT INTO SyscallBar VALUES(10, 20, 2, 5), (30, 35, 2, 5);
        CREATE TABLE Frame(FrameId, FrameTypeId, Start, Stop);
        INSERT INTO Frame VALUES(1, 0, 0, 25), (2, 0, 25, 50), (3, 0, 50, 75), (4, 0, 75, 100);
        CREATE TABLE HitCount(Address, HitCount);
        INSERT INTO HitCount VALUES(%d, 30), (%d, 10), (%d, 12), (%d, 8);
        """ % (TEXT + 0x10, TEXT + 0x40, 0xE0001020, 0x100))
    symbols = folder / "syms.txt"
    symbols.write_text("%08x 00000020 T xd3d8::detail::plan_draw(xd3d8::detail::Device&)\n"
                       "%08x 00000020 T rhi::copy_run(unsigned char*, unsigned char const*, unsigned int)\n"
                       % (TEXT + 0x10, TEXT + 0x40), encoding="utf-8")
    return symbols


class ThreadCensusTests(unittest.TestCase):
    def test_qualified_drops_return_type_arguments_and_templates_arguments_stay(self):
        self.assertEqual(qualified("rhi::ArenaRange xd3d8::detail::(anonymous namespace)::write_indices<A, B>(int)"),
                         "xd3d8::detail::(anonymous namespace)::write_indices<A, B>")
        self.assertEqual(qualified("void native::run_typed_game_row<&game::matrix::pop, (xkrnl::CallConv)2>(Cpu&)"),
                         "native::run_typed_game_row<&game::matrix::pop, (xkrnl::CallConv)2>")

    def test_rules_put_the_front_and_the_back_of_xd3d8_on_their_threads(self):
        rules = load_rules(RULES)
        self.assertEqual(owner_of("xd3d8::detail::plan_draw(xd3d8::detail::Device&)", rules), "game/front")
        self.assertEqual(owner_of("xd3d8::detail::PacketRing::release()", rules), "recorder")
        self.assertEqual(owner_of("xd3d8::detail::PacketRing::commit()", rules), "game/front")
        # rhi::copy_run is the renderer's (draw_vita.cpp's slot copies); the back's arena writes are memcpy (thread_rules.csv).
        self.assertEqual(owner_of("rhi::copy_run(unsigned char*, unsigned char const*, unsigned int)", rules), "render")
        self.assertEqual(owner_of("rhi::gxm::m17::StateShadow::diff()", rules), "render")
        self.assertEqual(owner_of("rhi::ArenaRange xd3d8::detail::(anonymous namespace)::write_indices<X>(int)", rules),
                         "recorder")
        self.assertEqual(owner_of("<SceGxm>", rules), "system")
        self.assertEqual(owner_of("game::recomp::generated::f_00159650(game::recomp::Cpu&)", rules), "translated")
        self.assertEqual(owner_of("something_new()", rules), "unknown")

    def test_census_counts_per_thread_time_syscalls_and_owners(self):
        with tempfile.TemporaryDirectory() as folder:
            symbols = build_capture(folder)
            result = census(folder, symbols, load_rules(RULES))
            self.assertAlmostEqual(result["frames"], 4.0)
            threads = {t["name"]: t for t in result["threads"]}
            self.assertAlmostEqual(threads["xbox thread"]["ms_per_frame"], 25.0)
            self.assertAlmostEqual(threads["d3d recorder"]["ms_per_frame"], 12.5)
            self.assertEqual(threads["d3d recorder"]["syscalls"], 2)
            self.assertAlmostEqual(threads["d3d recorder"]["syscall_ms_per_frame"], 15 / 4.0)
            self.assertNotIn("other", threads)   # another process
            # 60 samples over 150 ms of game-process thread time: 0.4 a millisecond; a frame is 4 of them.
            self.assertAlmostEqual(result["samples_per_ms"], 0.4)
            self.assertAlmostEqual(result["owners"]["game/front"], 30 / 0.4 / 4)
            self.assertAlmostEqual(result["owners"]["recorder"], 10 / 0.4 / 4)
            # SceLibKernel's 12 samples and the 8 below 0x40000000 (the kernel) are system.
            self.assertAlmostEqual(result["owners"]["system"], 20 / 0.4 / 4)
            self.assertAlmostEqual(result["module_totals"]["<kernel>"], 8 / 0.4 / 4)
            self.assertEqual(result["modules"]["<SceLibKernel>"][0][0], 0xE0001020)
            self.assertIn("SceLibKernel", markdown(result, 5, 3))


if __name__ == "__main__":
    unittest.main()
