#pragma once
// Guest memory for the libraries' unit tests (spec M14 plan Task 2). One reservation holds 16 MB of test scratch at
// guest address 0x01000000 and, after it, the test kernel's arena at guest 0x02000000 (spec M14-D1). xmem's base is
// set so that both have those guest addresses, and put back when the block ends.
//
// A test puts every structure it shares with a library in the scratch (make, bytes, string) and passes guest addresses.
// On a 64-bit host the block is reserved above 4 GB, so a host pointer that reaches guest memory unconverted cannot be
// a guest address: xmem::guest stops the process naming it.
#include <xkrnl/kernel.h>
#include <xmem/guest.h>
#include <xplat/xplat.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace test_support {

class GuestBlock {
  public:
    static constexpr xmem::GuestAddr kScratchBase = 0x01000000;
    static constexpr size_t kScratchBytes = size_t(16) << 20;
    static constexpr xmem::GuestAddr kArenaBase = 0x02000000;   // spec M14-D1
    // As the kernel's own arena when no host gives one (libs/xkrnl/src/arena.h, kOwnArenaBytes): the 32 MB pool and
    // 64 MB more.
    static constexpr size_t kArenaBytes = size_t(96) << 20;

    GuestBlock() : saved_base_(xmem::base()) {
        static_assert(kScratchBase + kScratchBytes == kArenaBase, "the scratch ends where the arena starts");
        region_ = static_cast<uint8_t*>(reserve());
        if (!region_ || !xplat_vm_commit(region_, kScratchBytes, XPLAT_VM_READ | XPLAT_VM_WRITE)) {
            std::fprintf(stderr, "GuestBlock: cannot reserve %zu bytes of guest memory\n", kScratchBytes + kArenaBytes);
            std::abort();
        }
        xmem::set_base(reinterpret_cast<uintptr_t>(region_) - kScratchBase);
    }
    ~GuestBlock() {
        xmem::set_base(saved_base_);
        xplat_vm_release(region_);
    }
    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    // The kernel's arena (xkrnl::Config::arena): reserved, not committed.
    xkrnl::GuestArenaRange arena() const { return xkrnl::GuestArenaRange{region_ + kScratchBytes, kArenaBytes}; }

    // `size` zeroed bytes of scratch at a multiple of `align` (a power of two up to 4096).
    void* bytes(size_t size, size_t align = 16) {
        const size_t at = (used_ + align - 1) & ~(align - 1);
        if (at + size > kScratchBytes) {
            std::fprintf(stderr, "GuestBlock: the %zu-byte scratch is full\n", kScratchBytes);
            std::abort();
        }
        used_ = at + size;
        std::memset(region_ + at, 0, size);
        return region_ + at;
    }
    // A zeroed T in the scratch.
    template <typename T>
    T* make() {
        return static_cast<T*>(bytes(sizeof(T), alignof(T) < 16 ? 16 : alignof(T)));
    }
    // A NUL-terminated copy of `text` in the scratch.
    char* string(const std::string& text) {
        char* copy = static_cast<char*>(bytes(text.size() + 1, 1));
        std::memcpy(copy, text.data(), text.size());
        return copy;
    }

    // The guest address of guest memory the test holds.
    static xmem::GuestAddr addr(const void* pointer) { return xmem::guest(pointer); }
    template <typename T>
    static xmem::GuestPtr<T> ptr(T* pointer) {
        return xmem::GuestPtr<T>::from(pointer);
    }

  private:
    // Above 4 GB on a 64-bit host (the first free one of a few hints from 16 GB up), anywhere below 2 GB on a 32-bit one.
    static void* reserve() {
        const size_t total = kScratchBytes + kArenaBytes;
#if UINTPTR_MAX > 0xFFFFFFFFu
        for (uintptr_t hint = uintptr_t(0x400000000); hint <= uintptr_t(0x4000000000); hint *= 2) {
            void* high = xplat_vm_reserve(reinterpret_cast<void*>(hint), total, 0);
            if (high && reinterpret_cast<uintptr_t>(high) >= uintptr_t(0x100000000)) return high;
            if (high) xplat_vm_release(high);
        }
        return nullptr;
#else
        return xplat_vm_reserve(nullptr, total, 1);
#endif
    }

    uintptr_t saved_base_;
    uint8_t* region_ = nullptr;
    size_t used_ = 0;
};

}  // namespace test_support
