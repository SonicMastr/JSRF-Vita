#include "guest_calls.h"

#include <game/recomp/runtime.h>
#include <xkrnl/kernel.h>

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

game::recomp::Hooks g_hooks;

// The calling thread's registers and whether they are set up yet.
struct ThreadState {
    Cpu cpu;
    bool ready = false;
};
thread_local ThreadState t_state;

[[noreturn]] void stop(const char* what, uint32_t address) {
    std::fprintf(stderr, "native: %s 0x%08X\n", what, unsigned(address));
    std::fflush(stderr);
    std::abort();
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
    g_externals[address] = entry;
}

void clear_externals() {
    std::lock_guard<std::mutex> guard(g_externals_lock);
    g_externals.clear();
}

Cpu& thread_cpu() {
    if (!t_state.ready) {
        const uint32_t esp = xkrnl::guest_stack_start();
        if (!esp) stop("guest code called on a thread with no guest stack; KPCR", xkrnl::current_kpcr());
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
    {
        std::lock_guard<std::mutex> guard(g_externals_lock);
        const auto it = g_externals.find(target);
        if (it != g_externals.end()) entry = it->second;
    }
    if (!entry) {
        if (const xkrnl::KernelExport* e = kernel_import(target)) {
            std::fprintf(stderr, "native: the game called kernel function %s (ordinal %u), which is not implemented\n",
                         e->name, unsigned(e->ordinal));
            std::fflush(stderr);
            std::abort();
        }
        stop("translated code called an address with no translation and no host function:", target);
    }
    run_adapter(c, entry);
}

}  // namespace native
