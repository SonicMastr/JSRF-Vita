#pragma once
// Guest memory's fixed ranges (spec M4b-D2, D12, moved by M14-D1). Guest memory is one block on every host: the XBE
// image at its own addresses, then the guest arena, 128 MB at 0x02000000, up to 0x0A000000. Right after the arena is
// the kernel-state slot, where deterministic runs keep the KernelState object.
//
// On this host both lie in jsrf.exe's own image, in its .arena section (reserve.asm): the Windows loader puts the main
// thread's stack, the process heap and the NLS mappings right after the image before main() runs (measured 2026-10-07:
// 0x01F10000-0x0395B000), so the range cannot be reserved at run time, but the image owns it before anything else is
// mapped. That memory is committed already, so the kernel commits and decommits its pages by bookkeeping
// (xkrnl::GuestArenaRange::committed).
#include <xkrnl/kernel.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace host {

constexpr uintptr_t kGuestArenaBase = 0x02000000;
// The 32 MB low pool, then 96 MB for virtual and Mm memory and the threads' stack blocks. The game's peak is 64 MB
// reserved (56 MB committed) besides the pool (M4b survey §8.1, and M13's 120 s runs).
constexpr size_t kGuestArenaBytes = size_t(128) << 20;   // up to 0x0A000000

// The kernel-state slot (spec M4b-D12): the address range where deterministic runs keep the KernelState object, so
// that its address, which host code leaves as stale stack words that the game can copy into its memory, is the same
// on every run. Handed to the kernel in Config::state_slot.
constexpr uintptr_t kKernelStateSlotBase = 0x0A000000;
constexpr size_t kKernelStateSlotBytes = xkrnl::kKernelStateSlotBytes;

// jsrf.exe's .arena section: its first byte and the byte just past it (reserve.asm's jsrf_guest_block). Empty in any
// other executable (the tests), which have no such section.
struct ImageBlock {
    const uint8_t* start = nullptr;
    const uint8_t* end = nullptr;
};
// The size reserve.asm gives it: from any start at or after the XBE's end (0x00290000) it reaches past the slot
// (0x0A100000 - 0x00290000), and check_layout verifies that it does.
constexpr size_t kImageBlockBytes = 0x09E70000;

// Whether `block` covers [begin, end).
bool image_block_covers(const ImageBlock& block, uintptr_t begin, uintptr_t end);

struct GuestArenaReservation {
    void* base = nullptr;     // null if not even the fallback could be reserved
    size_t size = 0;
    bool fixed = false;       // at kGuestArenaBase: the only layout deterministic runs accept
    bool committed = false;   // memory committed already (the image block), not a reservation
};

// The arena in jsrf.exe's image block, or else any free 128 MB below 2 GB (spec M4b-D2's fallback, which keeps normal
// play working).
GuestArenaReservation reserve_guest_arena(const ImageBlock& block);
// Makes the parts of the image block that neither the arena nor the kernel-state slot uses no-access: the head from the
// block's start to 0x02000000 and the tail after 0x0A100000. As image memory they are committed and writable, so a
// stray write there would otherwise go unnoticed where free address space would fault. Does nothing when the block
// does not cover the arena and the slot.
void protect_unused_image_block(const ImageBlock& block);

struct KernelStateSlot {
    void* base = nullptr;   // null without the image block: there is no fallback address
    size_t size = 0;
    bool fixed = false;
};
KernelStateSlot reserve_kernel_state_slot(const ImageBlock& block);

// Why a deterministic run cannot start (the log line, also the exit-code-1 message), or nullopt: it needs the arena
// and the slot at their fixed addresses (spec M4b-D2, D12). Normal mode needs neither.
std::optional<std::string> deterministic_refusal(const GuestArenaReservation& arena, const KernelStateSlot& slot);

}  // namespace host
