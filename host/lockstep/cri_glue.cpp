#include "lockstep/cri_glue.h"

#include <xd3d8/xd3d8.h>
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>

#include <mutex>

namespace host::lockstep {
namespace {

CriGlueServices g_services;
// The virtual time at which vblank_counter_read last returned (pre-flight P2); nullopt before its first call.
std::optional<uint64_t> g_counter_read_ns;

// Normal mode's lock bookkeeping (cri_glue.h): the calling thread's own nesting depth and saved priority, and a lock
// for the shared depth in [0x25EFA0], which decides when the idle counter is resumed and suspended. The lock is never
// held while guest code runs.
thread_local uint32_t t_lock_depth = 0;
thread_local int32_t t_saved_priority = 0;
std::mutex g_depth_lock;

uint32_t& dword(uint32_t address) {
    return *g_services.dword_at(address);
}

void* handle_at(uint32_t address) {
    return reinterpret_cast<void*>(uintptr_t(dword(address)));
}

// XAPI's pseudo handle for the calling thread: the originals push -2 (0x0013B0AA, 0x0013B0FA).
void* calling_thread() {
    return reinterpret_cast<void*>(uintptr_t(0xFFFFFFFEu));
}

}  // namespace

void set_cri_glue_services(const CriGlueServices& services) {
    g_services = services;
    g_counter_read_ns.reset();
}

// 0x0013B0A0. Outermost lock: saved = GetThreadPriority(current); SetThreadPriority(current, [0x25EF8C]);
// [0x27D0F8] = saved; ResumeThread([0x27D0E0]); then, nested or not, ++[0x25EFA0]. The ResumeThread is left out: the
// idle counter it would start never makes a kernel call (survey §9.1).
void XCDECL cri_lock() {
    if (dword(kCriLockDepth) == 0) {
        const int32_t saved = g_services.get_thread_priority(calling_thread());
        g_services.set_thread_priority(calling_thread(), int32_t(dword(kCriLockPriority)));
        dword(kCriSavedPriority) = uint32_t(saved);
    }
    ++dword(kCriLockDepth);
}

// 0x0013B0E0. --[0x25EFA0]; when it reaches 0: SuspendThread([0x27D0E0]); SetThreadPriority(current, [0x27D0F8]). The
// SuspendThread is left out with the ResumeThread above.
void XCDECL cri_unlock() {
    if (--dword(kCriLockDepth) == 0)
        g_services.set_thread_priority(calling_thread(), int32_t(dword(kCriSavedPriority)));
}

// 0x0013B110. [0x25EFA4] = 1; each round raises the server to the lock priority and resumes it, until the server
// clears the flag or the rounds run out (then CRI's error report); finally the server's own priority again, whose
// SetThreadPriority result is returned in EAX as in the original (0x0013B173, then RET). The original spins with no
// kernel call between rounds. Here, when the flag is still set after the resume, a zero-length delay first hands the
// run token to the boosted server (amendment A13: a zero delay yields to the best ready thread of equal or higher
// priority, and the server runs at the lock priority); only if the flag is still set after that does a 100 us delay
// wait (ruling R5). The usual case is therefore one round and no virtual time spent.
int32_t XCDECL cri_server_handshake() {
    dword(kCriServerFlag) = 1;
    uint32_t rounds = 0;
    for (;;) {
        g_services.set_thread_priority(handle_at(kCriServerThread), int32_t(dword(kCriLockPriority)));
        g_services.resume_thread(handle_at(kCriServerThread));
        if (dword(kCriServerFlag) == 0) break;
        if (++rounds >= g_services.handshake_rounds) break;
        g_services.delay_100ns(0);
        if (dword(kCriServerFlag) == 0) break;
        g_services.delay_100ns(kHandshakeRetry100ns);
    }
    if (rounds == g_services.handshake_rounds) g_services.report_error(kCriHandshakeError);
    return g_services.set_thread_priority(handle_at(kCriServerThread), int32_t(dword(kCriServerPriority)));
}

// 0x0015FA10: `MOV EAX,[0x00265174]; RET`. Its only caller (0x00013F36 in 0x00013A80) spins until the value differs
// from game+0x87D0, which on the Xbox happens at the next vblank interrupt. Under the run token nothing else runs while
// it spins, so (pre-flight P2): if virtual time has moved since the last return, the counter may already have moved
// too (a frame that overran) and is returned at once, as the original's loop would exit at once; a call with the clock
// unchanged means the caller is spinning, and waiting for the next field in the kernel makes that its last round.
uint32_t XCDECL vblank_counter_read() {
    if (g_counter_read_ns && *g_counter_read_ns == g_services.virtual_now_ns()) g_services.wait_for_next_field();
    g_counter_read_ns = g_services.virtual_now_ns();
    return dword(kVblankCounter);
}

// 0x0013B0A0 in normal mode. The calling thread's outermost lock saves its priority and raises it to [0x25EF8C]; the
// first lock anyone holds resumes the idle counter, as the original's outermost lock does.
void XCDECL cri_lock_threaded() {
    if (t_lock_depth++ == 0) {
        t_saved_priority = g_services.get_thread_priority(calling_thread());
        g_services.set_thread_priority(calling_thread(), int32_t(dword(kCriLockPriority)));
    }
    bool first = false;
    {
        const std::lock_guard<std::mutex> guard(g_depth_lock);
        first = dword(kCriLockDepth)++ == 0;
        if (t_lock_depth == 1) dword(kCriSavedPriority) = uint32_t(t_saved_priority);   // the original's slot
    }
    if (first) g_services.resume_thread(handle_at(kCriIdleThread));
}

// 0x0013B0E0 in normal mode. The calling thread's outermost unlock gives it back its own saved priority; the last
// lock anyone held suspends the idle counter first, as the original does. An unlock with none of the calling thread's
// locks left has nothing to release (the original would have counted the shared depth below zero).
void XCDECL cri_unlock_threaded() {
    if (t_lock_depth == 0) return;
    const bool outermost = --t_lock_depth == 0;
    bool last = false;
    {
        const std::lock_guard<std::mutex> guard(g_depth_lock);
        last = --dword(kCriLockDepth) == 0;
    }
    if (last) g_services.suspend_thread(handle_at(kCriIdleThread));
    if (outermost) g_services.set_thread_priority(calling_thread(), t_saved_priority);
}

const std::vector<GameReplacement>& normal_game_replacements() {
    static const std::vector<GameReplacement> table = {
        {"cri_lock", reinterpret_cast<const void*>(&cri_lock_threaded)},
        {"cri_unlock", reinterpret_cast<const void*>(&cri_unlock_threaded)},
    };
    return table;
}

const std::vector<GameReplacement>& deterministic_game_replacements() {
    static const std::vector<GameReplacement> table = {
        {"cri_lock", reinterpret_cast<const void*>(&cri_lock)},
        {"cri_unlock", reinterpret_cast<const void*>(&cri_unlock)},
        {"cri_server_handshake", reinterpret_cast<const void*>(&cri_server_handshake)},
        {"vblank_counter_read", reinterpret_cast<const void*>(&vblank_counter_read)},
    };
    return table;
}

namespace {

// The glue calls these XAPI functions, which run natively in the mapped XBE. They are guest code, so in deterministic
// mode they run on the guest stack (spec M4b-D13); call_guest handles their stdcall and cdecl conventions alike.
uint32_t call_xbe(uint32_t address, const uint32_t* args, uint32_t count) {
    return xkrnl::call_guest(reinterpret_cast<const void*>(uintptr_t(address)), args, count);
}

int32_t XBOXAPI guest_get_thread_priority(void* thread) {
    if (!xkrnl::on_guest_thread_stacks())
        return reinterpret_cast<int32_t(XBOXAPI*)(void*)>(uintptr_t(kGetThreadPriority))(thread);
    const uint32_t args[1] = {uint32_t(uintptr_t(thread))};
    return int32_t(call_xbe(kGetThreadPriority, args, 1));
}

int32_t XBOXAPI guest_set_thread_priority(void* thread, int32_t priority) {
    if (!xkrnl::on_guest_thread_stacks())
        return reinterpret_cast<int32_t(XBOXAPI*)(void*, int32_t)>(uintptr_t(kSetThreadPriority))(thread, priority);
    const uint32_t args[2] = {uint32_t(uintptr_t(thread)), uint32_t(priority)};
    return int32_t(call_xbe(kSetThreadPriority, args, 2));
}

uint32_t XBOXAPI guest_resume_thread(void* thread) {
    if (!xkrnl::on_guest_thread_stacks())
        return reinterpret_cast<uint32_t(XBOXAPI*)(void*)>(uintptr_t(kResumeThread))(thread);
    const uint32_t args[1] = {uint32_t(uintptr_t(thread))};
    return call_xbe(kResumeThread, args, 1);
}

uint32_t XBOXAPI guest_suspend_thread(void* thread) {
    if (!xkrnl::on_guest_thread_stacks())
        return reinterpret_cast<uint32_t(XBOXAPI*)(void*)>(uintptr_t(kSuspendThread))(thread);
    const uint32_t args[1] = {uint32_t(uintptr_t(thread))};
    return call_xbe(kSuspendThread, args, 1);
}

void XCDECL guest_report_error(uint32_t code) {
    if (!xkrnl::on_guest_thread_stacks()) {
        reinterpret_cast<void(XCDECL*)(uint32_t)>(uintptr_t(kCriReportError))(code);
        return;
    }
    call_xbe(kCriReportError, &code, 1);
}

}  // namespace

std::optional<CriGlueServices> jsrf_cri_glue_services(const symbols::SymbolDb& symbols, std::string& err) {
    // The three XAPI functions run natively in the mapped XBE; their xdk.csv rows must be where survey §9.2 found them.
    const struct { uint32_t address; const char* name; } expected[] = {
        {kGetThreadPriority, "GetThreadPriority"}, {kSetThreadPriority, "SetThreadPriority"},
        {kResumeThread, "xapi__FUN_00147DD2"}, {kSuspendThread, "xapi__FUN_00147DAC"}};
    for (const auto& e : expected) {
        bool found = false;
        for (const symbols::XdkSym& x : symbols.xdk()) found = found || (x.address == e.address && x.name == e.name);
        if (!found) {
            err = std::string("xdk.csv has no ") + e.name +
                  " row at the address the CRI glue calls (survey section 9.2)";
            return std::nullopt;
        }
    }
    CriGlueServices s;
    s.get_thread_priority = &guest_get_thread_priority;
    s.set_thread_priority = &guest_set_thread_priority;
    s.resume_thread = &guest_resume_thread;
    s.suspend_thread = &guest_suspend_thread;
    s.report_error = &guest_report_error;
    s.wait_for_next_field = &xd3d8::D3DDevice_BlockUntilVerticalBlank;
    s.delay_100ns = [](int64_t relative) { xkrnl::delay_execution(xkrnl::kKernelMode, false, relative); };
    s.dword_at = [](uint32_t address) { return reinterpret_cast<uint32_t*>(uintptr_t(address)); };
    s.virtual_now_ns = [] { return xkrnl::virtual_clock_now_ns().value_or(0); };
    return s;
}

}  // namespace host::lockstep
