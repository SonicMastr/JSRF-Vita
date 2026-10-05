// Spec M4b-D12: in deterministic mode the KernelState object sits at a fixed address, because host code that runs on a
// guest thread's stack (every kernel function reads `state()`) leaves the pointer behind as stack residue, and a game
// that copies an uninitialised struct from its stack copies it into guest memory (survey section 10.0, 0x12160CCC).
#include <doctest/doctest.h>
#include <xkrnl/kernel.h>
#include <xplat/xplat.h>

#include <cstdint>

#include "kernel_fixture.h"
#include "kernel_state.h"

using namespace xkrnl;

namespace {

constexpr size_t kArenaBytes = 96u << 20;
constexpr uintptr_t kBelowArena = 0x01000000;   // the state's slot: 16 MB below the arena (libs/xkrnl/src/state_storage.h)

// A fixed arena for the test: some 64 KB-aligned base where the arena and the 16 MB below it are free.
void* reserve_test_arena(uintptr_t& base) {
    for (uintptr_t candidate = 0x38000000; candidate < 0x70000000; candidate += 0x08000000) {
        void* below = xplat_vm_reserve_fixed(reinterpret_cast<void*>(candidate - kBelowArena), 0x10000);
        if (!below) continue;
        xplat_vm_release(below);   // free it again: the kernel takes it
        void* arena = xplat_vm_reserve_fixed(reinterpret_cast<void*>(candidate), kArenaBytes);
        if (!arena) continue;
        base = candidate;
        return arena;
    }
    return nullptr;
}

}  // namespace

TEST_CASE("a deterministic kernel on a fixed arena keeps its state at a fixed address below the arena") {
    uintptr_t base = 0;
    void* arena = reserve_test_arena(base);
    if (!arena) {
        MESSAGE("no free fixed arena range in this process; skipped");
        return;
    }
    {
        Config config;
        config.arena.base = arena;
        config.arena.size = kArenaBytes;
        config.deterministic = true;
        config.paced = false;
        Kernel kernel(std::move(config), HostHooks{});
        kernel.make_current();
        CHECK(reinterpret_cast<uintptr_t>(&detail::state()) == base - kBelowArena);
    }
    // The kernel gave its slot back: a second kernel gets the same address.
    {
        Config config;
        config.arena.base = arena;
        config.arena.size = kArenaBytes;
        config.deterministic = true;
        config.paced = false;
        Kernel kernel(std::move(config), HostHooks{});
        kernel.make_current();
        CHECK(reinterpret_cast<uintptr_t>(&detail::state()) == base - kBelowArena);
    }
    xplat_vm_release(arena);
}

TEST_CASE("a normal-mode kernel, or one with its own arena, keeps its state on the host heap") {
    uintptr_t base = 0;
    void* arena = reserve_test_arena(base);
    if (arena) {
        Config config;
        config.arena.base = arena;
        config.arena.size = kArenaBytes;
        Kernel kernel(std::move(config), HostHooks{});   // normal mode
        kernel.make_current();
        CHECK(reinterpret_cast<uintptr_t>(&detail::state()) != base - kBelowArena);
        xplat_vm_release(arena);
    }
    KernelFixture f({}, true);   // deterministic, but its own arena (the kernel reserves one anywhere)
    CHECK(reinterpret_cast<uintptr_t>(&detail::state()) != 0);
}
