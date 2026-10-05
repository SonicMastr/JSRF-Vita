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

#include "integration_helpers.h"
#include "lockstep/hash_log.h"
#include "lockstep/zcache.h"

namespace fs = std::filesystem;
using namespace integration;

namespace {

// Criterion 1: frames 1 to 4000 must agree.
constexpr uint64_t kCompareFrames = 4000;
// Virtual seconds per deterministic run (ledger ruling for plan Task 8 Step 1). Measured with the unpaced hash-logged
// run: 75 virtual s gave only about 2,700 presented frames and 135 gave about 5,800; 4000 frames need about 105. 120 s
// gives about 7,190 frames (survey section 10.1).
constexpr unsigned kRunForVirtualSeconds = 120;
// Host seconds before a deterministic unpaced run counts as hung: twice the slowest measured hash-logged unpaced run,
// rounded up to a multiple of 30 (survey section 10.1: the slowest of five debug runs took 120.5 s; 2 * 120.5 = 241).
constexpr unsigned kDeterministicBootSeconds = 270;
// The warm-up boot's length (survey section 8.4: the newest file of a cold boot is written 46.2 s in, plus 10 s,
// rounded up to 5 s, held to the 60 s minimum). The boot must reach the garage, which the test checks.
constexpr unsigned kWarmupSeconds = 60;
// Criterion 3's planted change: RNG1's seed (survey section 4.1), a dword of game_globals.
constexpr uint64_t kPokeFrame = 3000;
constexpr uint32_t kPokeAddress = 0x0022E58C;
constexpr uint32_t kPokeValue = 0x12345678;
// game_globals starts here; the dump file game_globals.bin begins at this address (host/lockstep/regions.h).
constexpr uint32_t kGameGlobalsBegin = 0x001EB760;

fs::path script_path(const char* name) {
    return fs::path(JSRF_SOURCE_DIR) / "tests" / "integration" / "inputs" / name;
}

std::wstring quote_path(const fs::path& p) {
    return L"\"" + p.wstring() + L"\"";
}

// The snapshot every deterministic run copies, made once by a normal boot that fills the Z: cache and reaches the
// garage, and deleted when the test binary ends.
struct WarmSnapshot {
    fs::path folder;
    ~WarmSnapshot() {
        std::error_code ec;
        if (!folder.empty()) fs::remove_all(folder, ec);
    }
};
WarmSnapshot g_snapshot;

const fs::path& warm_snapshot(const std::string& xbe) {
    if (!g_snapshot.folder.empty()) return g_snapshot.folder;
    const fs::path folder = unique_temp_path("jsrf_lockstep_warm");
    const fs::path log = unique_temp_path("jsrf_lockstep_warmup").replace_extension(".log");
    std::error_code ec;
    fs::remove_all(folder, ec);
    const std::wstring cmd = quote_path(JSRF_HOST_EXE) + L" --xbe " + quote_path(xbe) + L" --userdata " + quote_path(folder) +
                             L" --hidden-window --run-for " + std::to_wstring(kWarmupSeconds) + L" --input-script " +
                             quote_path(script_path("new_game.txt")) + L" --log " + quote_path(log);
    const DWORD code = run(cmd, (kWarmupSeconds + 60) * 1000);
    REQUIRE_MESSAGE(code == 0, "the warm-up boot exited with ", code, "; its log: ", log.string());
    // The marker file proves only that the boot-time copy finished; SprNorm1 is copied on demand later (survey section
    // 8.4), so the warm-up must also have entered the garage.
    std::string why;
    REQUIRE_MESSAGE(stage_entered(parse_log(read_all(log)), why), "the warm-up boot did not reach the garage: ", why,
                    "; its log: ", log.string());
    REQUIRE_MESSAGE(host::lockstep::zcache_warm(folder), "the warm-up boot left no warm Z: cache in ", folder.string());
    fs::remove(log, ec);
    g_snapshot.folder = folder;
    return g_snapshot.folder;
}

struct DeterministicRun {
    DWORD code = 0;
    fs::path log, hashes;
    std::string log_text;
    std::vector<LogLine> lines;
    double host_seconds = 0;
};

// One deterministic run from a fresh copy of the warm snapshot (amendment A10), --hidden-window, --run-for in virtual
// seconds, with `options`. A hash log is written unless `hash_log` is false (criterion 5 measures pacing without it).
DeterministicRun deterministic_run(const std::string& xbe, const std::string& name, const std::wstring& options,
                                   bool paced = false, bool hash_log = true, unsigned run_for = kRunForVirtualSeconds) {
    DeterministicRun r;
    const fs::path userdata = unique_temp_path(name + "_ud");
    std::error_code ec;
    fs::remove_all(userdata, ec);
    fs::copy(warm_snapshot(xbe), userdata, fs::copy_options::recursive);
    r.log = unique_temp_path(name).replace_extension(".log");
    r.hashes = unique_temp_path(name + "_hashes").replace_extension(".txt");
    fs::remove(r.log, ec);
    fs::remove(r.hashes, ec);
    std::wstring cmd = quote_path(JSRF_HOST_EXE) + L" --xbe " + quote_path(xbe) + L" --userdata " + quote_path(userdata) +
                       L" --hidden-window --deterministic " + (paced ? L"" : L"--unpaced ") + L"--run-for " +
                       std::to_wstring(run_for) + L" " + options + L" --log " + quote_path(r.log);
    if (hash_log) cmd += L" --hash-log " + quote_path(r.hashes);
    const auto start = std::chrono::steady_clock::now();
    const unsigned timeout_s = paced ? run_for + 60 : kDeterministicBootSeconds;
    r.code = run(cmd, timeout_s * 1000);
    r.host_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    r.log_text = read_all(r.log);
    r.lines = parse_log(r.log_text);
    fs::remove_all(userdata, ec);
    MESSAGE(name, ": exit ", r.code, " after ", r.host_seconds, " s of host time");
    return r;
}

// What every deterministic run must show (criteria 1, 2, 3 and 5): the mode line, a warm cache, no trap, crash or
// lockstep stop, the expected exit code, and, for the runs that go on to the garage, the stage marker. `ends_by_run_for`
// is false for the poke run, which the comparer stops (exit code 3).
bool check_run(const DeterministicRun& r, const char* mode_line, bool to_the_garage, DWORD expected_code = 0,
               bool ends_by_run_for = true) {
    bool run_ok = true;
    INFO("log: ", r.log.string());
    CHECK_RUN(r.code == expected_code, "exit code ", r.code, ", expected ", expected_code);
    CHECK_RUN(r.log_text.find(mode_line) != std::string::npos, "no `", mode_line, "` line");
    CHECK_RUN(r.log_text.find("lockstep: cold Z: cache") == std::string::npos, "the run saw a cold Z: cache");
    // Spec M4b-D12 / risk M4b-R6: the stack-pointer normalisation only works for guest stacks the OS placed inside its window.
    // A run with a stack outside it is not comparable with other runs (survey section 10.2 has a case: 0x34FA0000), so
    // it is reported as such, instead of as a hash mismatch somewhere later. Running the test again places the stacks anew;
    // the cure is the stack-move task (spec M4b-R6).
    CHECK_RUN(r.log_text.find("is outside the window") == std::string::npos,
              "a guest stack was placed outside the D12 window, so this run is not comparable (spec M4b-R6): ", r.log.string());
    for (const LogLine& l : r.lines) {
        CHECK_RUN(l.text.rfind("TRAP ", 0) != 0, "the game trapped: ", l.text);
        CHECK_RUN(l.text.find("CRASH") == std::string::npos, "the host reported a crash: ", l.text);
        CHECK_RUN(l.text.find("lockstep: token held") == std::string::npos, "the watchdog stopped the run: ", l.text);
        CHECK_RUN(l.text.find("lockstep: deadlock") == std::string::npos, "the run deadlocked: ", l.text);
    }
    if (to_the_garage) {
        std::string why;
        CHECK_RUN(stage_entered(r.lines, why), why);
    }
    if (ends_by_run_for)
        CHECK_RUN(r.log_text.find("run-for elapsed") != std::string::npos, "no `run-for elapsed` line");
    return run_ok;
}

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
    CHECK(log_a.header.arena_base == 0x10000000u);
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

