// The animation frame step (motion.h): 0x0005E030. The x87 runs at 53-bit precision (the CRT's _controlfp(_PC_53)), so
// each sum is a double, rounded to a float where the original stores it with FSTP dword.
#include "game/global.h"
#include "motion/motion.h"

namespace game::motion {
namespace {

// 0.0, read from the XBE's data as the original's FCOMP does.
double zero() {
    return double(global<float>(kZero));
}

}  // namespace

uint32_t advance_frame(const AnimationHeader* animation, float* frame, float step, uint32_t clamp) {
    // FLD step; FADD [frame]; FSTP to the step's own stack slot (a float), which is then stored to *frame.
    const float advanced = float(double(step) + double(*frame));
    *frame = advanced;

    if (clamp == 0) {
        // FILD of the count; FCOMP of the new frame with it; TEST AH,1; JNE: the loop is skipped when the frame is
        // below the count or unordered, so it runs only for a frame at or past it.
        double count = double(animation->frame_count);
        if (double(advanced) >= count) {
            do {
                // FLD [frame]; FSUB ST(1); FSTP [frame]. The count is loaded again for the test (MOVSX; FILD), which
                // is FCOM count, [frame]; TEST AH,0x41; JNP: go on while the count is below or equal to the frame.
                *frame = float(double(*frame) - count);
                count = double(animation->frame_count);
            } while (count <= double(*frame));
        }
        // FLD [frame]; FCOMP 0.0; TEST AH,5; JP: go on only while the frame is below 0 (ordered). Each pass adds the
        // count (FILD; FADD [frame]; FSTP [frame]).
        while (double(*frame) < zero()) *frame = float(double(animation->frame_count) + double(*frame));
        return 0;
    }

    // FILD count; FSUB 1.0 (0x001C4578): the last frame. FCOMP of the new frame with it; TEST AH,0x41; JNE: past it
    // (neither below, equal nor unordered), FSTP stores the last frame as a float.
    const double last = double(animation->frame_count) - double(global<float>(kOne));
    if (double(advanced) > last) {
        *frame = float(last);
        return 1;
    }
    // FLD the new frame; FCOMP 0.0; TEST AH,5; JP: below 0 (ordered) stores the dword 0.
    if (double(advanced) < zero()) {
        *frame = 0.0f;
        return 1;
    }
    return 0;
}

}  // namespace game::motion
