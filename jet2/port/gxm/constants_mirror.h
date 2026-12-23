// The vertex constants' block as both sides of the ring last saw it. A draw's block (a header of 320 bytes and up to 192
// rows of 16) differs from the block before it in a few rows, so only those travel: the recorder keeps a cached copy of
// the last block it sent, its mirror, compares the new block against it a row at a time and writes the rows that differ
// (diff); the player keeps the same mirror, applies them (apply) and fills the slot block from it. Each mirror changes
// only through these two, in ring order.
//
// A row is 16 bytes of the block counted from its start, the header included; the last one may be shorter. A row that
// does not lie wholly inside the block held differs, whatever its bytes. What is written is a run after a run of rows
// that differ: a RowRun and then the rows' bytes, the block's last row cut at its end.
//
// Most rows do not differ, and every compare ends in a move from a NEON register to a core one, which is what a compare
// costs on the Cortex-A9. So four rows that both blocks hold are compared at once, and one by one only when the four
// differ.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include "../device/compare.h"  // words_differ: 16 bytes in NEON registers, one move to a core register

namespace jet2::gxm {

struct RowRun {
    uint16_t first, count;  // rows of the block
};

namespace constants_mirror_detail {

// The compare of one row, or of the block's last and shorter one. A whole row's length is a constant in its call, so
// that words_differ becomes two loads, an exclusive-or and one move to a core register.
inline bool row_differs(const uint8_t* a, const uint8_t* b, uint32_t length) {
    if (length == 16) return jet2::device::words_differ(a, b, 16);
    return jet2::device::words_differ(a, b, length);
}

}  // namespace constants_mirror_detail

class ConstantsMirror {
public:
    static constexpr uint32_t kRowBytes = 16;
    static constexpr uint32_t kGroupRows = 4, kGroupBytes = kGroupRows * kRowBytes;  // rows compared at once

    // The most bytes diff() writes for a block of `bytes`: every row, and one run's header (more runs write less, as
    // each gap between two leaves out at least one row of 16 for a header of 4).
    static constexpr uint32_t runs_room(uint32_t bytes) {
        return (bytes + kRowBytes - 1) / kRowBytes * kRowBytes + static_cast<uint32_t>(sizeof(RowRun));
    }

    struct Diff {
        uint32_t bytes;     // written to `out`
        uint32_t rows;      // and the rows among them
        uint32_t compares;  // compares made: of a group of rows, or of one row
    };

    // Blocks of up to `reserve` bytes are held without allocating.
    explicit ConstantsMirror(uint32_t reserve) { held_.reserve(reserve); }

    // Writes to `out` (room: runs_room(bytes)) the runs of the rows of `block` that differ from the block held, and
    // holds `block` from now on. `block` may be null when `bytes` is 0.
    Diff diff(const void* block, uint32_t bytes, uint8_t* out);
    // Holds the block of `bytes` whose runs these are: `run_bytes` of them, with up to 3 bytes of padding after.
    void apply(const uint8_t* runs, uint32_t run_bytes, uint32_t bytes);

    const uint8_t* data() const { return held_.data(); }
    uint32_t size() const { return static_cast<uint32_t>(held_.size()); }

private:
    std::vector<uint8_t> held_;
};

inline ConstantsMirror::Diff ConstantsMirror::diff(const void* block, uint32_t bytes, uint8_t* out) {
    const uint8_t* from = static_cast<const uint8_t*>(block);
    const uint32_t before = size();
    held_.resize(bytes);
    uint8_t* to = out;
    uint32_t rows_sent = 0, compares = 0, first = 0, count = 0;  // the run of differing rows being gathered

    // Writes the run gathered, and takes its bytes into the block held.
    const auto write_run = [&] {
        const uint32_t at = first * kRowBytes;
        const uint32_t length = std::min(count * kRowBytes, bytes - at);
        const RowRun run{static_cast<uint16_t>(first), static_cast<uint16_t>(count)};
        std::memcpy(to, &run, sizeof run);
        std::memcpy(to + sizeof run, from + at, length);
        std::memcpy(held_.data() + at, from + at, length);
        to += sizeof run + length;
        rows_sent += count;
        count = 0;
    };

    // One row: into the run being gathered when it differs, and the end of that run when it does not.
    const auto take_row = [&](uint32_t row) {
        const uint32_t at = row * kRowBytes;
        const uint32_t length = std::min(kRowBytes, bytes - at);
        const bool held = at + length <= before;
        compares += held;
        const bool differs = !held || constants_mirror_detail::row_differs(from + at, held_.data() + at, length);
        if (differs) {
            if (count == 0) first = row;
            count++;
        } else if (count != 0) {
            write_run();
        }
    };

    const uint32_t rows = (bytes + kRowBytes - 1) / kRowBytes;
    const uint32_t in_both = std::min(bytes, before);  // a group is of whole rows that both blocks hold
    for (uint32_t row = 0; row < rows;) {
        const uint32_t at = row * kRowBytes;
        if (at + kGroupBytes > in_both) {
            take_row(row++);
            continue;
        }
        compares++;
        if (jet2::device::words_differ(from + at, held_.data() + at, kGroupBytes)) {
            for (uint32_t k = 0; k < kGroupRows; k++) take_row(row + k);
        } else if (count != 0) {
            write_run();
        }
        row += kGroupRows;
    }
    if (count != 0) write_run();
    return Diff{static_cast<uint32_t>(to - out), rows_sent, compares};
}

inline void ConstantsMirror::apply(const uint8_t* runs, uint32_t run_bytes, uint32_t bytes) {
    held_.resize(bytes);
    while (run_bytes >= sizeof(RowRun)) {
        RowRun run;
        std::memcpy(&run, runs, sizeof run);
        const uint32_t at = run.first * kRowBytes;
        const uint32_t length = std::min(run.count * kRowBytes, bytes - at);
        std::memcpy(held_.data() + at, runs + sizeof run, length);
        const uint32_t taken = static_cast<uint32_t>(sizeof run) + length;
        runs += taken;
        run_bytes -= taken;
    }
}

}  // namespace jet2::gxm