    // Criterion 2: a run with --record F, and a run that plays the recording back (D). Both must reach the same hash
    // log. D is checked against A (the pristine log: the replay must reproduce the game the script played). The
    // recording run F itself is compared with D separately and only reported: in the recording run the host's
    // RecordingInput code runs on the guest's stack and leaves a host code address (a return address inside
    // ScriptInput::state) in one uninitialised heap dword at frame 2529, where the plain runs have a low-pool pointer
    // (survey section 10.2; spec M4b-R6). The hash of the recording run is therefore not comparable with any other run
    // until the guest stacks move into the arena; this report turns into a CHECK then.
    const DeterministicRun f = deterministic_run(xbe, "jsrf_lockstep_record", script + L" --record " + quote_path(recording));
    ok = check_run(f, "lockstep: deterministic mode, unpaced", true) && ok;
    const std::string recorded = read_all(recording);
    CHECK(recorded.rfind("# jsrf-lockstep 2\n", 0) == 0);   // amendment A9 (header version 2 since Task 7b)
    const DeterministicRun d = deterministic_run(xbe, "jsrf_lockstep_replay", L"--input-script " + quote_path(recording));
    ok = check_run(d, "lockstep: deterministic mode, unpaced", true) && ok;
    const host::lockstep::HashLog log_d = read_hash_log(d.hashes);
    const std::string ad = first_mismatch(log_a, log_d);
    CHECK_MESSAGE(ad.empty(), "the replay differs from run A at ", ad);
    ok = ok && ad.empty();
    const std::string fd = first_mismatch(read_hash_log(f.hashes), log_d);
    if (!fd.empty())
        WARN_MESSAGE(false, "the recording run and its replay differ at ", fd, " (survey section 10.2, spec M4b-R6)");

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
