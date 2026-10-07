#pragma once
// Guest memory (spec M9-D2). Everything the game sees keeps its Xbox layout and its 32-bit addresses: structures, the
// pointers inside them, the XBE's data sections and the kernel's heap. In this process guest address A is host address
// base + A. The hybrid host maps the XBE at its own addresses, so its base is 0 (the identity); a native build reserves
// one region and sets the base to its start. Unit tests put a buffer behind the addresses they use.
//
// Game code keeps pointers that live in guest memory as GuestPtr<T> (one dword, as the original stores them) and
// works with host pointers (T*) in parameters and locals.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

// Guest memory is the Xbox's little-endian layout, read in place. MSVC targets only little-endian machines.
#if defined(__BYTE_ORDER__)
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "guest memory is read in place: a little-endian host only");
#endif

namespace xmem {

using GuestAddr = uint32_t;

namespace detail {
inline uintptr_t g_base = 0;   // the host address of guest address 0
}  // namespace detail

// The base is set once, before any game code runs (the hybrid host: 0); tests set their own and put it back.
inline void set_base(uintptr_t base) {
    detail::g_base = base;
}
inline uintptr_t base() {
    return detail::g_base;
}

// The host pointer of guest address `address`. Integer arithmetic, so a base of 0 is well defined.
template <typename T>
T* host(GuestAddr address) {
    return reinterpret_cast<T*>(detail::g_base + address);
}

// Whether `pointer` lies within the 4 GB of guest addresses above the base. The subtraction wraps: on a 32-bit host
// every pointer is some guest address (both spaces are 4 GB, so the mapping is modulo 2^32, which a base below a test
// buffer relies on); on a 64-bit host a pointer below the base or 4 GB past it is not one.
inline bool guest_fits(const void* pointer) {
    const uintptr_t offset = reinterpret_cast<uintptr_t>(pointer) - detail::g_base;
    return (uint64_t(offset) >> 32) == 0;   // a shift, not a compare, so a 32-bit build does not warn it always holds
}

// The guest address of a host pointer into guest memory. A pointer outside it cannot be stored where the game would
// read it, so that is a bug and stops the process.
inline GuestAddr guest(const void* pointer) {
    if (!guest_fits(pointer)) {
        std::fprintf(stderr, "xmem: %p is not in guest memory (base %p)\n", pointer,
                     reinterpret_cast<const void*>(detail::g_base));
        std::abort();
    }
    return GuestAddr(reinterpret_cast<uintptr_t>(pointer) - detail::g_base);
}

// A pointer field of an Xbox-layout structure: the guest address, 0 for null.
template <typename T>
class GuestPtr {
  public:
    GuestPtr() = default;
    GuestPtr(std::nullptr_t) {}   // a null pointer: guest address 0

    static GuestPtr from(T* pointer) {
        GuestPtr p;
        p.address_ = pointer ? guest(pointer) : 0;
        return p;
    }
    static GuestPtr at(GuestAddr address) {
        GuestPtr p;
        p.address_ = address;
        return p;
    }

    GuestAddr address() const { return address_; }
    T* get() const { return address_ ? host<T>(address_) : nullptr; }
    T* operator->() const { return get(); }
    T& operator*() const { return *get(); }
    T& operator[](size_t index) const { return get()[index]; }
    explicit operator bool() const { return address_ != 0; }

  private:
    GuestAddr address_ = 0;
};

}  // namespace xmem
