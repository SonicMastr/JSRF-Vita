// The CRI glue deterministic mode replaces (spec M4b-D6, amendment A1; survey §9.1), with fake XAPI functions and a
// buffer standing in for CRI's globals. Each case lists the calls the original makes (survey §9.1 listing) minus the
// one deterministic mode drops.
#include <doctest/doctest.h>

#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "lockstep/cri_glue.h"
#include "../support/temp_path.h"

using namespace host::lockstep;

namespace {

// Guest 0x0025E000-0x0027E000: CRI's globals 0x0025EF8C-0x0025EFC4, the handles and saved priority at
// 0x0027D0E0-0x0027D0F8, and D3D's vblank counter 0x00265174.
constexpr uint32_t kWindowBase = 0x0025E000;
constexpr uint32_t kWindowSize = 0x20000;
std::vector<uint8_t> g_window(kWindowSize);
std::vector<std::string> g_calls;
int32_t g_priority_to_report = 0;
int g_resumes_until_clear = -1;   // the fake server clears the flag at this resume; -1: never
bool g_clear_on_zero_delay = false;   // the fake server clears the flag when the caller hands it the token (delay 0)
constexpr int32_t kFakeSetPriorityResult = 7;   // what the fake SetThreadPriority returns (the original returns it in EAX)

uint32_t* dword_at(uint32_t address) {
    REQUIRE((address >= kWindowBase && address + 4 <= kWindowBase + kWindowSize));
    return reinterpret_cast<uint32_t*>(&g_window[address - kWindowBase]);
}

std::string hex(uint32_t handle) {
    char text[16];
    std::snprintf(text, sizeof text, "%08X", unsigned(handle));
    return text;
}

int32_t fake_get_priority(uint32_t thread) {
    g_calls.push_back("get " + hex(thread));
    return g_priority_to_report;
}

int32_t fake_set_priority(uint32_t thread, int32_t priority) {
    g_calls.push_back("set " + hex(thread) + " " + std::to_string(priority));
    return kFakeSetPriorityResult;
}

uint32_t fake_resume(uint32_t thread) {
    g_calls.push_back("resume " + hex(thread));
    if (g_resumes_until_clear > 0 && --g_resumes_until_clear == 0) *dword_at(kCriServerFlag) = 0;
    return 1;
}

uint32_t fake_suspend(uint32_t thread) {
    g_calls.push_back("suspend " + hex(thread));
    return 0;
}

void fake_report_error(uint32_t message) {
    char text[32];
    std::snprintf(text, sizeof text, "error %08X", unsigned(message));
    g_calls.push_back(text);
}

uint64_t g_virtual_now = 0;

void XBOXAPI fake_wait_for_next_field() {
    g_calls.push_back("field");
    ++*dword_at(kVblankCounter);   // the vblank DPC runs at the field start
    g_virtual_now += 16'683'333;   // and the clock moved one field on
}

uint64_t fake_virtual_now() {
    return g_virtual_now;
}

void fake_delay(int64_t relative_100ns) {
    g_calls.push_back("delay " + std::to_string(relative_100ns));
    if (relative_100ns == 0 && g_clear_on_zero_delay) *dword_at(kCriServerFlag) = 0;
}

void reset(uint32_t handshake_rounds = kHandshakeRounds, bool resume_idle_counter = true) {
    std::fill(g_window.begin(), g_window.end(), uint8_t(0));
    g_calls.clear();
    g_resumes_until_clear = -1;
    g_clear_on_zero_delay = false;
    *dword_at(kCriLockPriority) = 15;                // 0x0013B330's defaults
    *dword_at(kCriServerPriority) = uint32_t(-15);
    *dword_at(kCriServerThread) = 0x1234;            // the server thread's handle
    CriGlueServices s;
    s.get_thread_priority = &fake_get_priority;
    s.set_thread_priority = &fake_set_priority;
    s.resume_thread = &fake_resume;
    s.suspend_thread = &fake_suspend;
    s.report_error = &fake_report_error;
    s.wait_for_next_field = &fake_wait_for_next_field;
    s.delay_100ns = &fake_delay;
    s.dword_at = &dword_at;
    s.virtual_now_ns = &fake_virtual_now;
    s.handshake_rounds = handshake_rounds;
    s.resume_idle_counter = resume_idle_counter;
    g_virtual_now = 1'000'000;
    set_cri_glue_services(s);
}

}  // namespace

