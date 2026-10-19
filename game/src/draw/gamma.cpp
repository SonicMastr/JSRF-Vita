// The gamma ramp's builder, 0x00151DD0 (draw.h; plan M18 T6.4). The original works on the x87 at 53 bits (the CRT's
// _controlfp(_PC_53)): each value it keeps on the x87 stack is a double here, and each dword it stores is a float
// (spec M9-D6). Its comparisons are FCOMP with a float constant, then FNSTSW and TEST AH (spec M10-D4):
//   TEST AH,0x41; JP   taken when greater or unordered    -> !(x <= c)
//   TEST AH,1;    JNE  taken when less or unordered       -> !(x >= c)
//   TEST AH,0x44; JP   taken when not equal or unordered  -> !(x == c)
//   TEST AH,0x44; JNP  taken when equal                   ->  (x == c)
#include <cstring>

#include "draw/draw.h"
#include "math/math.h"

namespace game::draw {

namespace {

// The float constants the original reads (.rdata).
constexpr double kOne = 1.0;               // 0x001C4578
constexpr double kMinusOne = -1.0;         // 0x001C4574
constexpr double kZero = 0.0;              // 0x001C43D0
constexpr double kHalfRange = 128.0;       // 0x001CD08C
constexpr double kFull = 255.0;            // 0x001C4CCC
constexpr double kMinusHalfRange = -128.0; // 0x001E126C
// 0x001C4CC8: the float nearest 1/255 (0x3B808081), read as that float.
constexpr float kInverseFull = 0.003921568859368563f;

// One entry of a linear ramp: FILD i; FMUL slope; FADD offset; FSTP dword (0x00151ECB-0x00151EE2): the sum at 53 bits,
// stored as a float; then clamp_float(sum, 0, 255) (0x0014CCA0, which also stores its result at 0x00264BB4), stored
// as a float again, and truncate_float (0x0014C6A0, CVTTSS2SI); the byte is AL. The loop's JGE over the unsigned
// correction (FADD 2^32 at 0x001C4558) is always taken: the index is below 256.
uint8_t ramp_entry(uint32_t i, float slope, float offset) {
    const float sum = float(double(int32_t(i)) * double(slope) + double(offset));
    const float clamped = math::clamp_float(sum, 0.0f, 255.0f);
    return uint8_t(math::truncate_float(clamped));
}

}  // namespace

uint32_t build_gamma_ramp(GammaControl* self, float contrast, float brightness, uint32_t channels) {
    // 0x00151DDC-0x00151E28: both arguments in [-1, 1], the contrast first; NaN fails.
    if (!(contrast <= kOne) || !(contrast >= kMinusOne) || !(brightness <= kOne) || !(brightness >= kMinusOne))
        return kInvalidArgument;

    uint8_t ramp[256];   // the original's stack buffer at [ESP+0x18]
    if (contrast == kOne) {
        // 0x00151E3E: REP STOSD of 0x20 zero dwords, then 0x20 dwords of 0xFFFFFFFF.
        std::memset(ramp, 0x00, 128);
        std::memset(ramp + 128, 0xFF, 128);
    } else if (!(contrast >= kZero)) {
        // 0x00151F0D (contrast below 0). Its first test (FCOMP 1.0; TEST AH,0x41; JP, skipping the ramp) cannot be
        // taken: the contrast is at most 1 here. p = c * -128, q = c * 128 + 255, then
        // slope = (q - p) * k and offset = (255 p - q * 0) * k, k the float 1/255, each stored as a float.
        const double p = double(contrast) * kMinusHalfRange;
        const double q = double(contrast) * kHalfRange + kFull;
        const float slope = float((q - p) * double(kInverseFull));
        const float offset = float((p * kFull - q * kZero) * double(kInverseFull));
        for (uint32_t i = 0; i < 256; ++i) ramp[i] = ramp_entry(i, slope, offset);
    } else {
        // 0x00151E78 (contrast 0 or above, below 1): t = c * 128, u = 255 - t, v = u - t, then slope = 255 / v and
        // offset = (u * 0 - t * 255) / v, each stored as a float (FSTP at 0x00151E96 and 0x00151EB0).
        const double t = double(contrast) * kHalfRange;
        const double u = kFull - t;
        const double v = u - t;
        const float slope = float(kFull / v);
        const float offset = float((u * kZero - t * kFull) / v);
        for (uint32_t i = 0; i < 256; ++i) ramp[i] = ramp_entry(i, slope, offset);
    }

    if (!(brightness == kZero)) {
        // 0x00151FBA: FLD b; FMUL 255.0; FSTP dword; truncate_float, then each entry plus that through
        // clamp_int(ECX = entry + it, EDX = 0, stack 0xFF) (0x0014CC60). clamp_int's parameters are (high = ECX,
        // low = EDX, value = stack), so the original passes the sum as the high limit and 0xFF as the value:
        // min(0xFF, sum), then max(that, 0), which is the sum clamped to 0-255 all the same.
        const int32_t add = math::truncate_float(float(double(brightness) * kFull));
        for (uint32_t i = 0; i < 256; ++i) {
            const int32_t sum = int32_t(ramp[i]) + add;
            ramp[i] = uint8_t(math::clamp_int(/*high, ECX*/ sum, /*low, EDX*/ 0, /*value, stack*/ 0xFF));
        }
    }

    // 0x00151FF3-0x00152045: REP MOVSD of 0x40 dwords into each table the channel names, red, then green, then blue.
    if (channels == kGammaRed || channels == kGammaAll) std::memcpy(self->ramp.red, ramp, 256);
    if (channels == kGammaGreen || channels == kGammaAll) std::memcpy(self->ramp.green, ramp, 256);
    if (channels == kGammaBlue || channels == kGammaAll) std::memcpy(self->ramp.blue, ramp, 256);
    return 0;
}

}  // namespace game::draw
