// The copy into a frame slot, by whichever thread fills it: the render thread, from the recorder's FillSlot and
// FillConstants records (records.h), or the device thread at once (JET2_GXM_SLOT_FILL=device, and what does not fit a
// record). The slots are CPU-uncached memory (memory.h), and writing it is slow: device bench m30j (copy_bench.h) gives
// 1.78 ns a byte for a loop of 4-byte words, 2.51 for 16-byte vectors and 2.56 for memcpy.
#pragma once

#include <cstddef>
#include <cstdint>

namespace jet2::gxm {

// Who writes a draw's constants and streamed vertices into the frame slots (JET2_GXM_SLOT_FILL).
enum class SlotFill : uint8_t {
    kRender,  // the render thread, from records: the default
    kDevice,  // the thread that records, at once: to compare the two on the device
};

namespace slot_fill_detail {
typedef uint32_t Word __attribute__((aligned(1), may_alias));  // 4 bytes at any address
}

// Whole words, then the last bytes. The empty asm keeps each loop a loop: without it the compiler makes a call of
// memcpy or memset of it, or NEON stores (copy_bench.cpp does the same).
inline void fill_slot(uint8_t* to, const uint8_t* from, size_t bytes) {
    using slot_fill_detail::Word;
    size_t at = 0;
    for (; at + 4 <= bytes; at += 4) {
        *reinterpret_cast<Word*>(to + at) = *reinterpret_cast<const Word*>(from + at);
        __asm__ volatile("");
    }
    for (; at < bytes; at++) {
        to[at] = from[at];
        __asm__ volatile("");
    }
}

inline void zero_slot(uint8_t* to, size_t bytes) {
    using slot_fill_detail::Word;
    size_t at = 0;
    for (; at + 4 <= bytes; at += 4) {
        *reinterpret_cast<Word*>(to + at) = 0;
        __asm__ volatile("");
    }
    for (; at < bytes; at++) {
        to[at] = 0;
        __asm__ volatile("");
    }
}

}  // namespace jet2::gxm
