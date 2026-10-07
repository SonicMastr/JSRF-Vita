#pragma once
// Guest memory for the libraries' unit tests (spec M14 plan Task 2). One reservation holds 16 MB of test scratch at
// guest address 0x01000000 and, after it, the test kernel's arena at guest 0x02000000 (spec M14-D1). xmem's base is
// set so that both have those guest addresses, and put back when the block ends.
//
// A test puts every structure it shares with a library in the scratch (make, bytes, string) and passes guest addresses.
// On a 64-bit host the block is reserved above 4 GB, so a host pointer that reaches guest memory unconverted cannot be
// a guest address: xmem::guest stops the process naming it.
#include <xkrnl/callconv.h>
#include <xkrnl/kernel.h>
#include <xmem/guest.h>
#include <xplat/xplat.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <type_traits>
#include <utility>

namespace test_support {

// Where guest memory is. Block: one reservation at a non-zero base (the libraries' tests). Identity: xmem's base
// stays 0 and host addresses are guest addresses, the hybrid host's layout (spec M14-D1), for tests that run real x86
// code on host memory (the A/B harness); the kernel keeps its own arena there.
enum class GuestLayout { Block, Identity };

class GuestBlock {
  public:
    static constexpr xmem::GuestAddr kScratchBase = 0x01000000;
    static constexpr size_t kScratchBytes = size_t(16) << 20;
    static constexpr xmem::GuestAddr kArenaBase = 0x02000000;   // spec M14-D1
    // As the kernel's own arena when no host gives one (libs/xkrnl/src/arena.h, kOwnArenaBytes): the 32 MB pool and
    // 64 MB more.
    static constexpr size_t kArenaBytes = size_t(96) << 20;

    explicit GuestBlock(GuestLayout layout = GuestLayout::Block) : layout_(layout), saved_base_(xmem::base()) {
        static_assert(kScratchBase + kScratchBytes == kArenaBase, "the scratch ends where the arena starts");
        const bool identity = layout_ == GuestLayout::Identity;
        region_ = static_cast<uint8_t*>(identity ? xplat_vm_reserve(nullptr, kScratchBytes, 1) : reserve());
        if (!region_ || !xplat_vm_commit(region_, kScratchBytes, XPLAT_VM_READ | XPLAT_VM_WRITE)) {
            std::fprintf(stderr, "GuestBlock: cannot reserve %zu bytes of guest memory\n", kScratchBytes + kArenaBytes);
            std::abort();
        }
        xmem::set_base(identity ? 0 : reinterpret_cast<uintptr_t>(region_) - kScratchBase);
        saved_current_ = current();
        current() = this;
    }
    ~GuestBlock() {
        current() = saved_current_;
        xmem::set_base(saved_base_);
        xplat_vm_release(region_);
    }
    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    // The kernel's arena (xkrnl::Config::arena): reserved, not committed. None in the identity layout (the kernel
    // reserves its own).
    xkrnl::GuestArenaRange arena() const {
        if (layout_ == GuestLayout::Identity) return xkrnl::GuestArenaRange{};
        return xkrnl::GuestArenaRange{region_ + kScratchBytes, kArenaBytes};
    }

