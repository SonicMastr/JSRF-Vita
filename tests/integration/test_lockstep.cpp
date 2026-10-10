// Spec M4b §1 criteria 1, 2, 3 and 5 (§5, integration_lockstep). From one warm --userdata snapshot (made by this test's
// first boot; amendment A10: every run starts from its own copy), three deterministic unpaced runs of
// tests/integration/inputs/new_game.txt write identical hash logs to frame 4000; a recording made by the first and
// played back gives the same log; a run compared with the first, with one dword poked at frame 3000, stops there with
// exit code 3 naming the frame, tick and region, and tools/lockstep_diff.py names the poked address; and a paced
// deterministic run keeps the title's pacing. Needs JSRF_XBE. Run it on an otherwise idle machine (criterion 5).
#include <doctest/doctest.h>
#include <windows.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "deterministic_run.h"
#include "integration_helpers.h"
#include "lockstep/hash_log.h"

namespace fs = std::filesystem;
using namespace integration;

namespace {

// Criterion 1: frames 1 to 4000 must agree.
constexpr uint64_t kCompareFrames = 4000;
// Criterion 3's planted change: RNG1's seed (survey section 4.1), a dword of game_globals.
constexpr uint64_t kPokeFrame = 3000;
constexpr uint32_t kPokeAddress = 0x0022E58C;
constexpr uint32_t kPokeValue = 0x12345678;
// game_globals starts here; the dump file game_globals.bin begins at this address (host_common/lockstep/regions.h).
constexpr uint32_t kGameGlobalsBegin = 0x001EB760;

host::lockstep::HashLog read_hash_log(const fs::path& file) {
    std::string err;
    std::optional<host::lockstep::HashLog> log = host::lockstep::parse_hash_log(read_all(file), err);
    REQUIRE_MESSAGE(log, file.string(), ": ", err);
    return *log;
}

// The first of frames 1..kCompareFrames where `b` differs from `a` (its number and the regions that differ), or "".
std::string first_mismatch(const host::lockstep::HashLog& a, const host::lockstep::HashLog& b) {
    if (a.frames.size() < kCompareFrames || b.frames.size() < kCompareFrames)
        return "a log ends before frame 4000 (" + std::to_string(a.frames.size()) + " and " +
               std::to_string(b.frames.size()) + " frames)";
    for (size_t i = 0; i < kCompareFrames; ++i) {
        const host::lockstep::FrameRecord& x = a.frames[i];
        const host::lockstep::FrameRecord& y = b.frames[i];
        if (x.frame != y.frame) return "frame numbers differ at line " + std::to_string(i + 3);
        std::string regions;
        for (size_t k = 0; k < x.hashes.size() && k < y.hashes.size(); ++k) {
            if (x.hashes[k].hash != y.hashes[k].hash) regions += " " + x.hashes[k].region;
        }
        if (!regions.empty() || x.tick != y.tick)
            return "frame " + std::to_string(x.frame) + " (ticks " + std::to_string(x.tick) + " and " +
                   std::to_string(y.tick) + "):" + regions;
    }
    return "";
}

// Runs tools/lockstep_diff.py on two dump folders and returns (exit code, first output line).
std::pair<int, std::string> lockstep_diff(const fs::path& a, const fs::path& b) {
    const fs::path tool = fs::path(JSRF_SOURCE_DIR) / "tools" / "lockstep_diff.py";
    // _wpopen runs the line through cmd.exe, which strips one pair of outer quotes: hence the extra pair.
    const std::wstring cmd =
        L"\"" + quote_path(fs::path(JSRF_PYTHON)) + L" " + quote_path(tool) + L" " + quote_path(a) + L" " + quote_path(b) + L"\"";
    FILE* pipe = _wpopen(cmd.c_str(), L"rt");
    REQUIRE(pipe != nullptr);
    char buffer[512] = {};
    std::string first;
    if (std::fgets(buffer, sizeof buffer, pipe)) first = trim(buffer);
    while (std::fgets(buffer, sizeof buffer, pipe)) {
    }
    return {_pclose(pipe), first};
}

}  // namespace

