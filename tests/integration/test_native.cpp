// Spec M14-D10, D11 (integration_native): jsrf-native runs the game as the hybrid host's translation does. The hybrid
// host runs new_game.txt with every function's translation on (--recompiled all), and jsrf-native's run of the same
// script from a copy of the same warm snapshot must match its hash log frame for frame (--hash-compare) and reach the
// garage: once with no decompiled function on either host (--replacements none), and once with every one on (the
// hybrid host's replacements, the native host's overrides from the same lists, game/overrides/).
//
// Spec M18-D1, D3: the same comparison over the committed routes garage_free_roam.txt (T1's) and dogenzaka_stage.txt,
// which reach the code a new game's garage talk never runs (free roam's state dispatch 0x00100770, the vtable row
// 0x001D1CBC, the rest of the garage tutorial, the Jet Set Radio broadcast and the first stage, Dogenzaka Hill). M18's
// pass rule 4 rests on them. jsrf-native also logs the scene signature (--scene-windows), so the hash compare shows that
// instrument leaves the run byte-identical, and its numbers show the routes landed in free roam and in the stage.
// (T1's rokkaku_stage.txt, now garage_skate.txt, never left the garage, notes/2026-10-18-recomp-table-coverage.md.)
//
// Spec M14-D10, M18-D7: save_game.txt with saving unlocked (integration_save's poke), compared the same way. Its save
// copies a 720-byte stack struct of its caller, unwritten fields included, into the heap (0x00067B60), so the guest
// stack bytes both hosts leave around host calls reach hashed memory there: the route guards that they stay the same
// (the stack switch's fixed registers and the save area's zeroed EAX and EDX, spec M14-D10).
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

