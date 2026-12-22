// MUSASHI/ShadowVolumes.cpp's assembly functions (0x0015AAC0-0x0015AC40) in C++: the shadow volume code. Each comment
// gives the assembly's order of operations, which the C++ keeps.
//
// The loops are do-while like the originals': a count of 0 is not guarded (the assembly would run 2^32 times), and
// no caller passes one.
#include "engine.h"

#include "MUSASHI/CDrawBuffer.hpp"

namespace {

inline uint32_t load32(const WORD * source) {
    uint32_t value;
    std::memcpy(&value, source, 4);
    return value;
}

inline void store32(WORD * dest, uint32_t value) {
    std::memcpy(dest, &value, 4);
}

// One side of a volume, two triangles over an edge from a to b. Every vertex is followed by the far one that belongs to
// it, so the far edge goes from a + 1 to b + 1, and the words written are a, b, a + 1, b, b + 1, a + 1. `edge` holds a
// in its low half and b in its high one. The additions are on the whole dword, as INC and ROL do them, so an index of
// 0xFFFF carries into the other half.
inline void write_side(WORD * out, uint32_t edge) {
    store32(out, edge);
    edge += 1;
    store32(out + 2, edge);
    edge = ((edge << 16) | (edge >> 16)) + 1;
    store32(out + 4, edge);
}

}  // namespace

JET2_ENGINE_BEGIN

// 0x0015AAC0. dest[2 * i + 1] = source[i] + light, four lanes (ADDPS), for i < stride >> 1. The vectors are 16 byte
// aligned; the light vector (all four lanes) is read once, each source vector just before its sum is stored.
void __fastcall ExtrudeVertices(float * dest, const float * source, int stride) {
    uint32_t count = (uint32_t)(stride >> 1);
    dest += 4;
#if defined(__i386__) || defined(__x86_64__)
    const __m128 light = _mm_load_ps(g_lightVector);
    do {
        _mm_store_ps(dest, _mm_add_ps(_mm_load_ps(source), light));
        source += 4;
        dest += 8;
    } while (--count != 0);
#else
    const float32x4_t light = vld1q_f32(g_lightVector);
    do {
        vst1q_f32(dest, vaddq_f32(vld1q_f32(source), light));
        source += 4;
        dest += 8;
    } while (--count != 0);
#endif
}

// 0x0015AAF0. facing = 0 when (nx * lx + ny * ly) + nz * lz > 0, else -1: COMISS with CMOVBE, so a dot product of
// exactly zero and an unordered one (NaN) both give -1. The light vector is read once.
void __fastcall MarkFacingTriangles(ShadowTriangle * triangles, UINT count) {
    const float x = g_lightVector[0];
    const float y = g_lightVector[1];
    const float z = g_lightVector[2];
    do {
        const float dot = triangles->normal.x * x + triangles->normal.y * y + triangles->normal.z * z;
        triangles->facing = dot > 0.0f ? 0u : 0xFFFFFFFFu;
        ++triangles;
    } while (--count != 0);
}

// 0x0015AB50. For each triangle that faces the light (facing == 0), and each of its three edges whose neighbour does
// not (facing != 0), writes the two triangles of that side of the volume. Returns the number of triangles written.
// Every read of an edge follows the stores of the edges before it.
int __fastcall WriteSideFaces(WORD * out, const ShadowTriangle * t, UINT count) {
    const ShadowTriangle * const first = t;
    int triangles = 0;
    do {
        if (t->facing == 0) {
            if (first[t->neighbour[0]].facing != 0) {
                write_side(out, load32(&t->index[0]));                 // edge 0 -> 1
                out += 6;
                triangles += 2;
            }
            if (first[t->neighbour[1]].facing != 0) {
                const uint32_t high = t->index[2];
                write_side(out, (high << 16) | t->index[1]);           // edge 1 -> 2
                out += 6;
                triangles += 2;
            }
            if (first[t->neighbour[2]].facing != 0) {
                write_side(out, load32(&t->index[2]));                 // edge 2 -> 3 (index[3] is index[0] again)
                out += 6;
                triangles += 2;
            }
        }
        ++t;
    } while (--count != 0);
    return triangles;
}

// 0x0015ABF0. Closes one end of the volume. The edge (a, b) is the first two words of `edges`; records are six words
// apart. It looks, from the second record on each time, for the first record that begins with the current vertex c,
// takes that record's second vertex d, stops when d is a, else writes the triangle (a, d, c) and goes on from d.
// Returns the number of triangles. As in the assembly there is no bound on the search.
int __fastcall WriteCap(WORD * out, const WORD * edges) {
    const uint32_t start = load32(edges);
    const WORD first = (WORD)start;
    WORD current = (WORD)(start >> 16);
    int triangles = 0;
    for (;;) {
        const WORD * record = edges + 6;
        uint32_t edge = load32(record);
        while ((WORD)edge != current) {
            record += 6;
            edge = load32(record);
        }
        const WORD next = (WORD)(edge >> 16);
        if (next == first) return triangles;
        out[0] = first;
        out[1] = next;
        out[2] = current;
        current = next;
        ++triangles;
        out += 3;
    }
}

// 0x0015AC40. r = the 3x3 of `matrix` (rows 4 floats apart) times `vector`, each row summed left to right; then
// r * (RCPSS(r.x*r.x + r.y*r.y + r.z*r.z) * length) goes to the light vector. The fourth lane is left alone. All
// inputs are read before the first store.
void __fastcall SetLightVector(const float * vector, const float * matrix, float length) {
    float * light = g_lightVector;
    const float vx = vector[0];
    const float vy = vector[1];
    const float vz = vector[2];
    const float x = matrix[0] * vx + matrix[1] * vy + matrix[2] * vz;
    const float y = matrix[4] * vx + matrix[5] * vy + matrix[6] * vz;
    const float z = matrix[8] * vx + matrix[9] * vy + matrix[10] * vz;
    const float scale = engine::reciprocal_estimate(x * x + y * y + z * z) * length;
    light[0] = x * scale;
    light[1] = y * scale;
    light[2] = z * scale;
}

JET2_ENGINE_END