TEST_CASE("cri_lock raises the caller to the lock priority and never resumes the idle counter (0x0013B0A0)") {
    reset();
    g_priority_to_report = 3;
    cri_lock();
    CHECK(g_calls == std::vector<std::string>{"get FFFFFFFE", "set FFFFFFFE 15"});   // -2: the calling thread
    CHECK(*dword_at(kCriSavedPriority) == 3);
    CHECK(*dword_at(kCriLockDepth) == 1);
    g_calls.clear();
    cri_lock();   // nested: only counts
    CHECK(g_calls.empty());
    CHECK(*dword_at(kCriLockDepth) == 2);
}

TEST_CASE("cri_unlock restores the saved priority on the outermost unlock and never suspends (0x0013B0E0)") {
    reset();
    *dword_at(kCriLockDepth) = 2;
    *dword_at(kCriSavedPriority) = 3;
    cri_unlock();
    CHECK(g_calls.empty());
    CHECK(*dword_at(kCriLockDepth) == 1);
    cri_unlock();
    CHECK(g_calls == std::vector<std::string>{"set FFFFFFFE 3"});
    CHECK(*dword_at(kCriLockDepth) == 0);
}

TEST_CASE("cri_server_handshake hands the token to the boosted server with a zero-length delay first (amendment A13)") {
    reset();
    g_clear_on_zero_delay = true;   // the server runs during the zero-length delay and clears the flag
    CHECK(cri_server_handshake() == kFakeSetPriorityResult);   // the last SetThreadPriority's result, as in EAX
    const std::vector<std::string> expected = {
        "set 00001234 15", "resume 00001234", "delay 0",   // no 100 us delay: the flag is clear
        "set 00001234 -15"};                              // back to the server's own priority
    CHECK(g_calls == expected);
}

TEST_CASE("cri_server_handshake falls back to the 100 us delay while the flag stays set after the hand-off") {
    reset();
    g_resumes_until_clear = 3;
    cri_server_handshake();
    const std::vector<std::string> expected = {
        "set 00001234 15", "resume 00001234", "delay 0", "delay -1000",
        "set 00001234 15", "resume 00001234", "delay 0", "delay -1000",
        "set 00001234 15", "resume 00001234",   // the flag is clear now
        "set 00001234 -15"};                   // back to the server's own priority
    CHECK(g_calls == expected);
}

TEST_CASE("cri_server_handshake reports the original's error when the rounds run out (0x0013B150)") {
    reset(/*handshake_rounds=*/3);
    CHECK(cri_server_handshake() == kFakeSetPriorityResult);
    const std::vector<std::string> expected = {
        "set 00001234 15", "resume 00001234", "delay 0", "delay -1000",
        "set 00001234 15", "resume 00001234", "delay 0", "delay -1000",
        "set 00001234 15", "resume 00001234",
        "error 001DF060", "set 00001234 -15"};
    CHECK(g_calls == expected);
}

TEST_CASE("vblank_counter_read returns at once when the counter may already have moved (pre-flight P2)") {
    reset();
    *dword_at(kVblankCounter) = 41;
    CHECK(vblank_counter_read() == 41);   // the first call: no wait
    CHECK(g_calls.empty());
    g_virtual_now += 1000;                // virtual time moved (the frame ran on): the counter may have moved
    CHECK(vblank_counter_read() == 41);
    CHECK(g_calls.empty());
}

TEST_CASE("vblank_counter_read called again with the clock unchanged waits for the next field (amendment A1)") {
    reset();
    *dword_at(kVblankCounter) = 41;
    CHECK(vblank_counter_read() == 41);   // the caller compares with game+0x87D0 and spins
    CHECK(vblank_counter_read() == 42);   // nothing ran in between: wait for the field, which moved the counter
    CHECK(g_calls == std::vector<std::string>{"field"});
    g_virtual_now += 1000;                // the game ran its next tick
    CHECK(vblank_counter_read() == 42);   // the clock moved since the last return: no wait
    CHECK(g_calls == std::vector<std::string>{"field"});
}

// ---- Normal mode: real host threads take CRI's lock at once, which the Xbox's one CPU never let them do.