// One of the committed routes (spec M18-D3), how long it runs, the frames it must reach (9,591, 25,475 and 5,995
// measured, notes/2026-10-18-recomp-table-coverage.md), the window of game ticks that lies in its scene (spec M18-D0;
// none for the save route, which no scene check needs), the host seconds each of its runs may take (the debug build's
// slowest, the hybrid host's --recompiled all, about 340 s for free roam (T1), 650 s for the stage and 100 s for the
// save on a busy machine, with room) and the options both hosts' runs add.
struct Route {
    const char* script;
    unsigned run_for;
    size_t frames;
    const char* window;   // nullptr: no scene signature
    unsigned timeout_s;
    const wchar_t* extra = L"";
};
constexpr Route kFreeRoam{"garage_free_roam.txt", 160, 9000, "t3600-4400", 900};
constexpr Route kStage{"dogenzaka_stage.txt", 425, 25000, "t24300-25300", 1800};
// Saving unlocked as integration_save unlocks it (spec M8-D2): game variable 0x1B3 poked at frame 4700.
constexpr Route kSave{"save_game.txt", 100, 5900, nullptr, 900, L" --poke *0x0022FCE0+0x7F34=0x80000001@4700"};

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
// scene signature, compared frame for frame. Returns the native run's draws a frame in the route's window (nullopt for
// a route with none).
std::optional<double> compare_route(const std::string& xbe, const fs::path& native, const Route& route) {
    // doctest prints a char* as an address
    const std::string script_name = route.script, window_name = route.window ? route.window : "";
    INFO("route: ", script_name);
    const std::wstring script =
        L"--input-script " + quote_path(script_path(route.script)) + L" --renderer null" + route.extra;
    RunOptions o;
    o.run_for = route.run_for;
    o.timeout_s = route.timeout_s;
    const std::string name = std::string(route.script).substr(0, std::string(route.script).find('.'));
    const DeterministicRun hybrid =
        deterministic_run(xbe, "jsrf_native_route_reference_" + name, script + L" --recompiled all", o);
    if (hybrid.log_text.find("has no translation of the game") != std::string::npos) {
        MESSAGE("this jsrf.exe was built without the translation (build it with -Xbe); skipping");
        return std::nullopt;
    }
    bool ok = check_run(hybrid, kModeLine, true);

    o.exe = native;
    const std::wstring window(window_name.begin(), window_name.end());
    const std::wstring scene = route.window ? L" --scene-windows " + window : L"";
    const DeterministicRun run = deterministic_run(xbe, "jsrf_native_route_" + name,
                                                   script + scene + L" --hash-compare " + quote_path(hybrid.hashes), o);
    ok = check_run(run, kModeLine, true) && ok;
    CHECK(run.log_text.find("lockstep: diverged") == std::string::npos);
    std::string err;
    const std::optional<host::lockstep::HashLog> log = host::lockstep::parse_hash_log(read_all(run.hashes), err);
    REQUIRE_MESSAGE(log, run.hashes.string(), ": ", err);
    CHECK_MESSAGE(log->frames.size() >= route.frames, "the native run ends at frame ", log->frames.size());
    ok = ok && log->frames.size() >= route.frames;
    std::optional<double> draws;
    if (route.window) {
        draws = scene_draws(run.log_text, route.window);
        CHECK_MESSAGE(draws, "no scene line for ", window_name, " in ", run.log.string());
        if (draws) MESSAGE(script_name, ": scene ", window_name, " draws ", *draws, " a frame");
        ok = ok && draws.has_value();
    }
    if (ok) {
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
    // The scenes are told apart (spec M18-D0): Dogenzaka Hill draws more a frame than garage free roam (216.7 and 86.7 a
    // frame in these windows on 2026-10-18; both last open TalkCam.bin, so the draws are what separates them).
    if (free_roam && stage) CHECK(*stage > *free_roam);
}

TEST_CASE("native: the save route with saving unlocked matches the hybrid host's --recompiled all run (M14-D10)") {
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
    compare_route(xbe, native, kSave);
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

TEST_CASE("draw thread: jsrf-native with --draw-thread serial matches the hybrid host's --recompiled all run (M19-D3)") {
    // Stage 1's pass rule: the draw jobs run on a worker that impersonates the game thread while it waits, so the
    // output is the inline draw's, frame for frame, with every decompiled function on.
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
    compare_hosts(xbe, native, L"", "draw_thread_serial", L" --draw-thread serial");
}

TEST_CASE("split updates: jsrf-native with --split-updates on leaves the hash log it leaves off (M25-D4)") {
    // Spec M25-D4: deterministic mode runs the split's second half after its first, on the game thread, with the
    // worker's tag, registers and guest stack, private state, staged appends and the merge: everything but the second
    // core. The route is fast_route213.txt, whose heavy scene (frames 1171-1441) has the split class's runs; the run must
    // split some and match the run without the split frame for frame.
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
    const std::wstring script =
        L"--input-script " + quote_path(script_path("fast_route213.txt")) + L" --renderer null";
    RunOptions o;
    o.exe = native;
    o.run_for = kNativeVirtualSeconds;
    const DeterministicRun off = deterministic_run(xbe, "jsrf_split_off", script, o);
    bool ok = check_run(off, kModeLine, true);
    const DeterministicRun on = deterministic_run(
        xbe, "jsrf_split_on", script + L" --split-updates on --hash-compare " + quote_path(off.hashes), o);
    ok = check_run(on, kModeLine, true) && ok;
    CHECK(on.log_text.find("lockstep: diverged") == std::string::npos);
    std::string err;
    const std::optional<host::lockstep::HashLog> log = host::lockstep::parse_hash_log(read_all(on.hashes), err);
    REQUIRE_MESSAGE(log, on.hashes.string(), ": ", err);
    CHECK_MESSAGE(log->frames.size() >= kCompareFrames, "the split run ends at frame ", log->frames.size());
    ok = ok && log->frames.size() >= kCompareFrames;
    // The exit line: "split updates: <runs> runs, <tasks> tasks (<n> on the worker); ...".
    const size_t start = on.log_text.find("split updates: on");   // the boot's line; the exit line comes after it
    const size_t at = start == std::string::npos ? start : on.log_text.find("split updates: ", start + 1);
    unsigned long long runs = 0;
    const bool counted =
        at != std::string::npos && sscanf_s(on.log_text.c_str() + at, "split updates: %llu runs", &runs) == 1;
    CHECK_MESSAGE(counted, "no split updates line in ", on.log.string());
    CHECK_MESSAGE(runs > 0, "no run was split: ", on.log.string());
    if (counted) MESSAGE("split runs: ", runs);
    ok = ok && runs > 0;
    if (ok) {
        std::error_code ec;
        for (const fs::path& p : {off.log, off.hashes, on.log, on.hashes}) fs::remove(p, ec);
    }
}

TEST_CASE("d3d front: jsrf-native with --d3d-front deferred and thread leaves the hash log and frames inline leaves (M26-D7)") {
    // Spec M26-D7: deferred mode logs every D3D call, with its captured bytes and the guest writes made at the call,
    // and runs the log on the game thread at each drain (each sync row, each Swap). A record that is not self-contained,
    // or a guest write that belongs at the call and was left to the log, changes the hash log or a frame's digest.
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
    const fs::path inline_digests = unique_temp_path("jsrf_front_inline_digests").replace_extension(".txt");
    const fs::path deferred_digests = unique_temp_path("jsrf_front_deferred_digests").replace_extension(".txt");
    const std::wstring script =
        L"--input-script " + quote_path(script_path("fast_route213.txt")) + L" --renderer null";
    RunOptions o;
    o.exe = native;
    o.run_for = kNativeVirtualSeconds;
    const DeterministicRun in =
        deterministic_run(xbe, "jsrf_front_inline", script + L" --frame-digest-log " + quote_path(inline_digests), o);
    bool ok = check_run(in, kModeLine, true);
    const DeterministicRun deferred = deterministic_run(
        xbe, "jsrf_front_deferred",
        script + L" --d3d-front deferred --frame-digest-log " + quote_path(deferred_digests) + L" --hash-compare " +
            quote_path(in.hashes),
        o);
    ok = check_run(deferred, kModeLine, true) && ok;
    CHECK(deferred.log_text.find("lockstep: diverged") == std::string::npos);
    std::string err;
    const std::optional<host::lockstep::HashLog> log =
        host::lockstep::parse_hash_log(read_all(deferred.hashes), err);
    REQUIRE_MESSAGE(log, deferred.hashes.string(), ": ", err);
    CHECK_MESSAGE(log->frames.size() >= kCompareFrames, "the deferred run ends at frame ", log->frames.size());
    ok = ok && log->frames.size() >= kCompareFrames;
    // Every frame's digest equal, and the run did log calls ("d3d front: deferred, calls <n> ...").
    const std::string a = read_all(inline_digests), b = read_all(deferred_digests);
    CHECK_MESSAGE(!a.empty(), "no frame digests in ", inline_digests.string());
    CHECK_MESSAGE(a == b, "the frame digests differ: ", inline_digests.string(), " ", deferred_digests.string());
    ok = ok && !a.empty() && a == b;
    // Spec M26-D7's race test: the front on its own thread with --deterministic moves no virtual time, so its frames
    // must be inline's too.
    const fs::path thread_digests = unique_temp_path("jsrf_front_thread_digests").replace_extension(".txt");
    const DeterministicRun threaded = deterministic_run(
        xbe, "jsrf_front_thread",
        script + L" --d3d-front thread --frame-digest-log " + quote_path(thread_digests) + L" --hash-compare " +
            quote_path(in.hashes),
        o);
    ok = check_run(threaded, kModeLine, true) && ok;
    CHECK(threaded.log_text.find("lockstep: diverged") == std::string::npos);
    const std::string t = read_all(thread_digests);
    CHECK_MESSAGE(a == t, "the frame digests differ: ", inline_digests.string(), " ", thread_digests.string());
    ok = ok && a == t;
    // The d3d front line's checks, in both runs: no record run outside a replay, no drain after which the game thread's
    // mirror was not the front's bindings, no store into the D3D globals from another thread.
    for (const DeterministicRun* run : {&deferred, &threaded}) {
        const size_t line = run->log_text.rfind("d3d front: ");
        REQUIRE_MESSAGE(line != std::string::npos, "no d3d front line in ", run->log.string());
        const std::string text = run->log_text.substr(line, run->log_text.find('\n', line) - line);
        for (const char* check : {" (0 outside a replay)", "mirror mismatches 0,", "fast-lock faults 0,",
                                  "stores off the game thread 0;"}) {
            CHECK_MESSAGE(text.find(check) != std::string::npos, "the d3d front line lacks '", check, "': ", text);
            ok = ok && text.find(check) != std::string::npos;
        }
    }
    const size_t at = deferred.log_text.rfind("d3d front: deferred, calls ");
    unsigned long long calls = 0;
    const bool counted =
        at != std::string::npos && sscanf_s(deferred.log_text.c_str() + at, "d3d front: deferred, calls %llu", &calls) == 1;
    CHECK_MESSAGE(counted, "no d3d front line in ", deferred.log.string());
    CHECK_MESSAGE(calls > 0, "no call was logged: ", deferred.log.string());
    if (counted) MESSAGE("logged calls: ", calls);
    ok = ok && calls > 0;
    if (ok) {
        std::error_code ec;
        for (const fs::path& p : {in.log, in.hashes, deferred.log, deferred.hashes, inline_digests, deferred_digests,
                                  threaded.log, threaded.hashes, thread_digests})
            fs::remove(p, ec);
    }
}
