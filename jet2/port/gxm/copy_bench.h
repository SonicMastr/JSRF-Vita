// What copying a draw's constants costs by where the copy goes, measured once at start-up with JET2_COPY_BENCH=1.
//
// The frame slots are uncached memory (frame_slots.h), and a CPU profile shows memcpy's time without saying how much
// of it is the slots' (docs/superpowers/notes: the device results of 2026-12-23). The bench copies one block the
// size of a programmed draw's constants, many times over:
// - to the uncached memory it is given, block after block as the recorder fills a slot: by memcpy, by a loop of
//   16-byte vectors and by a loop of words, which says whether a loop of our own would beat the library's;
// - to a megabyte of cached memory taken in turn, as a ring's memory is;
// - to 16 KB of cached memory taken in turn, which stays in the first-level cache (32 KB of data a core).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace jet2::gxm {

namespace copy_bench_detail {

// The bench's own loops. Not for other use: memcpy is the port's copy.
void copy_by_vectors(uint8_t* to, const uint8_t* from, size_t bytes);   // 64 bytes a turn, then bytes
void copy_by_words(uint8_t* to, const uint8_t* from, size_t bytes);     // 4 bytes a turn, then bytes

}  // namespace copy_bench_detail

class CopyBench {
public:
    // A vertex program's constants as device.cpp sends them: its header of 320 bytes and 144 rows of 16, the mean of
    // the title's flyover (2.6 KB a block).
    static constexpr uint32_t kBlockBytes = 320 + 144 * 16;
    static_assert(kBlockBytes == 2624, "the line names this size");
    static constexpr uint32_t kBlocks = 1536;   // about 4 MB each way: some 20 ms at 5 ns a byte

    // Nanoseconds a byte copied.
    struct Times {
        double memcpy_uncached = 0, vectors_uncached = 0, words_uncached = 0;
        double memcpy_ring = 0, memcpy_resident = 0;
    };

    // uncached: `bytes` of it, at least one block, 16-byte aligned; written from its start, again from its start
    // when the next block would not fit. Its content is lost.
    static Times run(uint8_t* uncached, uint32_t bytes, uint32_t blocks = kBlocks);
    static std::string line(const Times& times);
    static std::vector<uint8_t> block();   // the bytes that are copied
};

}  // namespace jet2::gxm
