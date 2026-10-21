// Blending two emitter definitions (emitter.h): 0x00060E80. The x87 runs at 53-bit precision (the CRT's
// _controlfp(_PC_53), 0x0017DB1E), so every value the original keeps on the x87 stack is a double.
#include "game/convert.h"
#include "game/global.h"
#include "model/emitter.h"
#include "model/model.h"

namespace game::model {
namespace {

// FLD blend_factor; FLD 1.0; FSUB; FMUL from; FXCH; FMUL to; FADDP; FSTP dword: (1 - w) * a + w * b in doubles, the
// product and the sum each rounded to 53 bits, then to a float (0x00060EA0..0x00060EBA, and the same 41 times).
struct Blender {
    double weight;
    double rest;   // 1.0 - weight

    explicit Blender(float blend_factor)
        : weight(double(blend_factor)), rest(double(global<float>(kOne)) - double(blend_factor)) {}

    double mix(double a, double b) const { return rest * a + weight * b; }
    float of_floats(float a, float b) const { return float(mix(double(a), double(b))); }
    // FILD a; FILD b; the same mix; CALL _ftol (0x0017C3E8); the caller reads EAX only: the low dword of the truncation.
    int32_t of_ints(int32_t a, int32_t b) const { return int32_t(uint32_t(truncate_to_int64(mix(double(a), double(b))))); }
};

}  // namespace

void blend_definitions(Emitter* self) {
    const Definition& from = self->blend_from;
    const Definition& to = self->blend_to;
    Definition& live = self->definition;
    const Blender blend(self->blend_factor);

    // 0x00060E99..0x00060F8F: three keys of the values' first two components and all four colour channels.
    for (int key = 0; key < 3; ++key) {
        for (int component = 0; component < 2; ++component)
            live.key_values[key][component] =
                blend.of_floats(from.key_values[key][component], to.key_values[key][component]);
        for (int channel = 0; channel < 4; ++channel)
            live.colour_keys[key][channel] = blend.of_ints(from.colour_keys[key][channel], to.colour_keys[key][channel]);
    }
    // 0x00060F95 on: the single fields, in the original's order.
    for (int i = 0; i < 3; ++i) live.blended_floats_a[i] = blend.of_floats(from.blended_floats_a[i], to.blended_floats_a[i]);
    live.blended_float_1fc = blend.of_floats(from.blended_float_1fc, to.blended_float_1fc);
    live.blended_int_210 = blend.of_ints(from.blended_int_210, to.blended_int_210);
    live.blended_float_218 = blend.of_floats(from.blended_float_218, to.blended_float_218);
    live.blended_int_21c = blend.of_ints(from.blended_int_21c, to.blended_int_21c);
    for (int i = 0; i < 3; ++i) live.blended_floats_b[i] = blend.of_floats(from.blended_floats_b[i], to.blended_floats_b[i]);
    for (int i = 0; i < 3; ++i) live.blended_floats_c[i] = blend.of_floats(from.blended_floats_c[i], to.blended_floats_c[i]);
    live.blended_int_244 = blend.of_ints(from.blended_int_244, to.blended_int_244);
    live.blended_int_25c = blend.of_ints(from.blended_int_25c, to.blended_int_25c);
    live.blended_float_260 = blend.of_floats(from.blended_float_260, to.blended_float_260);
    live.blended_float_268 = blend.of_floats(from.blended_float_268, to.blended_float_268);
    live.blended_float_2cc = blend.of_floats(from.blended_float_2cc, to.blended_float_2cc);
    live.blended_int_2d0 = blend.of_ints(from.blended_int_2d0, to.blended_int_2d0);
    live.blended_float_2d8 = blend.of_floats(from.blended_float_2d8, to.blended_float_2d8);
    live.blended_int_2dc = blend.of_ints(from.blended_int_2dc, to.blended_int_2dc);
}

}  // namespace game::model