    // `size` zeroed bytes of scratch at a multiple of `align` (a power of two up to 4096). Thread-safe: g() of a local
    // may run on a guest thread or the DPC thread while the test's own thread allocates.
    void* bytes(size_t size, size_t align = 16) {
        std::lock_guard<std::mutex> guard(lock_);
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

    // A T in the scratch, initialised from `init`: an object the kernel keeps hold of (an event other threads set, a
    // timer, a DPC) must live in guest memory for as long as the kernel may use it.
    template <typename T>
    T& object(const T& init = T{}) {
        T* p = make<T>();
        *p = init;
        return *p;
    }

    // The guest address of guest memory the test holds.
    static xmem::GuestAddr addr(const void* pointer) { return xmem::guest(pointer); }
    template <typename T>
    static xmem::GuestPtr<T> ptr(T* pointer) {
        return xmem::GuestPtr<T>::from(pointer);
    }

    // Whether `pointer` lies in this block's scratch.
    bool holds(const void* pointer) const {
        const auto p = reinterpret_cast<uintptr_t>(pointer);
        const auto start = reinterpret_cast<uintptr_t>(region_);
        return p >= start && p - start < kScratchBytes;
    }

    // The block a test is using, for g() (one at a time).
    static GuestBlock*& current() {
        static GuestBlock* block = nullptr;
        return block;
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

    GuestLayout layout_;
    uintptr_t saved_base_;
    GuestBlock* saved_current_ = nullptr;
    uint8_t* region_ = nullptr;
    std::mutex lock_;   // guards used_
    size_t used_ = 0;
};

// A test's variable passed to a function that takes a guest pointer: g(&x), or g(array, count). A variable in the
// block's scratch is passed by its own address. Any other (a host local) is copied into the scratch for the call and
// copied back when the full expression ends, so the test reads what the function wrote. Only for calls that are done
// with the memory when they return; an object the kernel keeps goes in the scratch (GuestBlock::object).
template <typename T>
class GuestCopy {
    using Plain = std::remove_const_t<T>;

  public:
    GuestCopy(T* host, size_t count) : host_(host), count_(count) {
        GuestBlock* block = GuestBlock::current();
        if (!host_) return;
        if (!block) {
            std::fprintf(stderr, "g(): no GuestBlock in this test\n");
            std::abort();
        }
        if (block->holds(host_)) {
            guest_ = const_cast<Plain*>(host_);
            host_ = nullptr;   // nothing to copy back
            return;
        }
        guest_ = static_cast<Plain*>(block->bytes(sizeof(T) * count_, alignof(T) < 16 ? 16 : alignof(T)));
        std::memcpy(static_cast<void*>(guest_), host_, sizeof(T) * count_);
    }
    ~GuestCopy() {
        if constexpr (!std::is_const_v<T>) {
            if (host_) std::memcpy(static_cast<void*>(host_), guest_, sizeof(T) * count_);
        }
    }
    GuestCopy(const GuestCopy&) = delete;
    GuestCopy& operator=(const GuestCopy&) = delete;

    // As a guest pointer to T, or to const T.
    template <typename U, typename = std::enable_if_t<std::is_same_v<std::remove_const_t<U>, Plain>>>
    operator xmem::GuestPtr<U>() const {
        return xmem::GuestPtr<U>::from(guest_);
    }
    operator xmem::GuestAddr() const { return guest_ ? xmem::guest(guest_) : 0; }

  private:
    T* host_;
    size_t count_;
    Plain* guest_ = nullptr;
};

template <typename T>
GuestCopy<T> g(T* host, size_t count = 1) {
    return GuestCopy<T>(host, count);
}

// A test's own function with dword-sized parameters, as a routine the kernel can call (xkrnl::host_routine, spec
// M14-D5): routine<&fn>(). Each dword argument becomes the parameter's type; a pointer parameter receives the host
// pointer of the guest address it was given.
template <typename T>
struct IsGuestPtr : std::false_type {};
template <typename T>
struct IsGuestPtr<xmem::GuestPtr<T>> : std::true_type {};

template <typename T>
T from_dword(uint32_t value) {
    if constexpr (std::is_pointer_v<T>) {
        return value ? xmem::host<std::remove_pointer_t<T>>(value) : nullptr;
    } else if constexpr (IsGuestPtr<T>::value) {
        return T::at(value);
    } else {
        return static_cast<T>(value);
    }
}

template <auto F>
struct Trampoline;

// A routine that never returns (a thread that parks itself) makes `return 0` unreachable; MSVC warns about that.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4702)
#endif

template <typename R, typename... A, R(XBOXAPI* F)(A...)>
struct Trampoline<F> {
    static uint32_t call(const uint32_t* args, uint32_t) { return invoke(args, std::index_sequence_for<A...>{}); }
    template <size_t... I>
    static uint32_t invoke([[maybe_unused]] const uint32_t* args, std::index_sequence<I...>) {
        if constexpr (std::is_void_v<R>) {
            F(from_dword<A>(args[I])...);
            return 0;
        } else {
            return uint32_t(F(from_dword<A>(args[I])...));
        }
    }
};

#if defined(_M_IX86)
// On x86 a cdecl function is a different type (elsewhere XCDECL and XBOXAPI are both empty).
template <typename R, typename... A, R(XCDECL* F)(A...)>
struct Trampoline<F> {
    static uint32_t call(const uint32_t* args, uint32_t) { return invoke(args, std::index_sequence_for<A...>{}); }
    template <size_t... I>
    static uint32_t invoke([[maybe_unused]] const uint32_t* args, std::index_sequence<I...>) {
        if constexpr (std::is_void_v<R>) {
            F(from_dword<A>(args[I])...);
            return 0;
        } else {
            return uint32_t(F(from_dword<A>(args[I])...));
        }
    }
};
#endif

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

template <auto F>
xmem::GuestAddr routine() {
    return xkrnl::host_routine(&Trampoline<F>::call);
}

// A host object a test passes through a 32-bit context value (a thread's StartContext, a DPC's context): its host
// context id, and the object again in the routine.
inline xmem::GuestAddr context_of(const void* object) {
    return xkrnl::host_context(const_cast<void*>(object));
}
template <typename T>
T* context_object(xmem::GuestAddr context) {
    return static_cast<T*>(xkrnl::host_context_object(context));
}

}  // namespace test_support
