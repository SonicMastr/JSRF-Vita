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

// Registered with SetUnhandledExceptionFilter, NOT AddVectoredExceptionHandler (spec §6.5): the
// game's own SEH frames and C++ exceptions are first-chance exceptions that must reach the game's
// handlers. A vectored handler would see them first and report a "crash" for normal control flow.
// This filter only runs once nothing in the process has handled the exception.
LONG WINAPI crash_filter(EXCEPTION_POINTERS* ep) {
    const EXCEPTION_RECORD* rec = ep->ExceptionRecord;
    const CONTEXT* ctx = ep->ContextRecord;
    const uint32_t at = uint32_t(uintptr_t(rec->ExceptionAddress));
    log::write(log::Level::Error, "CRASH exception 0x%08lX at 0x%08X [%s]", rec->ExceptionCode, at, describe(at).c_str());
    // For an access violation, ExceptionInformation[0] is 0 = read, 1 = write (8 = DEP) and
    // ExceptionInformation[1] is the address that was touched.
    if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters >= 2) {
        log::write(log::Level::Error, "  %s of address 0x%08X", rec->ExceptionInformation[0] ? "write" : "read",
                   uint32_t(rec->ExceptionInformation[1]));
    }
    log::write(log::Level::Error, "  eax=%08lX ebx=%08lX ecx=%08lX edx=%08lX esi=%08lX edi=%08lX", ctx->Eax, ctx->Ebx,
               ctx->Ecx, ctx->Edx, ctx->Esi, ctx->Edi);
    log::write(log::Level::Error, "  eip=%08lX esp=%08lX ebp=%08lX efl=%08lX", ctx->Eip, ctx->Esp, ctx->Ebp, ctx->EFlags);
    for (uint32_t ret : walk_ebp_chain(ctx->Ebp, 32)) {
        log::write(log::Level::Error, "  at 0x%08X [%s]", ret, describe(ret).c_str());
    }
    HANDLE f = CreateFileW(g_dump_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION mei{GetCurrentThreadId(), ep, FALSE};
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f, MiniDumpNormal, &mei, nullptr, nullptr);
        CloseHandle(f);
        log::write(log::Level::Error, "  minidump written to %s", g_dump_path.string().c_str());
    }
    log::flush();
    return EXCEPTION_EXECUTE_HANDLER;
}

}  // namespace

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
