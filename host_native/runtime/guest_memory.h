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

constexpr uint32_t kImageEnd = 0x02000000;          // the XBE's sections and its header page lie below
constexpr uint32_t kArenaBase = 0x02000000;          // spec M14-D1
constexpr size_t kArenaBytes = size_t(128) << 20;
constexpr uint32_t kGuestBlockEnd = 0x0A100000;      // the arena, then the 1 MB kernel-state slot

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
