#pragma once
// The CRI glue deterministic mode replaces (spec M4b-D6, amendment A1; survey §9.1). Under the run token the token
// passes only inside the kernel, so a guest spin with no kernel call that waits for another guest thread (or a DPC)
// would hold it forever:
//   - CRI's lock hooks 0x0013B0A0 / 0x0013B0E0 resume and suspend the idle-counter thread 0x0013B180, which then spins
//     `while (![0x25EFC0]) ++[0x25EFA8];` without a kernel call (0x25EFA8 is read only by that loop). Their
//     replacements do everything else the originals do and leave that thread suspended for good.
//   - The server handshake 0x0013B110 spins up to 200,000,000 rounds on [0x25EFA4]; its replacement blocks in the
//     kernel between rounds: a zero-length delay hands the token to the boosted server, a 100 us delay is the
//     fallback (plan ruling R5, amendment A13).
//   - The main loop's pacing mode game+0x94 == 1 (0x00013A80) spins on 0x0015FA10, the vblank counter; its
//     replacement returns the counter at once when virtual time has moved since its last return, and waits for the
//     next field in the kernel when it is called again with the clock unchanged (the caller is spinning; pre-flight P2).
// The replacements call the game's own XAPI functions (plan ruling R6) and reach CRI's globals through
// CriGlueServices, so the unit tests can give fakes. The host installs these four only with --deterministic.
//
// Normal mode has a problem of its own with the lock hooks: they keep one nesting depth ([0x25EFA0]) and one saved
// priority ([0x27D0F8]) for every thread. That is safe on the Xbox's one CPU, where the holder runs at time-critical
// priority and no other game thread runs until it unlocks; with real host threads two threads can be inside at once.
// Then A locks (saving its priority), B locks (only counting), A unlocks (only counting) and B's outermost unlock gives
// B the priority A saved, leaving A at 15 for good. 0x001437B0 unlocks "while GetThreadPriority(current) == 15" before
// it waits, so A then spins there forever and the game stops presenting frames (a stall at the title, 2026-10-07: its
// ESI, the loop count, read 30.6 million). Normal mode's replacements (cri_lock_threaded, cri_unlock_threaded) keep the
// depth and the saved priority per thread; only the two hooks read those globals (Ghidra xrefs to 0x0025EFA0 and
// 0x0027D0F8), so nothing else sees the difference.
#include <xkrnl/adapter.h>
#include <xkrnl/callconv.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "symbols/symbol_db.h"

