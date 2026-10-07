#pragma once
// Deterministic runs from a warm snapshot (spec M4b §5, amendment A10), shared by the lockstep test (test_lockstep.cpp)
// and the golden-frame test (test_render.cpp, spec M5 criterion 5): a normal boot that fills the Z: cache and reaches
// the garage makes the snapshot once per test process, and every run starts from its own copy of it. Moved from
// test_lockstep.cpp for M5, unchanged but for `inline`.
#include <doctest/doctest.h>
#include <windows.h>

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

#include "integration_helpers.h"
#include "lockstep/zcache.h"

namespace integration {

namespace fs = std::filesystem;

// Virtual seconds per deterministic run (ledger ruling for plan Task 8 Step 1). Measured with the unpaced hash-logged
// run: 75 virtual s gave only about 2,700 presented frames and 135 gave about 5,800; 4000 frames need about 105. 120 s
// gives about 7,190 frames (survey section 10.1).
inline constexpr unsigned kRunForVirtualSeconds = 120;
// Host seconds before a deterministic unpaced run counts as hung: twice the slowest measured hash-logged unpaced run,
// rounded up to a multiple of 30 (survey section 10.1: the slowest of five debug runs took 120.5 s; 2 * 120.5 = 241).
inline constexpr unsigned kDeterministicBootSeconds = 270;
// The same for a run with --stack-scrub (spec M11-D8), whose every row call goes through its A/B entry and, for a row
// that is not replaced, puts the original's bytes back for the call: twice the slowest measured scrubbed run, rounded
// up to a multiple of 30. On the debug build (2026-10-06) the pristine run of 120 virtual s took 269 s, and
// integration_diff's A/B run of 60 virtual s, which also compares every 64th call, 271 s.
inline constexpr unsigned kScrubbedBootSeconds = 570;
// The warm-up boot's length (survey section 8.4: the newest file of a cold boot is written 46.2 s in, plus 10 s,
// rounded up to 5 s, held to the 60 s minimum). The boot must reach the garage, which the test checks.
inline constexpr unsigned kWarmupSeconds = 60;

inline fs::path script_path(const char* name) {
    return fs::path(JSRF_SOURCE_DIR) / "tests" / "integration" / "inputs" / name;
}

inline std::wstring quote_path(const fs::path& p) {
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
inline WarmSnapshot g_snapshot;

inline const fs::path& warm_snapshot(const std::string& xbe) {
    if (!g_snapshot.folder.empty()) return g_snapshot.folder;
    const fs::path folder = unique_temp_path("jsrf_lockstep_warm");
    const fs::path log = unique_temp_path("jsrf_lockstep_warmup").replace_extension(".log");
    std::error_code ec;
    fs::remove_all(folder, ec);
    const std::wstring cmd = quote_path(JSRF_HOST_EXE) + L" --xbe " + quote_path(xbe) + L" --userdata " + quote_path(folder) +
                             L" --hidden-window --mute --run-for " + std::to_wstring(kWarmupSeconds) + L" --input-script " +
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
    fs::path userdata;   // kept only with RunOptions::keep_userdata
    std::string log_text;
    std::vector<LogLine> lines;
    double host_seconds = 0;
};

struct RunOptions {
    bool paced = false;
    bool hash_log = true;                       // criterion 5 of M4b measures pacing without one
    unsigned run_for = kRunForVirtualSeconds;   // virtual seconds
    fs::path userdata_from;                     // copied instead of the warm snapshot (M8: run B starts from run A's)
    bool keep_userdata = false;                 // the caller removes DeterministicRun::userdata
    unsigned timeout_s = 0;                     // host seconds before it counts as hung; 0 for the default below
    fs::path exe;                               // the host to run; empty for jsrf.exe (jsrf-native: spec M14-D10)
};

// One deterministic run from a fresh copy of the warm snapshot (amendment A10), or of `o.userdata_from`,
// --hidden-window, --run-for in virtual seconds, with `options`.
inline DeterministicRun deterministic_run(const std::string& xbe, const std::string& name, const std::wstring& options,
                                          const RunOptions& o) {
    DeterministicRun r;
    const fs::path userdata = unique_temp_path(name + "_ud");
    std::error_code ec;
    fs::remove_all(userdata, ec);
    fs::copy(o.userdata_from.empty() ? warm_snapshot(xbe) : o.userdata_from, userdata, fs::copy_options::recursive);
    const bool paced = o.paced, hash_log = o.hash_log;
    const unsigned run_for = o.run_for;
    r.log = unique_temp_path(name).replace_extension(".log");
    r.hashes = unique_temp_path(name + "_hashes").replace_extension(".txt");
    fs::remove(r.log, ec);
    fs::remove(r.hashes, ec);
    std::wstring cmd = quote_path(o.exe.empty() ? fs::path(JSRF_HOST_EXE) : o.exe) + L" --xbe " + quote_path(xbe) +
                       L" --userdata " + quote_path(userdata) + L" --hidden-window --mute --deterministic " +
                       (paced ? L"" : L"--unpaced ") + L"--run-for " + std::to_wstring(run_for) + L" " + options +
                       L" --log " + quote_path(r.log);
    if (hash_log) cmd += L" --hash-log " + quote_path(r.hashes);
    const auto start = std::chrono::steady_clock::now();
    const unsigned timeout_s = o.timeout_s != 0 ? o.timeout_s : paced ? run_for + 60 : kDeterministicBootSeconds;
    r.code = run(cmd, timeout_s * 1000);
    r.host_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    r.log_text = read_all(r.log);
    r.lines = parse_log(r.log_text);
    if (o.keep_userdata) r.userdata = userdata;
    else fs::remove_all(userdata, ec);
    MESSAGE(name, ": exit ", r.code, " after ", r.host_seconds, " s of host time");
    return r;
}

inline DeterministicRun deterministic_run(const std::string& xbe, const std::string& name, const std::wstring& options,
                                          bool paced = false, bool hash_log = true,
                                          unsigned run_for = kRunForVirtualSeconds) {
    RunOptions o;
    o.paced = paced;
    o.hash_log = hash_log;
    o.run_for = run_for;
    return deterministic_run(xbe, name, options, o);
}

// What every deterministic run must show (criteria 1, 2, 3 and 5): the mode line, a warm cache, no trap, crash or
// lockstep stop, the expected exit code, and, for the runs that go on to the garage, the stage marker. `ends_by_run_for`
// is false for the poke run, which the comparer stops (exit code 3).
inline bool check_run(const DeterministicRun& r, const char* mode_line, bool to_the_garage, DWORD expected_code = 0,
               bool ends_by_run_for = true) {
    bool run_ok = true;
    INFO("log: ", r.log.string());
    CHECK_RUN(r.code == expected_code, "exit code ", r.code, ", expected ", expected_code);
    CHECK_RUN(r.log_text.find(mode_line) != std::string::npos, "no `", mode_line, "` line");
    CHECK_RUN(r.log_text.find("lockstep: cold Z: cache") == std::string::npos, "the run saw a cold Z: cache");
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

}  // namespace integration
