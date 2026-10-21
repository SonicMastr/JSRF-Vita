// Small functions of the stage file (stage.h): a float table, a setter, two colour packers, and a scene draw.
#include "game/global.h"
#include "game/guest.h"
#include "math/math.h"
#include "stage/stage.h"

namespace game::stage {
namespace {

// A colour channel as the packers make it: clamped to [0, 1] with 0x0014C870 (min with 1.0) and then 0x0014C850 (max
// with 0.0), both stored as floats; times 255 (the x87 product, stored as a float: FMUL by [0x001C4CCC] and FSTP), and
// rounded with 0x0014C690 (CVTSS2SI).
uint32_t channel(float value) {
    const float clamped = math::max_float(math::min_float(value, 1.0f), 0.0f);
    const float scaled = float(double(clamped) * 255.0);
    return uint32_t(math::round_float(scaled));
}

}  // namespace

// 0x000694A0..0x000694B7: CMP EAX,0x5E; JAE (unsigned); the float is FLD'd from the table, or from 0x001C43D0 (0.0).
float float_table_value(const FloatTable* self, uint32_t index) {
    if (index >= 0x5E) return 0.0f;
    return self->values[index];
}

void set_dword_at_04(uint8_t* object, uint32_t value) {
    *reinterpret_cast<uint32_t*>(object + 4) = value;
}

// 0x0006AD20..0x0006AE2B: all four channels are clamped first, then packed: (((a << 8 | b) << 8 | c) << 8) | d.
uint32_t pack_unit_colour4(const float* colour) {
    const uint32_t c0 = channel(colour[0]);
    const uint32_t c1 = channel(colour[1]);
    const uint32_t c2 = channel(colour[2]);
    const uint32_t c3 = channel(colour[3]);
    return (((c0 << 8 | c1) << 8 | c2) << 8) | c3;
}

// 0x0006AE30..0x0006AEFB.
uint32_t pack_unit_colour3(const float* colour) {
    const uint32_t c0 = channel(colour[0]);
    const uint32_t c1 = channel(colour[1]);
    const uint32_t c2 = channel(colour[2]);
    return ((c0 << 8 | c1) << 8) | c2;
}

}  // namespace game::stage
