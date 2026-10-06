#include "runtime/crash.h"

#include <windows.h>
// dbghelp.h must come after windows.h.
#include <dbghelp.h>

#include "log.h"
#include "symbols/symbol_db.h"

namespace host::runtime {
namespace {

// The filter is a plain callback with no user-data argument, so its inputs live in globals.
const symbols::SymbolDb* g_syms = nullptr;
std::filesystem::path g_dump_path;

// True if [addr, addr+n) lies inside one committed, accessible region. Used so the stack walk
// never faults while we are already handling a fault.
bool readable(uint32_t addr, size_t n) {
    if (addr == 0) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(uintptr_t(addr)), &mbi, sizeof mbi)) return false;
    if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
    const uintptr_t end = uintptr_t(mbi.BaseAddress) + mbi.RegionSize;
    return uintptr_t(addr) + n <= end;
}

std::string describe(uint32_t addr) {
    return g_syms ? g_syms->describe(addr) : std::string("?");
}

// Thread id of the thread currently running crash_filter, or 0 if none has entered it yet.
volatile LONG g_crash_owner = 0;

SRWLOCK g_dbghelp_lock = SRWLOCK_INIT;

// Writes g_dump_path and logs the outcome; every failure is logged with GetLastError() because a
// missing dump is otherwise silent.
void write_minidump(EXCEPTION_POINTERS* ep) {
    HANDLE f = CreateFileW(g_dump_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        log::write_crash("  cannot create minidump %ls (error %lu)", g_dump_path.c_str(), GetLastError());
        return;
    }
    // ClientPointers = FALSE: the EXCEPTION_POINTERS live in this process, not in a remote client.
    MINIDUMP_EXCEPTION_INFORMATION mei{GetCurrentThreadId(), ep, FALSE};
    const bool locked = lock_dbghelp(false);
    const BOOL ok =
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f, MiniDumpNormal, &mei, nullptr, nullptr);
    if (locked) unlock_dbghelp();
    const DWORD error = ok ? 0 : GetLastError();
    CloseHandle(f);
    if (ok) {
        log::write_crash("  minidump written to %ls", g_dump_path.c_str());
    } else {
        log::write_crash("  MiniDumpWriteDump to %ls failed (error 0x%08lX)", g_dump_path.c_str(), error);
    }
}

// Registered with SetUnhandledExceptionFilter, NOT AddVectoredExceptionHandler (spec §6.5): the
// game's own SEH frames and C++ exceptions are first-chance exceptions that must reach the game's
// handlers. A vectored handler would see them first and report a "crash" for normal control flow.
// This filter only runs once nothing in the process has handled the exception.
//
// Every line goes through log::write_crash, which does not allocate and only try-locks the logger's
// mutex: the crash may have happened inside log::write while this very thread held that mutex. For the
// same reason this function must never call anything that takes that mutex blocking (log::write, flush).
LONG WINAPI crash_filter(EXCEPTION_POINTERS* ep) {
    // Re-entrancy guard. A fault inside this filter (or a nested C++ exception thrown from it) would
    // re-enter it on the same thread; a second thread crashing at the same time would run it
    // concurrently. Only the first thread to claim g_crash_owner reports.
    const DWORD self = GetCurrentThreadId();
    const LONG previous_owner = InterlockedCompareExchange(&g_crash_owner, LONG(self), 0);
    if (previous_owner == LONG(self)) return EXCEPTION_EXECUTE_HANDLER;  // we faulted while reporting: just die
    if (previous_owner != 0) Sleep(INFINITE);  // another thread is reporting; it will terminate the process

    const EXCEPTION_RECORD* rec = ep->ExceptionRecord;
    const CONTEXT* ctx = ep->ContextRecord;
    const uint32_t at = uint32_t(uintptr_t(rec->ExceptionAddress));
    // Raw code/address line first, before describe() allocates a std::string, so something is logged
    // even if the heap is what broke.
    log::write_crash("CRASH exception 0x%08lX at 0x%08X", rec->ExceptionCode, at);
    log::write_crash("  in [%s]", describe(at).c_str());
    // For an access violation, ExceptionInformation[0] is 0 = read, 1 = write (8 = DEP) and
    // ExceptionInformation[1] is the address that was touched.
    if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters >= 2) {
        log::write_crash("  %s of address 0x%08X", rec->ExceptionInformation[0] ? "write" : "read",
                         uint32_t(rec->ExceptionInformation[1]));
    }
    log::write_crash("  eax=%08lX ebx=%08lX ecx=%08lX edx=%08lX esi=%08lX edi=%08lX", ctx->Eax, ctx->Ebx, ctx->Ecx,
                     ctx->Edx, ctx->Esi, ctx->Edi);
    log::write_crash("  eip=%08lX esp=%08lX ebp=%08lX efl=%08lX", ctx->Eip, ctx->Esp, ctx->Ebp, ctx->EFlags);
    for (uint32_t ret : walk_ebp_chain(ctx->Ebp, 32)) {
        log::write_crash("  at 0x%08X [%s]", ret, describe(ret).c_str());
    }
    write_minidump(ep);
    // No log::flush() here: it locks the logger mutex, which the crashing thread may already own (a fault
    // inside log::write), or which a parked second crashing thread may own - either way it would throw or
    // hang. write_crash writes straight to the OS handles, so the crash lines above are on disk. Earlier
    // buffered log lines may be lost (see log::write_crash).
    // EXCEPTION_EXECUTE_HANDLER makes the process terminate with the exception code as its exit code,
    // which is distinct from the 0x7A exit code used for traps.
    return EXCEPTION_EXECUTE_HANDLER;
}

}  // namespace

bool lock_dbghelp(bool wait) {
    if (wait) {
        AcquireSRWLockExclusive(&g_dbghelp_lock);
        return true;
    }
    for (int attempt = 0; attempt < 200; ++attempt) {   // about 2 s in 10 ms steps
        if (TryAcquireSRWLockExclusive(&g_dbghelp_lock)) return true;
        Sleep(10);
    }
    return false;
}

void unlock_dbghelp() {
    ReleaseSRWLockExclusive(&g_dbghelp_lock);
}

std::vector<uint32_t> walk_ebp_chain(uint32_t ebp, size_t max_frames) {
    std::vector<uint32_t> out;
    // A standard x86 frame is [saved EBP][return address]: 8 bytes at EBP.
    while (out.size() < max_frames && readable(ebp, 8)) {
        const uint32_t next = *reinterpret_cast<const uint32_t*>(uintptr_t(ebp));
        const uint32_t ret = *reinterpret_cast<const uint32_t*>(uintptr_t(ebp) + 4);
        out.push_back(ret);
        // The stack grows down, so each caller's frame is at a higher address. A non-increasing
        // link means a corrupt or terminating chain (also stops cycles).
        if (next <= ebp) break;
        ebp = next;
    }
    return out;
}

void install_crash_handler(const symbols::SymbolDb* syms, std::filesystem::path dump_path) {
    g_syms = syms;
    g_dump_path = std::move(dump_path);
    SetUnhandledExceptionFilter(&crash_filter);
}

}  // namespace host::runtime