namespace {

// Each test thread's priority, as the fake XAPI functions see the calling thread (handle -2).
thread_local int32_t t_priority = 0;
std::mutex g_calls_lock;

int32_t threaded_get_priority(uint32_t) {
    return t_priority;
}
int32_t threaded_set_priority(uint32_t, int32_t priority) {
    t_priority = priority;
    return 1;
}
uint32_t threaded_resume(uint32_t thread) {
    const std::lock_guard<std::mutex> guard(g_calls_lock);
    g_calls.push_back("resume " + hex(thread));
    return 1;
}
uint32_t threaded_suspend(uint32_t thread) {
    const std::lock_guard<std::mutex> guard(g_calls_lock);
    g_calls.push_back("suspend " + hex(thread));
    return 0;
}

void reset_threaded(bool resume_idle_counter = true) {
    reset();
    *dword_at(0x0027D0E0) = 0x5678;   // the idle counter's handle
    CriGlueServices s;
    s.get_thread_priority = &threaded_get_priority;
    s.set_thread_priority = &threaded_set_priority;
    s.resume_thread = &threaded_resume;
    s.suspend_thread = &threaded_suspend;
    s.dword_at = &dword_at;
    s.resume_idle_counter = resume_idle_counter;
    set_cri_glue_services(s);
}

// Runs `a` on one thread and `b` on another, one step at a time in the order `turns` names them ('a' or 'b'), and
// returns the two threads' priorities afterwards. Each thread starts at its own priority.
struct Interleaving {
    int32_t a_priority = 0;
    int32_t b_priority = 0;
};
Interleaving interleave(const std::vector<void (*)()>& a, const std::vector<void (*)()>& b, const std::string& turns,
                        int32_t a_start, int32_t b_start) {
    std::mutex m;
    std::condition_variable cv;
    size_t turn = 0;
    Interleaving out;
    auto run = [&](char me, const std::vector<void (*)()>& steps, int32_t start, int32_t& result) {
        t_priority = start;
        size_t next = 0;
        while (next < steps.size()) {
            std::unique_lock<std::mutex> lock(m);
            cv.wait(lock, [&] { return turns[turn] == me; });
            lock.unlock();
            steps[next++]();
            lock.lock();
            ++turn;
            cv.notify_all();
        }
        result = t_priority;
    };
    std::thread ta(run, 'a', std::cref(a), a_start, std::ref(out.a_priority));
    std::thread tb(run, 'b', std::cref(b), b_start, std::ref(out.b_priority));
    ta.join();
    tb.join();
    return out;
}

}  // namespace

TEST_CASE("normal mode: interleaved CRI locks give each thread its own priority back (the 2026-10-07 title stall)") {
    // A locks, B locks, A unlocks, B unlocks. The original keeps one depth and one saved priority for everyone, so B's
    // outermost unlock gave B the priority A had saved and left A at 15, where 0x001437B0's "unlock while my priority is
    // 15" loop then spun for good. Per-thread bookkeeping gives each its own back.
    reset_threaded();
    const Interleaving after =
        interleave({&cri_lock_threaded, &cri_unlock_threaded}, {&cri_lock_threaded, &cri_unlock_threaded}, "abab", 0, 1);
    CHECK(after.a_priority == 0);
    CHECK(after.b_priority == 1);
    CHECK(*dword_at(kCriLockDepth) == 0);
    // The idle counter is resumed when the lock is first taken and suspended when nobody holds it, as the original does.
    CHECK(g_calls == std::vector<std::string>{"resume 00005678", "suspend 00005678"});
}

TEST_CASE("normal mode: dormant unused CRI counter preserves nested locks and each caller's priority") {
    reset_threaded(false);
    const Interleaving after = interleave(
        {&cri_lock_threaded, &cri_lock_threaded, &cri_unlock_threaded, &cri_unlock_threaded},
        {&cri_lock_threaded, &cri_unlock_threaded}, "aababa", 2, -1);
    CHECK(after.a_priority == 2);
    CHECK(after.b_priority == -1);
    CHECK(*dword_at(kCriLockDepth) == 0);
    CHECK(g_calls.empty());
    CHECK(*dword_at(0x0025EFA8) == 0);
}

TEST_CASE("dormant idle counter policy still resumes the CRI audio server and restores its priority") {
    reset(3, false);
    g_resumes_until_clear = 1;
    CHECK(cri_server_handshake() == kFakeSetPriorityResult);
    CHECK(*dword_at(kCriServerFlag) == 0);
    CHECK(g_calls == std::vector<std::string>{"set 00001234 15", "resume 00001234", "set 00001234 -15"});
}

