// Spec M14-D10, D11 (integration_native): jsrf-native runs the game as the hybrid host's translation does. The hybrid
// host runs new_game.txt with every function's translation on (--recompiled all), and jsrf-native's run of the same
// script from a copy of the same warm snapshot must match its hash log frame for frame (--hash-compare) and reach the
// garage: once with no decompiled function on either host (--replacements none), and once with every one on (the
// hybrid host's replacements, the native host's overrides from the same lists, game/overrides/).
//
// jsrf-native is built by an x64 preset, this test by an x86 one, so it finds the executable through JSRF_NATIVE_EXE,
// or else in build/win-x64-release or build/win-x64-debug; with none, or without JSRF_XBE, it skips. Both builds must
// carry the translation of the same XBE (build.ps1 -Xbe), or jsrf-native refuses to start.
#include <doctest/doctest.h>
#include <windows.h>

#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>

#include "deterministic_run.h"
#include "integration_helpers.h"
#include "lockstep/hash_log.h"

namespace fs = std::filesystem;
using namespace integration;

namespace {

constexpr const char* kModeLine = "lockstep: deterministic mode, unpaced";
// 60 virtual seconds of new_game.txt: about 3,600 frames, to the garage.
constexpr unsigned kNativeVirtualSeconds = 60;
constexpr size_t kCompareFrames = 3500;

fs::path native_exe() {
    char* value = nullptr;
    size_t size = 0;
    fs::path from_env;
    if (_dupenv_s(&value, &size, "JSRF_NATIVE_EXE") == 0 && value) from_env = value;
    std::free(value);
    if (!from_env.empty()) return from_env;
    for (const char* preset : {"win-x64-release", "win-x64-debug"}) {
        const fs::path p = fs::path(JSRF_SOURCE_DIR) / "build" / preset / "host_native" / "jsrf-native.exe";
        if (fs::exists(p)) return p;
    }
    return {};
}

// One pairing: the hybrid host's run with `replacements`, then jsrf-native's compared with it.
void compare_hosts(const std::string& xbe, const fs::path& native, const std::wstring& replacements, const char* name) {
    INFO("pairing: ", name);
    const std::wstring script = L"--input-script " + quote_path(script_path("new_game.txt")) + L" --renderer null" +
                                replacements;
    RunOptions o;
    o.run_for = kNativeVirtualSeconds;
    const DeterministicRun hybrid =
        deterministic_run(xbe, std::string("jsrf_native_reference_") + name, script + L" --recompiled all", o);
    if (hybrid.log_text.find("has no translation of the game") != std::string::npos) {
        MESSAGE("this jsrf.exe was built without the translation (build it with -Xbe); skipping");
        return;
    }
    bool ok = check_run(hybrid, kModeLine, true);

    o.exe = native;
    const DeterministicRun run = deterministic_run(xbe, std::string("jsrf_native_run_") + name,
                                                   script + L" --hash-compare " + quote_path(hybrid.hashes), o);
    ok = check_run(run, kModeLine, true) && ok;
    CHECK(run.log_text.find("translation: ") != std::string::npos);   // jsrf-native's boot line
    CHECK(run.log_text.find("lockstep: diverged") == std::string::npos);
    std::string err;
    const std::optional<host::lockstep::HashLog> log = host::lockstep::parse_hash_log(read_all(run.hashes), err);
    REQUIRE_MESSAGE(log, run.hashes.string(), ": ", err);
    CHECK_MESSAGE(log->frames.size() >= kCompareFrames, "the native run ends at frame ", log->frames.size());
    ok = ok && log->frames.size() >= kCompareFrames;
    if (ok) {
        std::error_code ec;
        for (const fs::path& p : {hybrid.log, hybrid.hashes, run.log, run.hashes}) fs::remove(p, ec);
    }
}

}  // namespace

TEST_CASE("native: jsrf-native's run matches the hybrid host's --recompiled all run frame for frame (spec M14-D10)") {
    const std::string xbe = xbe_from_env();
    if (xbe.empty()) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    const fs::path native = native_exe();
    if (native.empty() || !fs::exists(native)) {
        MESSAGE("no jsrf-native.exe (set JSRF_NATIVE_EXE, or build an x64 preset with -Xbe); skipping");
        return;
    }
    compare_hosts(xbe, native, L" --replacements none", "none");
    compare_hosts(xbe, native, L"", "all");   // every decompiled function on, on both hosts (spec M14-D11)
}
