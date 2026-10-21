// The emitter's timelines (model.h): the scalar of 0x000619D0 and the colour of 0x000613F0, each three keys at four
// times with an ease between them. The x87 runs at 53-bit precision (the CRT's _controlfp(_PC_53), 0x0017DB1E): a value
// the original keeps on the x87 stack is a double here, and a dword it stores is a float.
#include <cstring>

#include "game/convert.h"
#include "game/global.h"
#include "math/math.h"
#include "model/emitter.h"
#include "model/model.h"

namespace game::model {
namespace {

// Elapsed time between two ints, wrapping as SUB does.
int32_t difference(int32_t later, int32_t earlier) {
    return int32_t(uint32_t(later) - uint32_t(earlier));
}

// The low dword of _ftol's result, the part every caller reads (EAX).
int32_t ftol(double value) {
    return int32_t(uint32_t(truncate_to_int64(value)));
}

// The binary angle of a fraction of a quarter turn: FMUL 90.0 (0x001CB080), FMUL 182.04445 (0x001C4C6C), CALL _ftol.
int32_t quarter_turn_angle(double fraction) {
    return ftol(fraction * double(global<float>(kNinety)) * double(global<float>(kDegreesToAngle)));
}

// One span of a component (0x000619D0): the fraction of the way from `start` to `end` is a double quotient rounded to a
// float (FIDIV; FSTP dword). Mode 0 is (1 - f) * a + f * b; mode 1 is sin(angle of f) * (b - a) + a, mode 2 is
// (1 - cos(angle of f)) * (b - a) + a (0x00061A3B..0x00061A7F); each plus the particle's offset.
double span_value(int32_t age, int32_t start, int32_t end, int32_t mode, float a, float b, float offset) {
    const float fraction = float(double(difference(age, start)) / double(difference(end, start)));
    const double one = double(global<float>(kOne));
    if (mode == 0) return ((one - double(fraction)) * double(a) + double(fraction) * double(b)) + double(offset);
    double ease;
    if (mode == 1)
        ease = double(math::sin_of(quarter_turn_angle(double(fraction))));
    else if (mode == 2)
        ease = one - double(math::cos_of(quarter_turn_angle(double(fraction))));
    else
        // The x87 stack still holds the 0.0 the function loaded first, and the offset is added to it (so a -0.0 offset
        // gives +0.0).
        return double(global<float>(kZero)) + double(offset);
    return (ease * (double(b) - double(a)) + double(a)) + double(offset);
}

// The four channels of a held key, packed with SHL 8 and OR and no mask (0x0006197A).
uint32_t pack_held(const int32_t channels[4]) {
    uint32_t packed = uint32_t(channels[0]);
    for (int i = 1; i < 4; ++i) packed = (packed << 8) | uint32_t(channels[i]);
    return packed;
}

// The four channels of a blend, each the low word of the result zero-extended (MOVZX r32,r16) and packed the same way.
uint32_t pack_blended(const int32_t channels[4]) {
    uint32_t packed = uint32_t(channels[0]) & 0xFFFFu;
    for (int i = 1; i < 4; ++i) packed = (packed << 8) | (uint32_t(channels[i]) & 0xFFFFu);
    return packed;
}

// One span of the colour (0x000613F0): the fraction is the double quotient, kept as a double. Mode 0 is
// a * (1 - f) + b * f per channel; modes 1 and 2 are ease * (b - a) + a with the ease from the angle of the fraction (the
// sine or cosine is called again for each channel and gives the same value); any other mode gives every channel the
// span's length (the original's value stored for FIDIV, read back for each channel).
uint32_t blended_colour(int32_t age, int32_t start, int32_t end, int32_t mode, const int32_t a[4], const int32_t b[4]) {
    const double fraction = double(difference(age, start)) / double(difference(end, start));
    const double one = double(global<float>(kOne));
    int32_t channels[4];
    if (mode == 0) {
        const double rest = one - fraction;
        for (int i = 0; i < 4; ++i) channels[i] = ftol(double(a[i]) * rest + double(b[i]) * fraction);
    } else if (mode == 1 || mode == 2) {
        const int32_t angle = quarter_turn_angle(fraction);
        for (int i = 0; i < 4; ++i) {
            const double ease = mode == 1 ? double(math::sin_of(angle)) : one - double(math::cos_of(angle));
            channels[i] = ftol(ease * double(difference(b[i], a[i])) + double(a[i]));
        }
    } else {
        for (int i = 0; i < 4; ++i) channels[i] = difference(end, start);
    }
    return pack_blended(channels);
}

}  // namespace

double component_value(Emitter* self, int32_t particle, int32_t component) {
    const Definition& d = self->definition;
    const int32_t age = self->particles[size_t(particle)]->age;
    // 0x000619DE..: the particle's component among its three floats, particle * 3 + component.
    const float offset = self->offsets[size_t(particle) * 3 + size_t(component)];
    const float first = d.key_values[0][component], second = d.key_values[1][component], third = d.key_values[2][component];
    const int32_t t0 = d.component_times[0][component], t1 = d.component_times[1][component];
    if (age <= t0) return double(first) + double(offset);
    if (age <= t1) return span_value(age, t0, t1, d.component_modes[0][component], first, second, offset);
    const int32_t t2 = d.component_times[2][component];
    if (age <= t2) return double(second) + double(offset);
    const int32_t t3 = d.component_times[3][component];
    if (age > t3) return double(first) + double(offset);
    return span_value(age, t2, t3, d.component_modes[1][component], second, third, offset);
}

uint32_t particle_colour(Emitter* self, int32_t particle) {
    const Definition& d = self->definition;
    const int32_t age = self->particles[size_t(particle)]->age;
    const int32_t t0 = d.colour_times[0], t1 = d.colour_times[1], t2 = d.colour_times[2], t3 = d.colour_times[3];
    uint32_t packed;
    if (age <= t0) {
        packed = pack_held(d.colour_keys[0]);
    } else if (age <= t1) {
        packed = blended_colour(age, t0, t1, d.colour_modes[0], d.colour_keys[0], d.colour_keys[1]);
    } else if (age <= t2) {
        packed = pack_held(d.colour_keys[1]);
    } else if (age > t3) {
        packed = pack_held(d.colour_keys[2]);
    } else {
        packed = blended_colour(age, t2, t3, d.colour_modes[1], d.colour_keys[1], d.colour_keys[2]);
    }
    // 0x00061989: CMP [alpha], 0x3F800000 (the bits of 1.0). Any other alpha scales the top byte (FILD of the byte times
    // the float, _ftol, the low word shifted up by 24) and keeps the other three.
    uint32_t alpha_bits;
    std::memcpy(&alpha_bits, &self->alpha, 4);
    if (alpha_bits != 0x3F800000u) {
        const double top = double(int32_t(packed >> 24)) * double(self->alpha);
        packed = ((uint32_t(ftol(top)) & 0xFFFFu) << 24) + (packed & 0x00FFFFFFu);
    }
    return packed;
}

}  // namespace game::model
