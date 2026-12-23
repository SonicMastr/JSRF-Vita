// Which of the vertex program registers a draw must copy into its constants: the rows written since the last copy,
// not all of them (up to 3 KB a draw, 200 draws a frame: CPU capture m30i-cpu2 and the bench of build m30j,
// jet2.out/opt/device-results-2026-12-22.md).
//
// host/device.cpp keeps the game's registers in s_constants (192 rows of 16 bytes) and each programmed draw's copy in
// s_programConstants.c, which only Prepare writes. Every write of s_constants tells its rows here (the two places are
// D3DDevice_SetVertexShaderConstant and a program's own constants; placement's two rows are put back before it
// returns, temporary_rows.h). So between two copies the program's rows differ from the game's only in the span
// written, in rows the program before did not have, and in rows 58 and 59 when the constant mode makes them the
// viewport's (Prepare writes those two after every copy).
#pragma once

#include <stdint.h>

namespace jet2::device {

class CopiedRegisters {
public:
    // Rows [first, first + count) to copy. count 0: none.
    struct Rows {
        uint32_t first, count;
    };

    // A setter wrote rows [first, first + count) of the registers (the same values or new ones).
    void written(uint32_t first, uint32_t count) {
        if (count == 0) return;
        if (written_low_ >= written_high_) {
            written_low_ = first;
            written_high_ = first + count;
            return;
        }
        if (first < written_low_) written_low_ = first;
        if (first + count > written_high_) written_high_ = first + count;
    }

    // What a draw whose program has registers [0, count) must copy, taken as copied. `mode` is the shader constant
    // mode: it decides whether rows 58 and 59 are the game's or the viewport's, so another mode copies everything.
    Rows stale(uint32_t count, uint32_t mode) {
        if (mode != mode_ || count > copied_count_) {
            // Rows past `count` are not of this mode or were never copied: only [0, count) is known from here on.
            mode_ = mode;
            copied_count_ = count;
            written_low_ = written_high_ = 0;
            return {0, count};
        }
        // The written span, as far as this program has it. What lies past it stays written for a larger program.
        const uint32_t first = written_low_;
        const uint32_t end = written_high_ < count ? written_high_ : count;
        if (first >= end) return {0, 0};
        written_low_ = end;
        if (written_low_ >= written_high_) written_low_ = written_high_ = 0;
        return {first, end - first};
    }

private:
    uint32_t copied_count_ = 0;   // rows [0, copied_count_) were copied in this mode
    uint32_t mode_ = 0;
    uint32_t written_low_ = 0, written_high_ = 0;   // the span written since; empty when low >= high
};

// host/device.cpp's one instance: its setters and Prepare.
inline CopiedRegisters copied_registers;

}  // namespace jet2::device
