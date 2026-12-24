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

// The rows of `rows` from `from`, of which there are `from_bytes` bytes (zero past them), to the same rows of `to`
// (16-byte aligned), in ascending order. The number of rows written. `to`'s other rows are not touched.
inline uint32_t write_rows(uint8_t* to, const void* from, uint32_t from_bytes, const RowSet& rows) {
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

// ---- the same rows made into spans once (M49, JET2_M49_ROW_SPANS) ----------------------------------------------------
// A program's rows are the same draw after draw, so the walk over their bits is done once: which lines of the GPU's
// cache they lie in (a word, bit n for rows 4n to 4n + 3), and the runs of those lines. A draw then copies the runs and
// compares words, and no RowSet goes through the stack. write_spans writes the bytes write_rows writes for the whole
// lines of the set, below the block's size.

constexpr uint32_t kLineRows = 4;                          // a line of 64 bytes (RowSet::whole_lines)
constexpr uint32_t kMaxLines = kMaxRows / kLineRows;       // 56: a line set is one 64-bit word
constexpr uint32_t kMaxSpans = kMaxLines / 2;              // every other line

struct RowSpans {
    struct Span {
        uint8_t first, lines;   // in lines
    };
    uint64_t lines = 0;   // bit n: line n has a row of the set
    uint8_t count = 0;    // of the spans, which are ascending
    Span span[kMaxSpans] = {};
};

// The lines that hold rows below `rows`.
inline uint64_t first_lines(uint32_t rows) {
    const uint32_t lines = (rows + kLineRows - 1) / kLineRows;
    return lines >= 64 ? ~0ull : (1ull << lines) - 1;
}

// The rows of these lines.
inline RowSet rows_of_lines(uint64_t lines) {
    RowSet rows;
    for (uint32_t line = 0; line < kMaxLines; line++)
        if (lines >> line & 1) rows.words[line / 8] |= 0xFu << (line % 8 * kLineRows);
    return rows;
}

inline RowSpans row_spans(const RowSet& rows) {
    RowSpans spans;
    for (uint32_t line = 0; line < kMaxLines; line++)
        if (rows.words[line / 8] >> (line % 8 * kLineRows) & 0xFu) spans.lines |= 1ull << line;
    for (uint64_t left = spans.lines; left != 0;) {
        const uint32_t first = static_cast<uint32_t>(__builtin_ctzll(left));
        const uint32_t length = static_cast<uint32_t>(__builtin_ctzll(~(left >> first)));
        spans.span[spans.count++] = {static_cast<uint8_t>(first), static_cast<uint8_t>(length)};
        left &= ~0ull << (first + length);
    }
    return spans;
}

// `lines` whole lines (at least one) from `from` to `to`, which begins a line: 32 bytes a load and a store, the loads
// of a line before its stores, and a line of the same block asked for ahead. The stores go to the slot, which is
// uncached, in ascending order. Written in assembly: clang 18 gives vld1q_u8_x2 a 32-byte alignment (vld1.8 with :256),
// which `from`, the game's block of constants, does not have.
inline void copy_lines(uint8_t* to, const uint8_t* from, uint32_t lines) {
#if defined(__ARM_NEON) && defined(__arm__)
    do {
        __builtin_prefetch(from + 128);
        asm volatile(
            "vld1.8 {d16-d19}, [%[from]]!\n\t"
            "vld1.8 {d20-d23}, [%[from]]!\n\t"
            "vst1.8 {d16-d19}, [%[to]:256]!\n\t"
            "vst1.8 {d20-d23}, [%[to]:256]!"
            : [from] "+r"(from), [to] "+r"(to)
            :
            : "q8", "q9", "q10", "q11", "memory");
    } while (--lines != 0);
#else
    std::memcpy(to, from, static_cast<size_t>(lines) * 64);
#endif
}

// The rows from `row`, which begins a line, to before `stop`, as write_rows writes them. The number of rows.
inline uint32_t write_run(uint8_t* to, const uint8_t* source, uint32_t from_bytes, uint32_t row, uint32_t stop) {
    const uint32_t written = stop - row;
    const uint32_t whole_rows = from_bytes / kRowBytes;
    const uint32_t copied = stop < whole_rows ? stop : whole_rows;
    if (copied >= row + kLineRows) {
        const uint32_t lines = (copied - row) / kLineRows;
        copy_lines(to + row * kRowBytes, source + row * kRowBytes, lines);
        row += lines * kLineRows;
    }
    for (; row < copied; row++) copy_row(to + row * kRowBytes, source + row * kRowBytes);
    for (; row < stop; row++) {   // past the game's bytes: rare
        uint8_t bytes[kRowBytes] = {};
        const uint32_t at = row * kRowBytes;
        if (at < from_bytes) std::memcpy(bytes, source + at, from_bytes - at);
        copy_row(to + at, bytes);
    }
    return written;
}

// The lines of `spans` of a block of `block_rows` rows, from `from` (zero past its `from_bytes`) to `to`, which is
// 64-byte aligned. The number of rows written.
inline uint32_t write_spans(uint8_t* to, const void* from, uint32_t from_bytes, const RowSpans& spans,
                            uint32_t block_rows) {
    const auto* source = static_cast<const uint8_t*>(from);
    uint32_t written = 0;
    for (uint32_t i = 0; i < spans.count; i++) {
        const uint32_t row = spans.span[i].first * kLineRows;
        if (row >= block_rows) break;
        const uint32_t end = row + spans.span[i].lines * kLineRows;
        written += write_run(to, source, from_bytes, row, end < block_rows ? end : block_rows);
    }
    return written;
}

// As write_spans, of a line set that has not been made into spans: the top-up of a block, which is rare.
inline uint32_t write_lines(uint8_t* to, const void* from, uint32_t from_bytes, uint64_t lines, uint32_t block_rows) {
    const auto* source = static_cast<const uint8_t*>(from);
    uint32_t written = 0;
    for (lines &= first_lines(block_rows); lines != 0;) {
        const uint32_t first = static_cast<uint32_t>(__builtin_ctzll(lines));
        const uint32_t length = static_cast<uint32_t>(__builtin_ctzll(~(lines >> first)));
        lines &= ~0ull << (first + length);
        const uint32_t end = (first + length) * kLineRows;
        written += write_run(to, source, from_bytes, first * kLineRows, end < block_rows ? end : block_rows);
    }
    return written;
}

}  // namespace jet2::gxm
