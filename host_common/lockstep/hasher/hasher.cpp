#include "hasher.h"

#include <algorithm>
#include <cstring>

namespace host::lockstep {
namespace {

constexpr uint64_t kWordMultiplier = 0x87C37B91114253D5ull;    // MurmurHash3 x64 c1
constexpr uint64_t kRoundMultiplier = 0x4CF5AD432745937Full;   // MurmurHash3 x64 c2

uint64_t rotate_left(uint64_t x, int bits) {
    return (x << bits) | (x >> (64 - bits));
}

bool zeroed_byte(size_t offset, const ZeroedRange* zeroed, size_t zeroed_count) {
    for (size_t i = 0; i < zeroed_count; ++i) {
        if (offset >= zeroed[i].begin && offset < zeroed[i].end) return true;
    }
    return false;
}

}  // namespace

void Hasher::add_word(uint64_t word) {
    state_ = rotate_left(state_ ^ (word * kWordMultiplier), 31) * kRoundMultiplier;
    ++words_;
}

void Hasher::add_words(const uint8_t* data, size_t size) {
    size_t i = 0;
    // The state and the count live in locals inside the loop and are stored once afterwards, so the compiler keeps
    // them in registers instead of writing the members back on every word.
    uint64_t state = state_;
    uint64_t count = 0;
    for (; i + 8 <= size; i += 8) {
        uint64_t word;
        std::memcpy(&word, data + i, 8);   // unaligned-safe; the compiler turns it into one load
        state = rotate_left(state ^ (word * kWordMultiplier), 31) * kRoundMultiplier;   // as add_word
        ++count;
    }
    state_ = state;
    words_ += count;
    if (i < size) {
        uint64_t word = 0;   // a last partial word, zero-padded
        std::memcpy(&word, data + i, size - i);
        add_word(word);
    }
}

void Hasher::add_words_zeroing(const uint8_t* data, size_t size, const ZeroedRange* zeroed, size_t zeroed_count) {
    size_t done = 0;   // bytes of `data` hashed so far, always a multiple of 8
    for (size_t r = 0; r < zeroed_count; ++r) {
        // The words before the range at full speed; then the words the range touches one at a time. A word two
        // ranges share is done once (by the first), and zeroed_byte checks every range.
        const size_t first_word = std::min(size, zeroed[r].begin / 8 * 8);   // a range past the end hashes nothing extra
        if (first_word > done) {
            add_words(data + done, first_word - done);
            done = first_word;
        }
        const size_t end_word = std::min(size, (zeroed[r].end + 7) / 8 * 8);
        for (; done < end_word; done += 8) {
            uint8_t bytes[8] = {};
            std::memcpy(bytes, data + done, std::min<size_t>(8, size - done));   // the last word may be partial
            for (size_t i = 0; i < 8; ++i) {
                if (zeroed_byte(done + i, zeroed, zeroed_count)) bytes[i] = 0;
            }
            uint64_t word;
            std::memcpy(&word, bytes, 8);
            add_word(word);
        }
    }
    if (size > done) add_words(data + done, size - done);
}

uint64_t Hasher::finish() const {
    uint64_t h = state_ ^ (words_ * 8);
    // MurmurHash3's fmix64: every input bit reaches every output bit.
    h ^= h >> 33;
    h *= 0xFF51AFD7ED558CCDull;
    h ^= h >> 33;
    h *= 0xC4CEB9FE1A85EC53ull;
    h ^= h >> 33;
    return h;
}

}  // namespace host::lockstep
