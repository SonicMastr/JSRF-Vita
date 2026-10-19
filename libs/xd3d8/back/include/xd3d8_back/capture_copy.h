#pragma once
// The front's copy of a packet's views into the ring (spec M18-D4.0, D4.2): in `thread` and `deferred` mode every byte
// a packet's production reads is copied at the call, about 6 MiB a heavy frame, almost all of it vertex runs and indices
// the CPU has not touched since they were loaded (no cache of the copying core holds them). The C++17 standard library
// only (and NEON intrinsics on ARMv7), so the portable check builds it with GCC and Clang and for ARM.
//
// Why a copy of its own. A copy from a cold cached source is bound by the reads, and the reads are bound by the memory's
// latency unless something fetches ahead: on the Vita a NEON read of every word costs 8.08 ms/MiB from a cold cached
// source and 2.24 with a PLD 256 bytes ahead (S6, M18 facts §5), and the C library's memcpy (sceClibMemcpy) copied a cold
// source into the 256 KiB ring at 3.69 ms/MiB (S15, T0b profile §8). The spec always said the front copies "with a
// prefetch 256 bytes ahead of the source" (D4.2); the first build used memcpy.
//
// `--d3d-copy plain` keeps memcpy, for the device's comparison. Elsewhere than ARMv7 both are memcpy: the desktops'
// memcpy and hardware prefetchers already stream a cold source.
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace xd3d8 {

// How the front copies a packet's views (--d3d-copy): Prefetch, 64 bytes a step with a prefetch of the source
// kCapturePrefetchBytes ahead (NEON on ARMv7); Plain, the C library's memcpy.
enum class CaptureCopy : uint8_t { Prefetch, Plain };

namespace detail {

// S6's best prefetch distance for cached reads (M18 facts §5; spec M18-D4.2).
constexpr size_t kCapturePrefetchBytes = 256;

// The block copy: whole 64-byte blocks, each after a prefetch of the source kCapturePrefetchBytes ahead, then the tail
// (under 64 bytes) with memcpy. `Blocks` supplies the two operations:
//   static void prefetch(uintptr_t address)              a hint: it never faults, whatever the address (ARM's PLD, x86's
//                                                        PREFETCH); the address may lie past the source's end
//   static void copy64(uint8_t* to, const uint8_t* from) 64 bytes; neither pointer is aligned
// NeonBlocks (capture_copy.cpp) on ARMv7; PortableBlocks below in the tests, which check the block logic on any host.
// The prefetch address is computed as an integer, so no pointer is formed past the source's end.
template <typename Blocks>
void prefetching_copy(uint8_t* to, const uint8_t* from, size_t bytes) {
    while (bytes >= 64) {
        Blocks::prefetch(reinterpret_cast<uintptr_t>(from) + kCapturePrefetchBytes);
        Blocks::copy64(to, from);
        to += 64;
        from += 64;
        bytes -= 64;
    }
    if (bytes != 0) std::memcpy(to, from, bytes);
}

// The block operations on any host: no prefetch, and a 64-byte memcpy.
struct PortableBlocks {
    static void prefetch(uintptr_t) {}
    static void copy64(uint8_t* to, const uint8_t* from) { std::memcpy(to, from, 64); }
};

// Copies `bytes` bytes from `from` to `to` (they do not overlap) the way `kind` says.
void capture_copy(CaptureCopy kind, uint8_t* to, const uint8_t* from, size_t bytes);

}  // namespace detail
}  // namespace xd3d8
