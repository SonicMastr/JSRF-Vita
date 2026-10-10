#include "guest_calls.h"

#include <game/recomp/runtime.h>
#include <xkrnl/kernel.h>

#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <unordered_map>

#include "kernel_imports.h"
#include "overrides.h"

namespace native {
namespace {

using game::recomp::Cpu;

// The externals table. Written before the game starts and read by every guest thread after, so a lock only guards
// against a test changing it between runs.
std::mutex g_externals_lock;
std::unordered_map<uint32_t, xkrnl::NativeEntry> g_externals;
// The kernel imports' entries, by ordinal (their ids are kKernelImportBase + ordinal, kernel_imports.h): the game calls
// some constantly (RtlEnterCriticalSection, RtlLeaveCriticalSection), so they are found without the lock or a hash.
// Written before the game starts, like the table above.
std::array<xkrnl::NativeEntry, kMaxImportOrdinal + 1> g_imports{};

bool is_import_id(uint32_t address) {
    return address >= kKernelImportBase && address - kKernelImportBase <= kMaxImportOrdinal;
}

game::recomp::Hooks g_hooks;

// The calling thread's registers and whether they are set up yet.
struct ThreadState {
    Cpu cpu;
    bool ready = false;
};
thread_local ThreadState t_state;

void default_stop(const char* line) {
    std::fprintf(stderr, "%s\n", line);
    std::fflush(stderr);
    std::abort();
}
std::atomic<StopHandler> g_stop{&default_stop};

// Formats one stop line from up to two addresses and hands it to the handler.
void stop(const char* format, uint32_t a, uint32_t b = 0) {
    char line[256];
    std::snprintf(line, sizeof line, format, unsigned(a), unsigned(b));
    g_stop.load()(line);
}

void stop_kernel(const xkrnl::KernelExport& e, uint32_t caller) {
    char line[256];
    std::snprintf(line, sizeof line, "TRAP kernel %s (ordinal %u) called from 0x%08X: not implemented", e.name,
                  unsigned(e.ordinal), unsigned(caller));
    g_stop.load()(line);
}

}  // namespace

void install(const Options& options) {
    g_hooks = game::recomp::Hooks{};
    g_hooks.call_external = &call_external;
    g_hooks.timestamp = options.timestamp;
    game::recomp::set_hooks(&g_hooks);
    xkrnl::set_guest_caller(&call_guest);
}

void uninstall() {
    xkrnl::set_guest_caller(nullptr);
    game::recomp::set_hooks(nullptr);
    t_state = ThreadState{};
}

void set_external(uint32_t address, xkrnl::NativeEntry entry) {
    std::lock_guard<std::mutex> guard(g_externals_lock);
    if (is_import_id(address))
        g_imports[address - kKernelImportBase] = entry;
    else
        g_externals[address] = entry;
}

void clear_externals() {
    std::lock_guard<std::mutex> guard(g_externals_lock);
    g_externals.clear();
    g_imports.fill(nullptr);
}

Cpu& thread_cpu() {
    if (!t_state.ready) {
        const uint32_t esp = xkrnl::guest_stack_start();
        if (!esp) {
            // A host bug, not the game's: the kernel neither created nor adopted this thread. No handler can go on.
            stop("TRAP native: guest code called on a thread with no guest stack (KPCR 0x%08X)", xkrnl::current_kpcr());
            std::abort();
        }
        t_state.cpu = Cpu{};
        t_state.cpu.esp = esp;
        // fs:[0] is the KPCR's NT_TIB too (spec M14-D8), so both bases are the KPCR.
        t_state.cpu.fs_base = xkrnl::current_kpcr();
        t_state.cpu.tib_base = t_state.cpu.fs_base;
        t_state.ready = true;
    }
    return t_state.cpu;
}

uint32_t call_guest(xmem::GuestAddr fn, const uint32_t* args, uint32_t count) {
    Cpu& c = thread_cpu();
    const uint32_t esp = c.esp;
    // The arguments right to left, then the return address, as a CALL leaves them (low addresses first: the return
    // address, then argument 0).
    for (uint32_t i = count; i-- > 0;) {
        c.esp -= 4;
        game::recomp::store32(c.esp, args[i]);
    }
    c.esp -= 4;
    game::recomp::store32(c.esp, kHostReturnAddress);
    game::recomp::call_indirect(c, fn);
    // A stdcall callee popped its arguments and a cdecl one left them; either way the caller's ESP comes back.
    c.esp = esp;
    return c.eax;
}

void call_external(Cpu& c, uint32_t target) {
    xkrnl::NativeEntry entry = nullptr;
    if (is_import_id(target)) {
        entry = g_imports[target - kKernelImportBase];
    } else {
        std::lock_guard<std::mutex> guard(g_externals_lock);
        const auto it = g_externals.find(target);
        if (it != g_externals.end()) entry = it->second;
    }
    if (!entry) {
        // [ESP] is the return address the call pushed (for a tail call, its caller's).
        const uint32_t caller = game::recomp::load32(c.esp);
        if (const xkrnl::KernelExport* e = kernel_import(target))
            stop_kernel(*e, caller);
        else
            stop("TRAP native: no translation and no host function at 0x%08X, called from 0x%08X", target, caller);
        return;
    }
    run_adapter(c, entry);
}

void set_stop_handler(StopHandler handler) {
    g_stop.store(handler ? handler : &default_stop);
}

}  // namespace native