namespace host::lockstep {

// Guest addresses (survey §9.1).
constexpr uint32_t kCriLockDepth = 0x0025EFA0;        // the CRI lock's nesting count
constexpr uint32_t kCriLockPriority = 0x0025EF8C;     // the priority the lock holder runs at (15, set by 0x0013B330)
constexpr uint32_t kCriServerFlag = 0x0025EFA4;       // 1 while a server request is pending; the server clears it
constexpr uint32_t kCriServerPriority = 0x0025EF9C;   // the server thread's own priority (-15)
constexpr uint32_t kCriSavedPriority = 0x0027D0F8;    // the lock holder's priority before it took the lock
constexpr uint32_t kCriServerThread = 0x0027D0E8;     // the ADX/SVM server thread's handle
constexpr uint32_t kCriIdleThread = 0x0027D0E0;       // the idle-counter thread's handle (0x0013B180)
constexpr uint32_t kCriHandshakeError = 0x001DF060;   // the message 0x0013B110 reports when the server never answers
constexpr uint32_t kVblankCounter = 0x00265174;       // D3D's vblank count, incremented by the vblank callback 0x0015F9D0
constexpr uint32_t kHandshakeRounds = 200'000'000;    // 0x0BEBC200, the original's bound (CMP ESI at 0x0013B148)
constexpr int64_t kHandshakeRetry100ns = -1000;       // 100 us of virtual time when a zero-length hand-off was not enough (ruling R5)
// The game functions the glue calls (survey §9.2): stdcall from their RET n, cdecl for the error report.
constexpr uint32_t kGetThreadPriority = 0x00147D12;   // RET 4
constexpr uint32_t kSetThreadPriority = 0x00147CC0;   // RET 8
constexpr uint32_t kResumeThread = 0x00147DD2;        // RET 4 (xdk.csv: xapi__FUN_00147DD2)
constexpr uint32_t kSuspendThread = 0x00147DAC;       // RET 4 (xdk.csv: xapi__FUN_00147DAC; 0x0013B0EE calls it)
constexpr uint32_t kCriReportError = 0x00141BF0;      // cdecl: its caller pops the argument (0x0013B163)

struct CriGlueServices {
    // The game's functions, given 32-bit guest handles (-2 is the calling thread's pseudo handle).
    int32_t (*get_thread_priority)(uint32_t thread) = nullptr;
    int32_t (*set_thread_priority)(uint32_t thread, int32_t priority) = nullptr;
    uint32_t (*resume_thread)(uint32_t thread) = nullptr;
    uint32_t (*suspend_thread)(uint32_t thread) = nullptr;   // normal mode's unlock only
    void (*report_error)(uint32_t message) = nullptr;
    void(XBOXAPI* wait_for_next_field)() = nullptr;    // jsrf.exe: xd3d8::D3DDevice_BlockUntilVerticalBlank
    void (*delay_100ns)(int64_t relative) = nullptr;   // jsrf.exe: a kernel-mode, non-alertable KeDelayExecutionThread
    uint64_t (*virtual_now_ns)() = nullptr;            // jsrf.exe: xkrnl::virtual_clock_now_ns (does not step it)
    uint32_t* (*dword_at)(uint32_t guest_address) = nullptr;   // the hosts: xmem::host
    uint32_t handshake_rounds = kHandshakeRounds;      // tests use a small bound
    // M16: the optional unused idle counter is independent of server handshakes
    // and lock priority bookkeeping. Defaults preserve the existing host policy.
    bool resume_idle_counter = true;
};
// Also forgets vblank_counter_read's last return (a fresh start for each test).
void set_cri_glue_services(const CriGlueServices& services);
// The hosts' services: the game's own functions at their addresses, checked against xdk.csv's names, called through
// xkrnl::call_routine (the original on the hybrid host, its translation on a native one; spec M14-D6).
std::optional<CriGlueServices> jsrf_cri_glue_services(const symbols::SymbolDb& symbols, std::string& err);

// The replacements: no arguments, `RET` (C3) like the originals (survey §9.1).
void XCDECL cri_lock();                  // 0x0013B0A0
void XCDECL cri_unlock();                // 0x0013B0E0
int32_t XCDECL cri_server_handshake();     // 0x0013B110, returns SetThreadPriority's result in EAX
uint32_t XCDECL vblank_counter_read();   // 0x0015FA10, returns in EAX

// Normal mode's lock hooks (see above): the originals' calls (GetThreadPriority, SetThreadPriority, ResumeThread and
// SuspendThread of the idle counter when enabled), with the depth and saved priority kept per thread.
void XCDECL cri_lock_threaded();         // 0x0013B0A0
void XCDECL cri_unlock_threaded();       // 0x0013B0E0

// One replacement per symbols/game_patches.csv row, matched by name.
struct GameReplacement {
    const char* name;
    const void* function;
    xkrnl::NativeEntry native = nullptr;   // its adapter, which a native host overrides the translation with (M14-D11)
    xkrnl::CallShape shape{};              // what a call of it pops, checked against the original's RET n
};
const std::vector<GameReplacement>& deterministic_game_replacements();
// Normal mode's: the two lock hooks, at the cri_lock and cri_unlock rows.
const std::vector<GameReplacement>& normal_game_replacements();

}  // namespace host::lockstep
