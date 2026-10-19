// Spec M14-D10, D11 (integration_native): jsrf-native runs the game as the hybrid host's translation does. The hybrid
// host runs new_game.txt with every function's translation on (--recompiled all), and jsrf-native's run of the same
// script from a copy of the same warm snapshot must match its hash log frame for frame (--hash-compare) and reach the
// garage: once with no decompiled function on either host (--replacements none), and once with every one on (the
// hybrid host's replacements, the native host's overrides from the same lists, game/overrides/).
//
// Spec M18-D1, D3: the same comparison over T1's committed routes, garage_free_roam.txt and rokkaku_stage.txt, which
// reach the code a new game's garage never runs (free roam's state dispatch 0x00100770, the vtable row 0x001D1CBC, the
// stage). M18's pass rule 4 rests on them. jsrf-native also logs the scene signature (--scene-windows), so the hash
// compare shows that instrument leaves the run byte-identical, and its numbers show the routes landed in free roam and
// in the stage.
//
// jsrf-native is built by an x64 preset, this test by an x86 one, so it finds the executable through JSRF_NATIVE_EXE,
// or else in build/win-x64-debug; with neither, or without JSRF_XBE, it skips. Both builds must
// carry the translation of the same XBE (build.ps1 -Xbe), or jsrf-native refuses to start.
#include <doctest/doctest.h>
#include <windows.h>

#include <cstdio>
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
    const fs::path p = fs::path(JSRF_SOURCE_DIR) / "build" / "win-x64-debug" / "host_native" / "jsrf-native.exe";
    if (fs::exists(p)) return p;
    return {};
}

// One pairing: the hybrid host's run with `replacements`, then jsrf-native's compared with it, with `native_extra`
// on jsrf-native's command line only.
void compare_hosts(const std::string& xbe, const fs::path& native, const std::wstring& replacements, const char* name,
                   const std::wstring& native_extra = L"") {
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
    const DeterministicRun run =
        deterministic_run(xbe, std::string("jsrf_native_run_") + name,
                          script + native_extra + L" --hash-compare " + quote_path(hybrid.hashes), o);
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

// One of T1's committed routes (spec M18-D3), how long it runs, the frames it must reach (T1 measured 9,591 and 11,389,
// notes/2026-10-18-recomp-table-coverage.md), and the window of game ticks that lies in its scene (spec M18-D0).
struct Route {
    const char* script;
    unsigned run_for;
    size_t frames;
    const char* window;
};
constexpr Route kFreeRoam{"garage_free_roam.txt", 160, 9000, "t3600-4400"};
constexpr Route kStage{"rokkaku_stage.txt", 190, 11000, "t5500-6500"};
// A debug build's longest run of either route: the hybrid host's --recompiled all, about 340 s (T1), with room.
constexpr unsigned kRouteTimeoutSeconds = 900;

// The draws a frame of the window's scene line, "scene <w>: draws <x> a frame, ..."; nullopt without one.
std::optional<double> scene_draws(const std::string& log_text, const char* window) {
    const std::string key = std::string("scene ") + window + ": draws ";
    const size_t at = log_text.find(key);
    if (at == std::string::npos) return std::nullopt;
    double draws = 0;
    if (sscanf_s(log_text.c_str() + at + key.size(), "%lf", &draws) != 1) return std::nullopt;
    return draws;
}

// The route on the hybrid host with every translation and every decompiled function on, then on jsrf-native with the
// scene signature, compared frame for frame. Returns the native run's draws a frame in the route's window.
std::optional<double> compare_route(const std::string& xbe, const fs::path& native, const Route& route) {
    const std::string script_name = route.script, window_name = route.window;   // doctest prints a char* as an address
    INFO("route: ", script_name);
    const std::wstring script = L"--input-script " + quote_path(script_path(route.script)) + L" --renderer null";
    RunOptions o;
    o.run_for = route.run_for;
    o.timeout_s = kRouteTimeoutSeconds;
    const std::string name = std::string(route.script).substr(0, std::string(route.script).find('.'));
    const DeterministicRun hybrid =
        deterministic_run(xbe, "jsrf_native_route_reference_" + name, script + L" --recompiled all", o);
    if (hybrid.log_text.find("has no translation of the game") != std::string::npos) {
        MESSAGE("this jsrf.exe was built without the translation (build it with -Xbe); skipping");
        return std::nullopt;
    }
    bool ok = check_run(hybrid, kModeLine, true);

    o.exe = native;
    const std::wstring window(route.window, route.window + std::char_traits<char>::length(route.window));
    const DeterministicRun run = deterministic_run(
        xbe, "jsrf_native_route_" + name,
        script + L" --scene-windows " + window + L" --hash-compare " + quote_path(hybrid.hashes), o);
    ok = check_run(run, kModeLine, true) && ok;
    CHECK(run.log_text.find("lockstep: diverged") == std::string::npos);
    std::string err;
    const std::optional<host::lockstep::HashLog> log = host::lockstep::parse_hash_log(read_all(run.hashes), err);
    REQUIRE_MESSAGE(log, run.hashes.string(), ": ", err);
    CHECK_MESSAGE(log->frames.size() >= route.frames, "the native run ends at frame ", log->frames.size());
    ok = ok && log->frames.size() >= route.frames;
    const std::optional<double> draws = scene_draws(run.log_text, route.window);
    CHECK_MESSAGE(draws, "no scene line for ", window_name, " in ", run.log.string());
    if (draws) MESSAGE(script_name, ": scene ", window_name, " draws ", *draws, " a frame");
    if (ok && draws) {
        std::error_code ec;
        for (const fs::path& p : {hybrid.log, hybrid.hashes, run.log, run.hashes}) fs::remove(p, ec);
    }
    return draws;
}

}  // namespace

TEST_CASE("native: the free-roam and stage routes match the hybrid host's --recompiled all run (spec M18-D3, D1)") {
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
    const std::optional<double> free_roam = compare_route(xbe, native, kFreeRoam);
    const std::optional<double> stage = compare_route(xbe, native, kStage);
    // The scenes are told apart (spec M18-D0): Rokkaku-dai Heights draws more a frame than garage free roam (212 and 81
    // a tick in the M18 trace's private route, facts §3; 112.3 and 86.7 a frame in these windows on 2026-10-18).
    if (free_roam && stage) CHECK(*stage > *free_roam);
}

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

TEST_CASE("native: jsrf-native with the recorder thread matches the hybrid host's inline run frame for frame (M18-D9)") {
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
    // Spec M18-D9: the recorder thread runs no guest code and reads no guest memory, so the guest's hash log is the
    // inline run's whatever the thread's timing.
    compare_hosts(xbe, native, L"", "thread", L" --d3d-recorder thread");
}
