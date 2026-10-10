#pragma once
#include <cstddef>
#include <cstdint>

namespace xkrnl {
// Host streaming state for the existing FIPS 180-4 implementation. This is
// host memory, not a guest pointer; XcSHA* still copy their 116-byte context.
struct Sha1State {
    uint32_t h[5];
    uint64_t total_bytes;
    uint8_t block[64];
    uint32_t block_used;
};
Sha1State sha1_initial_state();
void sha1_update(Sha1State& state, const void* data, size_t bytes);
void sha1_finish(Sha1State& state, uint8_t digest[20]);
} // namespace xkrnl
