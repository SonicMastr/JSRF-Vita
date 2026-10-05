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
// CriGlueServices, so the unit tests can give fakes. The host installs them only with --deterministic.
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
constexpr uint32_t kCriHandshakeError = 0x001DF060;   // the message 0x0013B110 reports when the server never answers
constexpr uint32_t kVblankCounter = 0x00265174;       // D3D's vblank count, incremented by the vblank callback 0x0015F9D0
constexpr uint32_t kHandshakeRounds = 200'000'000;    // 0x0BEBC200, the original's bound (CMP ESI at 0x0013B148)
constexpr int64_t kHandshakeRetry100ns = -1000;       // 100 us of virtual time when a zero-length hand-off was not enough (ruling R5)
// The game functions the glue calls (survey §9.2): stdcall from their RET n, cdecl for the error report.
constexpr uint32_t kGetThreadPriority = 0x00147D12;   // RET 4
constexpr uint32_t kSetThreadPriority = 0x00147CC0;   // RET 8
constexpr uint32_t kResumeThread = 0x00147DD2;        // RET 4 (xdk.csv: xapi__FUN_00147DD2)
constexpr uint32_t kCriReportError = 0x00141BF0;      // cdecl: its caller pops the argument (0x0013B163)

struct CriGlueServices {
    int32_t(XBOXAPI* get_thread_priority)(void* thread) = nullptr;
    int32_t(XBOXAPI* set_thread_priority)(void* thread, int32_t priority) = nullptr;
    uint32_t(XBOXAPI* resume_thread)(void* thread) = nullptr;
    void(XCDECL* report_error)(uint32_t message) = nullptr;
    void(XBOXAPI* wait_for_next_field)() = nullptr;    // jsrf.exe: xd3d8::D3DDevice_BlockUntilVerticalBlank
    void (*delay_100ns)(int64_t relative) = nullptr;   // jsrf.exe: a kernel-mode, non-alertable KeDelayExecutionThread
    uint64_t (*virtual_now_ns)() = nullptr;            // jsrf.exe: xkrnl::virtual_clock_now_ns (does not step it)
    uint32_t* (*dword_at)(uint32_t guest_address) = nullptr;   // jsrf.exe: the identity (the XBE is mapped in place)
    uint32_t handshake_rounds = kHandshakeRounds;      // tests use a small bound
};
// Also forgets vblank_counter_read's last return (a fresh start for each test).
void set_cri_glue_services(const CriGlueServices& services);
// jsrf.exe's services: the game's own functions at their addresses, checked against xdk.csv's names.
std::optional<CriGlueServices> jsrf_cri_glue_services(const symbols::SymbolDb& symbols, std::string& err);

// The replacements: no arguments, `RET` (C3) like the originals (survey §9.1).
void XCDECL cri_lock();                  // 0x0013B0A0
void XCDECL cri_unlock();                // 0x0013B0E0
int32_t XCDECL cri_server_handshake();     // 0x0013B110, returns SetThreadPriority's result in EAX
uint32_t XCDECL vblank_counter_read();   // 0x0015FA10, returns in EAX

// One replacement per symbols/game_patches.csv row, matched by name.
struct GameReplacement {
    const char* name;
    const void* function;
};
const std::vector<GameReplacement>& deterministic_game_replacements();

}  // namespace host::lockstep
