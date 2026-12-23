#include "copy_bench.h"

#include <chrono>
#include <cstdio>
#include <cstring>

namespace jet2::gxm {

namespace {

constexpr uint32_t kRingBytes = 1u << 20;
constexpr uint32_t kResidentBytes = 16u << 10;

// 16 bytes at any address. Used as a type by name only: GCC drops the alignment of a typedef passed as a template
// argument (platform/src/small_copy.h found that the hard way).
typedef unsigned char Vector16 __attribute__((vector_size(16), aligned(1), may_alias));
typedef uint32_t Word __attribute__((aligned(1), may_alias));

// Keeps the compiler from seeing a loop as one memcpy: the bench must run the loop that is written.
inline void keep_the_loop() { __asm__ volatile(""); }

uint32_t aligned16(uint32_t bytes) { return (bytes + 15u) & ~15u; }

// Copies `blocks` blocks of `from` into `to`, one after the other, again from the start when the next would not fit.
// Returns nanoseconds a byte.
template <class Copy>
double time_copies(uint8_t* to, uint32_t room, const std::vector<uint8_t>& from, uint32_t blocks, Copy copy) {
    const uint32_t block = static_cast<uint32_t>(from.size());
    const uint32_t step = aligned16(block);
    uint32_t at = 0;
    const auto start = std::chrono::steady_clock::now();
    for (uint32_t n = 0; n < blocks; n++) {
        if (at + block > room) at = 0;
        copy(to + at, from.data(), block);
        at += step;
    }
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start);
    const double bytes = static_cast<double>(blocks) * block;
    return bytes > 0 ? static_cast<double>(ns.count()) / bytes : 0.0;
}

// The library's copy, called with a size the compiler does not know: the call the recorder made into the slots when
// this bench was written (the slots are now filled by slot_fill.h's word loop).
void copy_by_memcpy(uint8_t* to, const uint8_t* from, size_t bytes) {
    void* (*volatile copy)(void*, const void*, size_t) = std::memcpy;
    copy(to, from, bytes);
}

}  // namespace

namespace copy_bench_detail {

void copy_by_vectors(uint8_t* to, const uint8_t* from, size_t bytes) {
    size_t at = 0;
    for (; at + 64 <= bytes; at += 64) {
        const Vector16 a = *reinterpret_cast<const Vector16*>(from + at);
        const Vector16 b = *reinterpret_cast<const Vector16*>(from + at + 16);
        const Vector16 c = *reinterpret_cast<const Vector16*>(from + at + 32);
        const Vector16 d = *reinterpret_cast<const Vector16*>(from + at + 48);
        *reinterpret_cast<Vector16*>(to + at) = a;
        *reinterpret_cast<Vector16*>(to + at + 16) = b;
        *reinterpret_cast<Vector16*>(to + at + 32) = c;
        *reinterpret_cast<Vector16*>(to + at + 48) = d;
        keep_the_loop();
    }
    for (; at < bytes; at++) {
        to[at] = from[at];
        keep_the_loop();
    }
}

void copy_by_words(uint8_t* to, const uint8_t* from, size_t bytes) {
    size_t at = 0;
    for (; at + 4 <= bytes; at += 4) {
        *reinterpret_cast<Word*>(to + at) = *reinterpret_cast<const Word*>(from + at);
        keep_the_loop();
    }
    for (; at < bytes; at++) {
        to[at] = from[at];
        keep_the_loop();
    }
}

}  // namespace copy_bench_detail

std::vector<uint8_t> CopyBench::block() {
    std::vector<uint8_t> bytes(kBlockBytes);
    for (uint32_t i = 0; i < kBlockBytes; i++) bytes[i] = static_cast<uint8_t>(i * 13 + 5);
    return bytes;
}

CopyBench::Times CopyBench::run(uint8_t* uncached, uint32_t bytes, uint32_t blocks) {
    const std::vector<uint8_t> from = block();
    std::vector<uint8_t> ring(kRingBytes), resident(kResidentBytes);
    Times times;
    // The loops first and memcpy last: the uncached memory's first block is left as memcpy wrote it.
    times.vectors_uncached = time_copies(uncached, bytes, from, blocks, copy_bench_detail::copy_by_vectors);
    times.words_uncached = time_copies(uncached, bytes, from, blocks, copy_bench_detail::copy_by_words);
    times.memcpy_uncached = time_copies(uncached, bytes, from, blocks, copy_by_memcpy);
    times.memcpy_ring = time_copies(ring.data(), kRingBytes, from, blocks, copy_by_memcpy);
    times.memcpy_resident = time_copies(resident.data(), kResidentBytes, from, blocks, copy_by_memcpy);
    return times;
}

std::string CopyBench::line(const Times& times) {
    char text[320];
    std::snprintf(text, sizeof text,
                  "gxm: copy bench, %u-byte blocks, ns a byte: to uncached memory by memcpy %.2f, by 16-byte vectors "
                  "%.2f, by words %.2f; to cached memory by memcpy, a megabyte in turn %.2f, 16 KB in turn %.2f",
                  kBlockBytes, times.memcpy_uncached, times.vectors_uncached, times.words_uncached, times.memcpy_ring,
                  times.memcpy_resident);
    return text;
}

}  // namespace jet2::gxm
