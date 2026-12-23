// Two rows of a table of float4 registers, written for the length of a scope and then put back as they were.
// Jet2's host/device.cpp PlaceOf runs a vertex program on the CPU with the viewport's scale and offset in c58 and c59,
// as the GPU's copy of the constants has them (Prepare). The rows are written into the game's table itself, so that
// the other 190 registers are not copied for each draw placed (device_patches.py, PLACEMENT).
#pragma once

#include <string.h>

namespace jet2::device {

class TemporaryRows {
public:
    TemporaryRows() = default;
    TemporaryRows(const TemporaryRows &) = delete;
    TemporaryRows & operator=(const TemporaryRows &) = delete;
    ~TemporaryRows() {
        if (rows_) memcpy(rows_, saved_, sizeof saved_);
    }

    // Writes two rows at `rows`, once in this object's life; what they held comes back when it ends.
    void write(float (*rows)[4], const float (&first)[4], const float (&second)[4]) {
        rows_ = rows;
        memcpy(saved_, rows, sizeof saved_);
        memcpy(rows[0], first, sizeof first);
        memcpy(rows[1], second, sizeof second);
    }

private:
    float (*rows_)[4] = nullptr;
    float saved_[2][4] = {};
};

}  // namespace jet2::device
