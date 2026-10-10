#pragma once
// The 64-bit hash of the per-frame game state (spec M4b-D8; plan ruling R7). Fed 8 bytes at a time:
//   state starts at 0x9E3779B97F4A7C15;
//   each little-endian word w: state = rotl64(state ^ (w * 0x87C37B91114253D5), 31) * 0x4CF5AD432745937F;
//   finish: state ^ (8 * the number of words), then MurmurHash3's fmix64. A last partial word is zero-padded.
// The two multipliers are MurmurHash3 x64's c1 and c2. Built optimised in every configuration (CMakeLists.txt).
#include <cstddef>
#include <cstdint>

namespace host::lockstep {

// Bytes [begin, end) of the data being hashed that count as zero (spec M4b-D8's exclusions, amendment A4).
struct ZeroedRange {
    size_t begin = 0;
    size_t end = 0;
};

class Hasher {
public:
    void add_word(uint64_t word);
    // `data` needs no alignment. A last partial word (size not a multiple of 8) is zero-padded: the widened
    // game_globals region (0x1EB760-0x27E074, Task 8) is 0x92914 bytes.
    void add_words(const uint8_t* data, size_t size);
    // add_words, with every byte inside one of `zeroed` (sorted, not overlapping) read as 0.
    void add_words_zeroing(const uint8_t* data, size_t size, const ZeroedRange* zeroed, size_t zeroed_count);
    uint64_t finish() const;

private:
    uint64_t state_ = 0x9E3779B97F4A7C15ull;
    uint64_t words_ = 0;
};

}  // namespace host::lockstep
