#pragma once
// The guest arena's address range (spec M4b-D2): 512 MB at 0x10000000, reserved at the very start of main(), before
// the log, SDL and the GPU driver map anything, so that the same requests get the same addresses on every run.
#include <xkrnl/kernel.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace host {

constexpr uintptr_t kGuestArenaBase = 0x10000000;
constexpr size_t kGuestArenaBytes = size_t(512) << 20;   // up to 0x30000000

struct GuestArenaReservation {
    void* base = nullptr;   // null if not even the fallback could be reserved
    size_t size = 0;
    bool fixed = false;     // at kGuestArenaBase: the only layout deterministic runs accept
};

// The fixed range, or else any free 512 MB below 2 GB (spec M4b-D2's fallback, which keeps normal play working).
GuestArenaReservation reserve_guest_arena();

// The kernel-state slot (spec M4b-D12): the address range where deterministic runs keep the KernelState object, so
// that its address, which host code leaves as stale stack words that the game can copy into its memory, is the same
// on every run. Reserved by main() right after the arena and handed to the kernel in Config::state_slot.
constexpr uintptr_t kKernelStateSlotBase = 0x0F000000;
constexpr size_t kKernelStateSlotBytes = xkrnl::kKernelStateSlotBytes;

struct KernelStateSlot {
    void* base = nullptr;   // null if 0x0F000000 was not free: there is no fallback address
    size_t size = 0;
    bool fixed = false;
};
KernelStateSlot reserve_kernel_state_slot();

// Why a deterministic run cannot start (the log line, also the exit-code-1 message), or nullopt: it needs the arena
// and the slot at their fixed addresses (spec M4b-D2, D12). Normal mode needs neither.
std::optional<std::string> deterministic_refusal(const GuestArenaReservation& arena, const KernelStateSlot& slot);

}  // namespace host