TEST_CASE("normal mode: unlocking while the priority reads 15 releases only the calling thread's locks (0x001437B0)") {
    reset_threaded();
    int a_unlocks = 0;
    static int* unlocks = nullptr;
    unlocks = &a_unlocks;
    // A locks twice and B once; then A runs 0x001437B0's loop: unlock while GetThreadPriority(current) == 15.
    auto a_loop = [] {
        while (threaded_get_priority(0xFFFFFFFEu) == 15) {
            cri_unlock_threaded();
            ++*unlocks;
        }
    };
    const Interleaving after = interleave({&cri_lock_threaded, &cri_lock_threaded, +a_loop},
                                          {&cri_lock_threaded, &cri_unlock_threaded}, "aabab", 2, 1);
    CHECK(a_unlocks == 2);   // its own two, then its priority is back
    CHECK(after.a_priority == 2);
    CHECK(after.b_priority == 1);
    CHECK(*dword_at(kCriLockDepth) == 0);
}

TEST_CASE("normal mode: the replacement table has the two lock hooks only (the others are deterministic mode's)") {
    const std::vector<GameReplacement>& table = normal_game_replacements();
    REQUIRE(table.size() == 2);
    CHECK(std::string(table[0].name) == "cri_lock");
    CHECK(table[0].function == reinterpret_cast<const void*>(&cri_lock_threaded));
    CHECK(std::string(table[1].name) == "cri_unlock");
    CHECK(table[1].function == reinterpret_cast<const void*>(&cri_unlock_threaded));
    for (const GameReplacement& r : table) CHECK(r.native != nullptr);   // a native host's override (spec M14-D11)
}

TEST_CASE("the replacement table names exactly the four game_patches.csv rows, each with its own function") {
    const std::vector<GameReplacement>& table = deterministic_game_replacements();
    REQUIRE(table.size() == 4);
    CHECK(std::string(table[0].name) == "cri_lock");
    CHECK(table[0].function == reinterpret_cast<const void*>(&cri_lock));
    CHECK(std::string(table[1].name) == "cri_unlock");
    CHECK(table[1].function == reinterpret_cast<const void*>(&cri_unlock));
    CHECK(std::string(table[2].name) == "cri_server_handshake");
    CHECK(table[2].function == reinterpret_cast<const void*>(&cri_server_handshake));
    CHECK(std::string(table[3].name) == "vblank_counter_read");
    CHECK(table[3].function == reinterpret_cast<const void*>(&vblank_counter_read));
    for (const GameReplacement& r : table) CHECK(r.native != nullptr);
}

TEST_CASE("jsrf_cri_glue_services accepts the real symbols and refuses an xdk.csv without the functions it calls") {
    namespace fs = std::filesystem;
    const fs::path real = fs::path(JSRF_SOURCE_DIR) / "symbols";
    std::string err;
    host::symbols::SymbolDb db;
    REQUIRE_MESSAGE(db.load(real, err), err);
    const std::optional<CriGlueServices> services = jsrf_cri_glue_services(db, err);
    REQUIRE_MESSAGE(services, err);
    // The XAPI calls go through host wrappers that run them on the guest stack in deterministic mode (spec M4b-D13), so
    // only their presence can be checked here; the addresses they call are the constants checked against xdk.csv.
    CHECK(services->get_thread_priority != nullptr);
    CHECK(services->set_thread_priority != nullptr);
    CHECK(services->resume_thread != nullptr);
    CHECK(services->report_error != nullptr);
    CHECK(services->dword_at(0x00265174) == reinterpret_cast<uint32_t*>(uintptr_t(0x00265174)));

    // No xdk.csv rows at all: the first function the glue calls is named.
    host::symbols::SymbolDb empty;
    CHECK_FALSE(jsrf_cri_glue_services(empty, err));
    CHECK(err.find("GetThreadPriority") != std::string::npos);

    // A copy of the symbols folder whose ResumeThread row is renamed: the check is by name and address.
    const test_support::TempDir copy_dir("cri_glue_symbols");
    const fs::path copy = copy_dir.path();
    fs::copy(real, copy);
    std::ifstream in(copy / "xdk.csv", std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    in.close();
    std::string xdk = text.str();
    const size_t at = xdk.find(",xapi__FUN_00147DD2,");
    REQUIRE(at != std::string::npos);
    xdk.replace(at, std::string(",xapi__FUN_00147DD2,").size(), ",ResumeThreadRenamed,");
    std::ofstream(copy / "xdk.csv", std::ios::binary) << xdk;
    host::symbols::SymbolDb renamed;
    REQUIRE_MESSAGE(renamed.load(copy, err), err);
    CHECK_FALSE(jsrf_cri_glue_services(renamed, err));
    CHECK(err.find("xapi__FUN_00147DD2") != std::string::npos);
}