TEST_CASE("lockstep: deterministic runs agree to frame 4000, a recording replays identically, and a planted change is "
          "found (spec M4b criteria 1, 2, 3)") {
    const std::string xbe = xbe_from_env();
    if (xbe.empty()) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    const std::wstring script = L"--input-script " + quote_path(script_path("new_game.txt"));
    const fs::path recording = unique_temp_path("jsrf_lockstep_recording").replace_extension(".txt");
    const fs::path dump_b = unique_temp_path("jsrf_lockstep_dump_b");
    const fs::path dump_e = unique_temp_path("jsrf_lockstep_dump_e");
    std::error_code ec;
    for (const fs::path& folder : {dump_b, dump_e}) {
        fs::remove_all(folder, ec);
        fs::create_directories(folder);
    }

    // Criterion 1: three runs of the script (B also dumps frame 3000 for criterion 3).
    const DeterministicRun a = deterministic_run(xbe, "jsrf_lockstep_a", script);
    const DeterministicRun b = deterministic_run(
        xbe, "jsrf_lockstep_b",
        script + L" --dump-frame " + std::to_wstring(kPokeFrame) + L" --dump-dir " + quote_path(dump_b));
    const DeterministicRun c = deterministic_run(xbe, "jsrf_lockstep_c", script);
    bool ok = check_run(a, "lockstep: deterministic mode, unpaced", true);
    ok = check_run(b, "lockstep: deterministic mode, unpaced", true) && ok;
    ok = check_run(c, "lockstep: deterministic mode, unpaced", true) && ok;
    const host::lockstep::HashLog log_a = read_hash_log(a.hashes);
    CHECK(log_a.header.deterministic);
    CHECK(log_a.header.zcache_warm);
    CHECK(log_a.header.arena_base == 0x02000000u);
    REQUIRE(!log_a.frames.empty());
    MESSAGE("run A: ", log_a.frames.size(), " frames; frame 1 tick ", log_a.frames.front().tick, ", frame ",
            log_a.frames.back().frame, " tick ", log_a.frames.back().tick);
    if (log_a.frames.size() >= kCompareFrames)
        MESSAGE("run A: frame ", kCompareFrames, " tick ", log_a.frames[kCompareFrames - 1].tick);
    const std::string ab = first_mismatch(log_a, read_hash_log(b.hashes));
    const std::string ac = first_mismatch(log_a, read_hash_log(c.hashes));
    CHECK_MESSAGE(ab.empty(), "runs A and B differ at ", ab);
    CHECK_MESSAGE(ac.empty(), "runs A and C differ at ", ac);
    ok = ok && ab.empty() && ac.empty();

    // Criterion 2: a run with --record F, and a run that plays the recording back (D). Both must write run A's hash log:
    // the replay reproduces the game the script played, and recording changes nothing the game can see. Before spec
    // M4b-D13 the recording run differed at frame 2529, because RecordingInput ran on the guest's stack and left a host
    // return address in an uninitialised heap dword (survey section 10.2); host code now runs on its own stack.
    const DeterministicRun f = deterministic_run(xbe, "jsrf_lockstep_record", script + L" --record " + quote_path(recording));
    ok = check_run(f, "lockstep: deterministic mode, unpaced", true) && ok;
    const std::string recorded = read_all(recording);
    CHECK(recorded.rfind("# jsrf-lockstep 3\n", 0) == 0);   // amendment A9; version 3 names the host (M14-D10)
    const DeterministicRun d = deterministic_run(xbe, "jsrf_lockstep_replay", L"--input-script " + quote_path(recording));
    ok = check_run(d, "lockstep: deterministic mode, unpaced", true) && ok;
    const host::lockstep::HashLog log_d = read_hash_log(d.hashes);
    const std::string ad = first_mismatch(log_a, log_d);
    CHECK_MESSAGE(ad.empty(), "the replay differs from run A at ", ad);
    ok = ok && ad.empty();
    const std::string af = first_mismatch(log_a, read_hash_log(f.hashes));
    CHECK_MESSAGE(af.empty(), "the recording run differs from run A at ", af);
    ok = ok && af.empty();

    // Criterion 3: compared with A, with RNG1's seed poked at frame 3000 (and that frame dumped).
    char poke[64];
    std::snprintf(poke, sizeof poke, "0x%08X=0x%08X@%llu", kPokeAddress, kPokeValue,
                  static_cast<unsigned long long>(kPokeFrame));
    const DeterministicRun e = deterministic_run(
        xbe, "jsrf_lockstep_poke",
        script + L" --hash-compare " + quote_path(a.hashes) + L" --poke " + fs::path(poke).wstring() + L" --dump-frame " +
            std::to_wstring(kPokeFrame) + L" --dump-dir " + quote_path(dump_e),
        /*paced=*/false, /*hash_log=*/false);
    ok = check_run(e, "lockstep: deterministic mode, unpaced", false, /*expected_code=*/3, /*ends_by_run_for=*/false) &&
         ok;
    REQUIRE(log_a.frames.size() >= kPokeFrame);
    const std::string expected_line = "lockstep: diverged at frame " + std::to_string(kPokeFrame) + " (tick " +
                                      std::to_string(log_a.frames[kPokeFrame - 1].tick) + ") in game_globals";
    CHECK_MESSAGE(e.log_text.find(expected_line) != std::string::npos, "no `", expected_line, "` line");
    ok = ok && e.log_text.find(expected_line) != std::string::npos;
    // B's dump holds the unpoked value at the poked address.
    const std::string globals = read_all(dump_b / "game_globals.bin");
    const uint32_t offset = kPokeAddress - kGameGlobalsBegin;   // inside game_globals.bin
    REQUIRE(globals.size() >= offset + 4);
    uint32_t original = 0;
    std::memcpy(&original, globals.data() + offset, 4);
    char diff_line[160];
    std::snprintf(diff_line, sizeof diff_line, "first difference at 0x%08X (game_globals +0x%X): 0x%08X vs 0x%08X",
                  kPokeAddress, offset, original, kPokeValue);
    const auto [diff_code, diff_output] = lockstep_diff(dump_b, dump_e);
    CHECK(diff_code == 1);
    CHECK(diff_output == diff_line);
    ok = ok && diff_code == 1 && diff_output == diff_line;

    // A passing run leaves nothing behind; a failing one keeps its logs and names them.
    for (const DeterministicRun* r : {&a, &b, &c, &f, &d, &e}) {
        if (ok) {
            fs::remove(r->log, ec);
            fs::remove(r->hashes, ec);
        } else {
            MESSAGE("kept: ", r->log.string(), " and ", r->hashes.string());
        }
    }
    if (ok) {
        fs::remove(recording, ec);
        fs::remove_all(dump_b, ec);   // dumps hold game memory: never kept in the repository, and not left in temp either
        fs::remove_all(dump_e, ec);
    } else {
        MESSAGE("kept: ", recording.string(), ", ", dump_b.string(), " and ", dump_e.string(),
                " (the dumps hold game memory: delete them when done)");
    }
}

TEST_CASE("lockstep: a paced deterministic run keeps the title's pacing (spec M4b criterion 5)") {
    const std::string xbe = xbe_from_env();
    if (xbe.empty()) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    // The M3b title run: an empty script, 60 s, no hash log (criterion 5 is about pacing alone).
    const DeterministicRun r =
        deterministic_run(xbe, "jsrf_lockstep_paced", L"--input-script " + quote_path(script_path("none.txt")),
                          /*paced=*/true, /*hash_log=*/false, /*run_for=*/60);
    bool ok = check_run(r, "lockstep: deterministic mode, paced", false);
    uint64_t title_ms = 0;
    for (const LogLine& l : r.lines) {
        const std::string path = title_open(l.text);
        if (!path.empty() && is_title_file(path)) {
            title_ms = l.ms;
            break;
        }
    }
    CHECK_MESSAGE(title_ms != 0, "no Title*.dat open in the log");
    ok = ok && title_ms != 0;
    const int lines = check_title_pacing(r.lines, title_ms, ok);
    CHECK_MESSAGE(lines > 0, "no pacing line after the title open");
    ok = ok && lines > 0;
    std::error_code ec;
    if (ok) fs::remove(r.log, ec);
    else MESSAGE("kept: ", r.log.string());
}
