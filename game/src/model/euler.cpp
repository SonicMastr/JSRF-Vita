// Blending two sets of three 16-bit angles (model.h): 0x0005D3B0. The x87 runs at 53-bit precision (the CRT's
// _controlfp(_PC_53), 0x0017DB1E), so FILD, FMUL and _ftol work on doubles.
#include <cstdlib>

#include "game/convert.h"
#include "game/global.h"
#include "math/math.h"
#include "model/model.h"

namespace game::model {
namespace {

// A 16-bit value the original keeps in the low word of a register whose other bits are stale (MOV AX,[...]; SUB; MOVSX):
// only the low 16 bits of a sum or difference of such values are ever used, so 16-bit arithmetic gives the same bits.
int16_t low_word(uint32_t value) {
    return int16_t(uint16_t(value));
}

// The sum of the absolute values of three angle differences (the compare of 0x0005D53C), each as MAX(x, -x)
// (0x0014C840) on the sign-extended 32-bit values: |-32768| is 32768.
int32_t distance(int32_t x, int32_t y, int32_t z) {
    return math::max_int(x, -x) + math::max_int(y, -y) + math::max_int(z, -z);
}

// FILD of the difference; FMUL t; CALL _ftol; the caller then sign-extends the low word of EAX (MOVSX r32,r16).
int32_t scaled_step(int32_t difference, float t) {
    return low_word(uint32_t(truncate_to_int64(double(difference) * double(t))));
}

}  // namespace

void blend_euler16(const Euler16* to, const Euler16* from, int32_t* out, float t, uint32_t shortest) {
    // FLD t; FCOMP 0.0; TEST AH,0x44; JP: unless t is 0 (ordered), go on. Then the same with 1.0 (0x001C4578).
    if (double(t) == double(global<float>(kZero))) {
        out[0] = from->x;
        out[1] = from->y;
        out[2] = from->z;
        return;
    }
    if (double(t) == double(global<float>(kOne))) {
        out[0] = to->x;
        out[1] = to->y;
        out[2] = to->z;
        return;
    }
    // MOV AX,[EDX]..: the words of `from` (P) and `to` (Q).
    const uint32_t px = uint16_t(from->x), py = uint16_t(from->y), pz = uint16_t(from->z);
    const uint32_t qx = uint16_t(to->x), qy = uint16_t(to->y), qz = uint16_t(to->z);
    // The direct differences (MOVSX of the low word of q - p).
    int32_t dx = low_word(qx - px), dy = low_word(qy - py), dz = low_word(qz - pz);
    if (shortest != 0) {
        // 0x0005D47F..: the differences taken from q moved half a turn (0x8000), and the one with the smaller sum of
        // absolute values wins (JA: the direct sum must be strictly larger). The y difference is -0x8000 - qy - py, not
        // qy - 0x8000 - py (0x0005D48D: MOV EBX,0xFFFF8000; SUB EBX,ESI; ... SUB EBX,[ESP+0x10]); the original's is kept.
        const int32_t ex = low_word(qx - 0x8000u - px);
        const int32_t ey = low_word(0u - 0x8000u - qy - py);
        const int32_t ez = low_word(qz - 0x8000u - pz);
        if (distance(dx, dy, dz) > distance(ex, ey, ez)) {
            dx = ex;
            dy = ey;
            dz = ez;
        }
    }
    // Each is the sign-extended low word of the truncated step added to p's sign-extended word (0x0005D58D..0x0005D5B5).
    out[0] = int16_t(px) + scaled_step(dx, t);
    out[1] = int16_t(py) + scaled_step(dy, t);
    out[2] = int16_t(pz) + scaled_step(dz, t);
}

}  // namespace game::model
