// How the program built from source divides the Vita's memory (host_native/vita/budget.h does it for the recompiled
// build, whose guest block and heap differ).
#include <malloc.h>
#include <psp2/kernel/processmgr.h>

#include <cstdlib>
#include <new>

#include <xplat/xplat.h>

#include "host.h"
#include "log.h"

// Read by VitaSDK before main: newlib's _init_vita_heap and the runtime's main thread set-up (the same two variables
// host_native/vita/budget.cpp defines). main's thread runs the renderer and the render loop.
extern "C" {
unsigned int _newlib_heap_size_user = jet2::host::kHeapBytes;
unsigned int sceUserMainThreadStackSize = 512u << 10;
}

namespace jet2::host {
namespace {

void allocation_failed() {
    // Neither mallinfo nor write_crash allocates.
    const auto heap = mallinfo();
    ::host::log::write_crash("allocation failed: newlib heap %llu bytes obtained, %llu in use, budget %u",
                             static_cast<unsigned long long>(heap.arena),
                             static_cast<unsigned long long>(heap.uordblks), unsigned(kHeapBytes));
    sceKernelExitProcess(1);
    std::abort();
}

}  // namespace

void install_allocation_failure_handler() {
    std::set_new_handler(&allocation_failed);
}

bool reserve_arena(xkrnl::GuestArenaRange& arena, std::string& err) {
    // The kernel places allocations on 64 KB boundaries (the Xbox's allocation granularity), so the arena starts on
    // one; a Vita block is only promised 4 KB alignment. The block is backed at once and kept until the process ends.
    constexpr uintptr_t kGranularity = 64u << 10;
    void* const block = xplat_vm_reserve(nullptr, kArenaBytes + kGranularity, 0);
    if (!block) {
        err = "cannot allocate the " + std::to_string(kArenaBytes >> 20) + " MiB guest arena";
        return false;
    }
    const uintptr_t aligned = (reinterpret_cast<uintptr_t>(block) + kGranularity - 1) & ~(kGranularity - 1);
    arena.base = reinterpret_cast<void*>(aligned);
    arena.size = kArenaBytes;
    return true;
}

}  // namespace jet2::host
