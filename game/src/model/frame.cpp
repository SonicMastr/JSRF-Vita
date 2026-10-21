// The animation frame step with an unsigned dword frame count (model.h): 0x0005DF50, a sibling of motion::advance_frame
// (0x0005E030). The x87 runs at 53-bit precision (the CRT's _controlfp(_PC_53), 0x0017DB1E): each sum is a double, rounded
// to a float where the original stores it with FSTP dword.
#include "game/global.h"
#include "model/model.h"

namespace game::model {
namespace {

// FILD of the dword, then FADD 2^32 (0x001C4558) when it was negative: the count as an unsigned value, in a double.
double unsigned_count(const FrameCountHeader* header) {
    double count = double(header->count);
    if (header->count < 0) count += double(global<float>(kUnsignedBias));
    return count;
}

}  // namespace

uint32_t advance_frame_wide(const FrameCountHeader* header, float* frame, float step, uint32_t clamp) {
    // FLD step; FADD [frame]; FSTP; MOV [frame],: the new frame is the sum rounded to a float.
    const float advanced = float(double(step) + double(*frame));
    *frame = advanced;
    double count = unsigned_count(header);
    if (clamp == 0) {
        // FCOMP; TEST AH,1; JNE: the loop is skipped when the frame is below the count or unordered.
        if (double(advanced) >= count) {
            do {
                *frame = float(double(*frame) - count);   // FLD [frame]; FSUB ST(1); FSTP [frame]
                count = unsigned_count(header);           // the count is loaded again for the test (FILD; FSTP ST(1))
            } while (count <= double(*frame));            // FCOM [frame]; TEST AH,0x41; JNP: go on while it is not above
        }
        // FLD [frame]; FCOMP 0.0; TEST AH,5; JP: while the frame is below 0 (ordered), the count is added.
        while (double(*frame) < double(global<float>(kZero))) *frame = float(unsigned_count(header) + double(*frame));
        return 0;
    }
    // FSUB 1.0 (0x001C4578): the last frame; FCOMP; TEST AH,0x41; JNE: only a frame above it (ordered) is held there.
    const double last = count - double(global<float>(kOne));
    if (double(advanced) > last) {
        *frame = float(last);
        return 1;
    }
    // A frame below 0 (ordered) becomes the dword 0.
    if (double(advanced) < double(global<float>(kZero))) {
        *frame = 0.0f;
        return 1;
    }
    return 0;
}

}  // namespace game::model
