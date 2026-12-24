// A 32-bit hash for change detection on a Cortex-A9. Jet2's HashBytes multiplies 64-bit numbers, which ARMv7 does in
// several instructions each; four 32-bit lanes are one NEON multiply (clang vectorises the loop below).
//
// What it guarantees: a change of any one 32-bit word (or of any one tail byte) always changes the result, as every
// step of a lane is a bijection of the lane and of the word going in, and the final combination is a bijection of each
// lane. Changes of several words are missed with the odds of a 32-bit collision or less. The values are xxHash32's
// primes (Yann Collet, public domain algorithm description); the result is compared only with one made by the same
// build, so it need not match any other hash.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace jet2::device {

namespace hashing {

constexpr uint32_t P1 = 2654435761u, P2 = 2246822519u, P3 = 3266489917u, P4 = 668265263u;

inline uint32_t rotate(uint32_t value, int by) { return (value << by) | (value >> (32 - by)); }
inline uint32_t step(uint32_t lane, uint32_t word) { return rotate(lane + word * P2, 13) * P1; }

// The four lanes become 64 bits: a change of any one lane changes its half.
inline uint64_t combine(const uint32_t (&lane)[4], uint32_t length) {
    const uint32_t low = lane[0] * P3 + rotate(lane[1], 11);
    const uint32_t high = lane[2] * P3 + rotate(lane[3], 11) + length * P4;
    return uint64_t(high) << 32 | low;
}

}  // namespace hashing

// The same hash made in pieces, for the worker, which stops between pieces (verifier.h): blocks() for every piece but
// the last (a multiple of 16 bytes), finish() for the rest.
class Hasher {
public:
    void blocks(const void * data, size_t bytes) {
        const uint8_t * p = static_cast<const uint8_t *>(data);
        length_ += uint32_t(bytes);
        // In registers for the whole run: kept in the object, clang stores and loads them for every block.
        uint32_t lane[4];
        memcpy(lane, lane_, sizeof lane);
        // The data is seldom in the cache, and the Cortex-A9 waits for each of its 32-byte lines unless asked for it
        // ahead: one prefetch for every line. Measured on the Vita for 8 MB: 21 ms, 62 ms with one for every second
        // line and the lanes in the object; from 96 to 512 bytes ahead there is no difference.
        for (; bytes >= CACHE_LINE; bytes -= CACHE_LINE, p += CACHE_LINE) {
            __builtin_prefetch(p + 256);
            block(lane, p);
            block(lane, p + 16);
        }
        if (bytes) block(lane, p);
        memcpy(lane_, lane, sizeof lane);
    }

    uint64_t finish(const void * data, size_t bytes) {
        using namespace hashing;
        const uint8_t * p = static_cast<const uint8_t *>(data);
        const size_t whole = bytes & ~size_t(15);
        blocks(p, whole);
        p += whole;
        bytes -= whole;
        length_ += uint32_t(bytes);
        for (int i = 0; bytes >= 4; bytes -= 4, p += 4, i++) {
            uint32_t word;
            memcpy(&word, p, 4);
            lane_[i] = step(lane_[i], word);
        }
        if (bytes) {
            uint32_t word = 0;
            memcpy(&word, p, bytes);
            lane_[3] = step(lane_[3], word);
        }
        return combine(lane_, length_);
    }

private:
    static constexpr size_t CACHE_LINE = 32;   // the Cortex-A9's

    static void block(uint32_t (&lane)[4], const uint8_t * p) {
        uint32_t word[4];
        memcpy(word, p, 16);
        for (int i = 0; i < 4; i++) lane[i] = hashing::step(lane[i], word[i]);
    }

    uint32_t lane_[4] = { hashing::P1 + hashing::P2, hashing::P2, 0, uint32_t(0) - hashing::P1 };
    uint32_t length_ = 0;
};

inline uint64_t hash_bytes(const void * data, size_t bytes) { return Hasher().finish(data, bytes); }

// The first and last words and those a third and two thirds in: read at every use of a kept draw, so that a buffer
// rewritten whole without notice is seen at once. A buffer under 16 bytes is read whole.
inline uint64_t sample_bytes(const void * data, size_t bytes) {
    using namespace hashing;
    if (bytes < 16) return hash_bytes(data, bytes);
    const uint8_t * p = static_cast<const uint8_t *>(data);
    const size_t at[4] = { 0, (bytes / 3) & ~size_t(3), (bytes * 2 / 3) & ~size_t(3), bytes - 4 };
    uint32_t lane[4] = { P1 + P2, P2, 0, uint32_t(0) - P1 };
    for (int i = 0; i < 4; i++) {
        uint32_t word;
        memcpy(&word, p + at[i], 4);
        lane[i] = step(lane[i], word);
    }
    return combine(lane, uint32_t(bytes));
}

}  // namespace jet2::device
