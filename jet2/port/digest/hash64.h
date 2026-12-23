// A streaming 64-bit FNV-1a hash: the bytes are fed in piece by piece, and their order matters. Two runs of the game are
// compared by it, so only content goes in: never a pointer, an address or a time.
#pragma once

#include <cstddef>
#include <cstdint>

namespace jet2::digest {

struct Hash64 {
    uint64_t value = 0xcbf29ce484222325ull;  // FNV-1a's offset basis

    void bytes(const void* data, size_t count) {
        const auto* at = static_cast<const uint8_t*>(data);
        for (size_t i = 0; i < count; i++) value = (value ^ at[i]) * 0x100000001b3ull;  // FNV's 64-bit prime
    }

    // T has no padding the caller did not zero: padding holds whatever was there before.
    template <typename T>
    void pod(const T& v) {
        bytes(&v, sizeof v);
    }
};

}  // namespace jet2::digest
