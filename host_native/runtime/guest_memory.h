#pragma once
// The guest block on a native host (spec M14-D1). Guest memory is one range of guest addresses on every host: the XBE
// image below 0x02000000, the kernel's arena at 0x02000000 (128 MB) and the kernel-state slot at 0x0A000000 (1 MB).
// The hybrid host has it at host address 0 (jsrf.exe's own image); a native host reserves it anywhere and points xmem's
// base at its start, so guest address a is host address base + a.
#include <xkrnl/kernel.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace native {

// The guest block's layout (spec M14-D1 and its Vita amendment): where the XBE image ends, where the arena starts, how big it
// is and where the block ends. The block is backed in full on the Vita (no overcommit), so its size is memory the renderer
// and the threads cannot have; the XBE's image needs about 2.7 MB of the 32 the PC's layout leaves for it, and the arena's
// measured peak is 116 MB (Dogenzaka), so the Vita's block is 124 MB where the PC's is 161: 37 MB freed
// (docs/superpowers/specs/2026-10-20-m19-pipelined-draw-design.md, "Where the Vita's RAM goes"). The Vita does not run
// deterministic mode, so it has no kernel-state slot after the arena. Both layouts are values so a unit test checks them
// on every host; the one a build uses is chosen by the target.
struct GuestLayout {
    uint32_t image_end;     // the XBE's sections and its header page lie below
    uint32_t arena_base;
    size_t arena_bytes;
    uint32_t block_end;     // the arena, then the kernel-state slot when the layout has one
};
constexpr uint32_t kStateSlotBytes = 0x00100000;   // 1 MB, jsrf.exe's KernelState (spec M4b-D12)
constexpr GuestLayout kPcLayout = {0x02000000, 0x02000000, size_t(128) << 20, 0x0A100000};
constexpr GuestLayout kVitaLayout = {0x00400000, 0x00400000, size_t(120) << 20, 0x00400000 + (120u << 20)};
#if defined(__vita__)
constexpr GuestLayout kLayout = kVitaLayout;
#else
constexpr GuestLayout kLayout = kPcLayout;
#endif
// The layout's invariants, checked for both at compile time: the image area is whole pages, the arena starts at or after
// the image and ends inside the block, and the block ends on a 64 KB boundary (the reservation's granularity).
constexpr bool layout_is_valid(const GuestLayout& l) {
    return l.image_end % 0x1000 == 0 && l.arena_base >= l.image_end && l.arena_base % 0x10000 == 0 &&
           uint64_t(l.arena_base) + l.arena_bytes <= l.block_end && l.block_end % 0x10000 == 0 &&
           l.block_end - (l.arena_base + l.arena_bytes) <= kStateSlotBytes;
}
static_assert(layout_is_valid(kPcLayout) && layout_is_valid(kVitaLayout), "the guest block layouts");

constexpr uint32_t kImageEnd = kLayout.image_end;
constexpr uint32_t kArenaBase = kLayout.arena_base;
constexpr size_t kArenaBytes = kLayout.arena_bytes;
constexpr uint32_t kGuestBlockEnd = kLayout.block_end;

class GuestMemory {
public:
    GuestMemory() = default;
    ~GuestMemory();
    GuestMemory(const GuestMemory&) = delete;
    GuestMemory& operator=(const GuestMemory&) = delete;

    // Reserves the block and sets xmem's base (the destructor releases it and puts the old base back). False with err
    // when the host has no room.
    // An optional reservation hook lets tests exercise a host allocation failure; successful hooks must use xplat.
    using ReserveBlock = void* (*)(size_t bytes);
    bool reserve(std::string& err, ReserveBlock reserve_block = nullptr);
    // Commits [address, address + size) of the image area, read-write and zeroed. False outside the image area.
    bool commit_image(uint32_t address, uint32_t size);

    uint8_t* base() const { return base_; }
    // The kernel's arena (xkrnl::Config::arena): reserved, not committed.
    xkrnl::GuestArenaRange arena() const;

private:
    uint8_t* base_ = nullptr;
    uintptr_t saved_base_ = 0;
};

}  // namespace native
