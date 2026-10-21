// Two billboard writers of the emitter's source file (model.h): a quad of six vertices (two triangles) around a centre,
// 0x00060010 (scaled by a size) and 0x00060120 (by two half-axes). The x87 runs at 53-bit precision (the CRT's
// _controlfp(_PC_53), 0x0017DB1E), so a product and a sum the original does between loads and a FSTP is one rounding to a
// float of a double expression.
#include "model/model.h"

namespace game::model {
namespace {

constexpr uint32_t kOneBits = 0x3F800000u;   // MOV ESI,0x3F800000

// The six vertices as the originals lay them out: position, colour, then the texture coordinates (as dwords).
void write_quad(BillboardVertex* out, const BillboardVertex corners[4], uint32_t colour) {
    // corners: the vertices at +0x00 (u 0, v 1), +0x18 (0, 0), +0x30 (1, 0) and +0x78 (1, 1); the fourth and fifth are
    // REP MOVSD copies of the first and the third.
    out[0] = corners[0];
    out[1] = corners[1];
    out[2] = corners[2];
    out[3] = corners[0];
    out[4] = corners[2];
    out[5] = corners[3];
    for (int i = 0; i < 6; ++i) out[i].colour = colour;
}

BillboardVertex corner(float x, float y, float z, uint32_t u_bits, uint32_t v_bits) {
    BillboardVertex v;
    v.x = x;
    v.y = y;
    v.z = z;
    v.colour = 0;
    v.u_bits = u_bits;
    v.v_bits = v_bits;
    return v;
}

}  // namespace

void write_scaled_billboard(BillboardVertex* out, const Vector3* centre, const float basis[12], float size,
                                        float /*unused*/, uint32_t colour) {
    // float(size * basis[i] + centre): the FMUL and the FADD in doubles, then one FSTP dword.
    const auto at = [&](int first) {
        return corner(float(double(size) * double(basis[first]) + double(centre->x)),
                      float(double(size) * double(basis[first + 1]) + double(centre->y)),
                      float(double(size) * double(basis[first + 2]) + double(centre->z)), 0, 0);
    };
    BillboardVertex corners[4] = {at(6), at(0), at(3), at(9)};
    corners[0].u_bits = 0;
    corners[0].v_bits = kOneBits;
    corners[1].u_bits = 0;
    corners[1].v_bits = 0;
    corners[2].u_bits = kOneBits;
    corners[2].v_bits = 0;
    corners[3].u_bits = kOneBits;
    corners[3].v_bits = kOneBits;
    write_quad(out, corners, colour);
}

void write_axes_billboard(BillboardVertex* out, const Vector3* centre, const float basis[12], uint32_t colour) {
    // The centre plus or minus the half-axes basis[6..8] and basis[9..11], each sum or difference one rounding of a double.
    const auto plus = [&](int first) {
        return corner(float(double(centre->x) + double(basis[first])), float(double(centre->y) + double(basis[first + 1])),
                      float(double(centre->z) + double(basis[first + 2])), 0, 0);
    };
    const auto minus = [&](int first) {
        return corner(float(double(centre->x) - double(basis[first])), float(double(centre->y) - double(basis[first + 1])),
                      float(double(centre->z) - double(basis[first + 2])), 0, 0);
    };
    BillboardVertex corners[4] = {plus(6), minus(9), minus(6), plus(9)};
    corners[0].u_bits = 0;
    corners[0].v_bits = kOneBits;
    corners[1].u_bits = 0;
    corners[1].v_bits = 0;
    corners[2].u_bits = kOneBits;
    corners[2].v_bits = 0;
    corners[3].u_bits = kOneBits;
    corners[3].v_bits = kOneBits;
    write_quad(out, corners, colour);
}

}  // namespace game::model
