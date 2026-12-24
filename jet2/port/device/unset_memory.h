// Memory that is not zeroed first, for data that is written whole as soon as its room is taken: Jet2's vertices and
// indices of a draw, and the pixels of a converted texture. std::vector writes zeros into every element a resize adds,
// and the program's malloc zeroes every block; at a scene change the two took some 20 ms of the device thread's time.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <new>
#include <vector>

namespace jet2::device {

// std::allocator, but an element made without a value keeps whatever its memory held.
template <class T> struct UnsetAllocator : std::allocator<T> {
    template <class U> struct rebind { using other = UnsetAllocator<U>; };
    UnsetAllocator() = default;
    template <class U> UnsetAllocator(const UnsetAllocator<U> &) {}

    template <class U> void construct(U * at) { ::new (static_cast<void *>(at)) U; }
    template <class U, class... Args> void construct(U * at, Args &&... args) {
        ::new (static_cast<void *>(at)) U(static_cast<Args &&>(args)...);
    }
};

template <class T> using UnsetVector = std::vector<T, UnsetAllocator<T>>;

// Pixels of the game's heap, not zeroed (jet2_platform.h alloc_unset); null when it is full.
struct FreeUnset {
    void operator()(uint32_t * pixels) const;
};
using UnsetPixels = std::unique_ptr<uint32_t[], FreeUnset>;
UnsetPixels unset_pixels(size_t count);

// How far ahead of a vertex the memory is asked for: eight vertices, 96 to 512 bytes at the strides the game uses. A
// vertex that is in no cache is waited for otherwise (fast_hash.h has what the Vita was measured to do).
inline uint32_t vertex_prefetch(uint32_t stride) { return stride * 8; }

}  // namespace jet2::device
