// The CRI glue deterministic mode replaces (spec M4b-D6, amendment A1; survey §9.1), with fake XAPI functions and a
// buffer standing in for CRI's globals. Each case lists the calls the original makes (survey §9.1 listing) minus the
// one deterministic mode drops.
#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "lockstep/cri_glue.h"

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

uint32_t* dword_at(uint32_t address) {
    REQUIRE((address >= kWindowBase && address + 4 <= kWindowBase + kWindowSize));
    return reinterpret_cast<uint32_t*>(&g_window[address - kWindowBase]);
}

std::string hex(const void* handle) {
    char text[16];
    std::snprintf(text, sizeof text, "%08X", unsigned(uintptr_t(handle)));
    return text;
}

int32_t XBOXAPI fake_get_priority(void* thread) {
    g_calls.push_back("get " + hex(thread));
    return g_priority_to_report;
}

int32_t XBOXAPI fake_set_priority(void* thread, int32_t priority) {
    g_calls.push_back("set " + hex(thread) + " " + std::to_string(priority));
    return 1;
}

uint32_t XBOXAPI fake_resume(void* thread) {
    g_calls.push_back("resume " + hex(thread));
    if (g_resumes_until_clear > 0 && --g_resumes_until_clear == 0) *dword_at(kCriServerFlag) = 0;
    return 1;
}

void XCDECL fake_report_error(uint32_t message) {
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
}

void reset(uint32_t handshake_rounds = kHandshakeRounds) {
    std::fill(g_window.begin(), g_window.end(), uint8_t(0));
    g_calls.clear();
    g_resumes_until_clear = -1;
    *dword_at(kCriLockPriority) = 15;                // 0x0013B330's defaults
    *dword_at(kCriServerPriority) = uint32_t(-15);
    *dword_at(kCriServerThread) = 0x1234;            // the server thread's handle
    CriGlueServices s;
    s.get_thread_priority = &fake_get_priority;
    s.set_thread_priority = &fake_set_priority;
    s.resume_thread = &fake_resume;
    s.report_error = &fake_report_error;
    s.wait_for_next_field = &fake_wait_for_next_field;
    s.delay_100ns = &fake_delay;
    s.dword_at = &dword_at;
    s.virtual_now_ns = &fake_virtual_now;
    s.handshake_rounds = handshake_rounds;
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

TEST_CASE("cri_server_handshake resumes the boosted server until it clears the flag, with kernel delays between rounds") {
    reset();
    g_resumes_until_clear = 3;
    cri_server_handshake();
    const std::vector<std::string> expected = {
        "set 00001234 15", "resume 00001234", "delay -1000",
        "set 00001234 15", "resume 00001234", "delay -1000",
        "set 00001234 15", "resume 00001234",   // the flag is clear now
        "set 00001234 -15"};                   // back to the server's own priority
    CHECK(g_calls == expected);
}

TEST_CASE("cri_server_handshake reports the original's error when the rounds run out (0x0013B150)") {
    reset(/*handshake_rounds=*/3);
    cri_server_handshake();
    const std::vector<std::string> expected = {
        "set 00001234 15", "resume 00001234", "delay -1000",
        "set 00001234 15", "resume 00001234", "delay -1000",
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

TEST_CASE("the replacement table names exactly the four game_patches.csv rows") {
    const std::vector<GameReplacement>& table = deterministic_game_replacements();
    REQUIRE(table.size() == 4);
    CHECK(std::string(table[0].name) == "cri_lock");
    CHECK(table[0].function == reinterpret_cast<const void*>(&cri_lock));
    CHECK(std::string(table[1].name) == "cri_unlock");
    CHECK(std::string(table[2].name) == "cri_server_handshake");
    CHECK(std::string(table[3].name) == "vblank_counter_read");
}
