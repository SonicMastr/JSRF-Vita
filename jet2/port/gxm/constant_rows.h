// A set of rows (float4) of a vertex program's uniform buffer 0, and the copy of those rows into a frame slot.
#pragma once

#include <cstdint>
#include <cstring>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace jet2::gxm {

// The largest program's buffer is 212 rows: the 20 every program starts with and c[192] (Jet2 host/shaders.cpp).
constexpr uint32_t kRowWords = 7;
constexpr uint32_t kMaxRows = kRowWords * 32;
constexpr uint32_t kRowBytes = 16;

struct RowSet {
    uint32_t words[kRowWords] = {};   // bit r: row r

    // Rows below `count` (at most kMaxRows).
    static RowSet first(uint32_t count) {
        RowSet rows;
        for (uint32_t w = 0; w < kRowWords; w++) {
            const uint32_t from = w * 32;
            rows.words[w] = count >= from + 32 ? ~0u : count <= from ? 0u : (1u << (count - from)) - 1;
        }
        return rows;
    }
    void add(uint32_t row) { words[row >> 5] |= 1u << (row & 31); }
    void add(uint32_t from, uint32_t count) {
        for (uint32_t row = from; row < from + count; row++) add(row);
    }
    bool has(uint32_t row) const { return row < kMaxRows && (words[row >> 5] >> (row & 31) & 1); }
    bool empty() const {
        uint32_t any = 0;
        for (const uint32_t word : words) any |= word;
        return any == 0;
    }
    uint32_t count() const {
        uint32_t found = 0;
        for (uint32_t word : words)
            for (; word != 0; word &= word - 1) found++;
        return found;
    }
    // The rows of this set that `other` lacks.
    RowSet without(const RowSet& other) const {
        RowSet rows;
        for (uint32_t w = 0; w < kRowWords; w++) rows.words[w] = words[w] & ~other.words[w];
        return rows;
    }
    // These rows and the others of their lines. A line of the GPU's cache is taken to be 64 bytes, four rows: what
    // libgxm asks of a uniform buffer the cache writes back (SDK reference, Graphics Internals Guide,
    // sceGxmSetVertexUniformBuffer).
    RowSet whole_lines() const {
        RowSet rows;
        for (uint32_t w = 0; w < kRowWords; w++) {
            const uint32_t any = words[w] | words[w] >> 1 | words[w] >> 2 | words[w] >> 3;   // bit 4n: line n has one
            rows.words[w] = (any & 0x11111111u) * 15;
        }
        return rows;
    }
    RowSet operator&(const RowSet& other) const {
        RowSet rows;
        for (uint32_t w = 0; w < kRowWords; w++) rows.words[w] = words[w] & other.words[w];
        return rows;
    }
    RowSet& operator|=(const RowSet& other) {
        for (uint32_t w = 0; w < kRowWords; w++) words[w] |= other.words[w];
        return *this;
    }
    bool operator==(const RowSet& other) const { return std::memcmp(words, other.words, sizeof words) == 0; }
};

// One row to `to`, which is 16-byte aligned: a store of the whole row, so that rows written one after another merge on
// their way to the uncached slot.
inline void copy_row(uint8_t* to, const uint8_t* from) {
#if defined(__ARM_NEON)
    vst1q_u8(static_cast<uint8_t*>(__builtin_assume_aligned(to, 16)), vld1q_u8(from));
#else
    std::memcpy(to, from, kRowBytes);
#endif
}

// `lines` whole lines (64 bytes, four rows) from `from` to `to`, which is 16-byte aligned: the four loads before the
// four stores, and the source asked for some lines ahead when the run is long, so that a miss of the cache does not
// stop the stores (the slot is uncached; a line of the Cortex-A9's own is 32 bytes, so two asks a line here).
inline void copy_lines(uint8_t* to, const uint8_t* from, uint32_t lines) {
#if defined(__ARM_NEON)
    constexpr uint32_t kAhead = 256;   // bytes
    for (; lines != 0; --lines, to += 64, from += 64) {
        if (lines > 4) {
            __builtin_prefetch(from + kAhead);
            __builtin_prefetch(from + kAhead + 32);
        }
        const uint8x16_t a = vld1q_u8(from), b = vld1q_u8(from + 16), c = vld1q_u8(from + 32), d = vld1q_u8(from + 48);
        uint8_t* const at = static_cast<uint8_t*>(__builtin_assume_aligned(to, 16));
        vst1q_u8(at, a);
        vst1q_u8(at + 16, b);
        vst1q_u8(at + 32, c);
        vst1q_u8(at + 48, d);
    }
#else
    std::memcpy(to, from, static_cast<size_t>(lines) * 64);
#endif
}

// The rows of `rows` from `from`, of which there are `from_bytes` bytes (zero past them), to the same rows of `to`
// (16-byte aligned), in ascending order. The number of rows written. `to`'s other rows are not touched. With `by_lines`
// the whole lines of a run are copied a line at a time (copy_lines); the bytes are the same.
inline uint32_t write_rows(uint8_t* to, const void* from, uint32_t from_bytes, const RowSet& rows,
                           bool by_lines = false) {
    const auto* source = static_cast<const uint8_t*>(from);
    const uint32_t whole_rows = from_bytes / kRowBytes;   // the rows `from` has all of
    uint32_t written = 0;
    for (uint32_t w = 0; w < kRowWords; w++) {
        uint32_t bits = rows.words[w];
        while (bits != 0) {
            // A run of rows: adding its lowest bit carries through it.
            const uint32_t first = static_cast<uint32_t>(__builtin_ctz(bits));
            const uint32_t past = bits + (bits & (0u - bits));
            const uint32_t end = past == 0 ? 32u : static_cast<uint32_t>(__builtin_ctz(past));
            bits &= past;
            uint32_t row = w * 32 + first;
            const uint32_t stop = w * 32 + end;
            written += end - first;
            const uint32_t copied = stop < whole_rows ? stop : whole_rows;
            if (by_lines) {
                for (; row < copied && (row & 3) != 0; row++) copy_row(to + row * kRowBytes, source + row * kRowBytes);
                if (row < copied) {
                    const uint32_t lines = (copied - row) / 4;
                    copy_lines(to + row * kRowBytes, source + row * kRowBytes, lines);
                    row += lines * 4;
                }
            }
            for (; row < copied; row++) copy_row(to + row * kRowBytes, source + row * kRowBytes);
            for (; row < stop; row++) {   // past the game's bytes: rare
                uint8_t bytes[kRowBytes] = {};
                const uint32_t at = row * kRowBytes;
                if (at < from_bytes) std::memcpy(bytes, source + at, from_bytes - at);
                copy_row(to + at, bytes);
            }
        }
    }
    return written;
}

}  // namespace jet2::gxm
