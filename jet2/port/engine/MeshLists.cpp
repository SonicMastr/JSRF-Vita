// MUSASHI/MeshLists.cpp's assembly functions (0x0015B300-0x0015D1C0) in C++: the outline and quad vertex builders,
// vertex skinning, bone transforms and vertex interpolation. Each comment gives the assembly's order of operations,
// which the C++ keeps.
//
// Every loop of the assembly ends with "dec ecx; jne", so it is a do-while: a count of 0 (and, where noted, 1) runs
// away until it faults, exactly as the original would. No caller of the game passes such a count.
//
// The packed SSE is written once, over the few operations of Float4 below, which have an SSE and a NEON form. On a
// Cortex-A9 the NEON unit flushes denormals to zero and returns the default NaN, unlike SSE.
#include "engine.h"

#include "MUSASHI/CDrawBuffer.hpp"

JET2_ENGINE_BEGIN

namespace mesh_lists {

#if defined(__i386__) || defined(__x86_64__)
typedef __m128 Float4;

inline Float4 load4(const float * p) { return _mm_loadu_ps(p); }
// Three floats only, lane 3 zero: the assembly's MOVUPS also reads a fourth float that it never uses, which may lie
// past the end of the array.
inline Float4 load3(const float * p) { return _mm_setr_ps(p[0], p[1], p[2], 0.0f); }
inline Float4 splat(const float * p) { return _mm_set1_ps(*p); }
inline Float4 make4(float x, float y, float z, float w) { return _mm_setr_ps(x, y, z, w); }
inline Float4 add4(Float4 a, Float4 b) { return _mm_add_ps(a, b); }
inline Float4 sub4(Float4 a, Float4 b) { return _mm_sub_ps(a, b); }
inline Float4 mul4(Float4 a, Float4 b) { return _mm_mul_ps(a, b); }
inline void store4(float * p, Float4 v) { _mm_storeu_ps(p, v); }
inline void storeLow(float * p, Float4 v) { _mm_storel_pi((__m64 *)p, v); }    // MOVLPS: lanes 0 and 1
inline void storeHigh(float * p, Float4 v) { _mm_storeh_pi((__m64 *)p, v); }   // MOVHPS: lanes 2 and 3
inline void store3(float * p, Float4 v) {
    _mm_storel_pi((__m64 *)p, v);
    _mm_store_ss(p + 2, _mm_movehl_ps(v, v));
}
#else
typedef float32x4_t Float4;

inline Float4 load4(const float * p) { return vld1q_f32(p); }
inline Float4 load3(const float * p) {
    return vcombine_f32(vld1_f32(p), vld1_lane_f32(p + 2, vdup_n_f32(0.0f), 0));
}
inline Float4 splat(const float * p) { return vld1q_dup_f32(p); }
inline Float4 make4(float x, float y, float z, float w) {
    const float lanes[4] = {x, y, z, w};
    return vld1q_f32(lanes);
}
inline Float4 add4(Float4 a, Float4 b) { return vaddq_f32(a, b); }
inline Float4 sub4(Float4 a, Float4 b) { return vsubq_f32(a, b); }
inline Float4 mul4(Float4 a, Float4 b) { return vmulq_f32(a, b); }
inline void store4(float * p, Float4 v) { vst1q_f32(p, v); }
inline void storeLow(float * p, Float4 v) { vst1_f32(p, vget_low_f32(v)); }
inline void storeHigh(float * p, Float4 v) { vst1_f32(p, vget_high_f32(v)); }
inline void store3(float * p, Float4 v) {
    vst1_f32(p, vget_low_f32(v));
    vst1q_lane_f32(p + 2, v, 2);
}
#endif

// The float pointer `bytes` further on (the assembly's strides are in bytes).
inline const float * advance(const float * p, int bytes) { return (const float *)((const char *)p + bytes); }
inline float * advance(float * p, int bytes) { return (float *)((char *)p + bytes); }

// ---- outline vertex builders ----

// One outline segment, 12 floats: (point - offset)[0..3], middle[0..1], (point + offset)[0..3], middle[2..3].
// The point (16 bytes, aligned in the original) is read whole before the first store.
inline void writeSegment(float * dest, const float * point, Float4 offset, Float4 middle) {
    const Float4 centre = load4(point);
    const Float4 lower = sub4(centre, offset);
    const Float4 upper = add4(centre, offset);
    storeLow(dest, lower);
    storeHigh(dest + 2, lower);
    storeLow(dest + 4, middle);
    storeLow(dest + 6, upper);
    storeHigh(dest + 8, upper);
    storeHigh(dest + 10, middle);
}

// The half width as an offset along x (MOVSS/MULSS leave lanes 1-3 zero) or, after SHUFPS 0xE1, along y. The other
// lanes are still added and subtracted: x + 0.0 turns -0.0 into +0.0.
inline Float4 offsetAlongX(float halfWidth) { return make4(halfWidth, 0.0f, 0.0f, 0.0f); }
inline Float4 offsetAlongY(float halfWidth) { return make4(0.0f, halfWidth, 0.0f, 0.0f); }

// AppendVector's "advance" kind: the segment takes table[0..3] as its middle, and then table[0..3] advances by
// table[4..7], which is read after the segment is stored.
inline void writeSegmentAndAdvance(float * dest, const float * source, Float4 offset, float * table) {
    const Float4 middle = load4(table);
    writeSegment(dest, source, offset, middle);
    store4(table, add4(middle, load4(table + 4)));
}

// `count` segments from the points `stride` bytes apart; the middle vector alternates between table[0..3] and
// table[4..7], both read before the first store.
inline void writeSegmentRun(float * dest, const float * source, UINT count, int stride, const float * table,
    Float4 offset) {
    const Float4 even = load4(table);
    const Float4 odd = load4(table + 4);
    do {
        writeSegment(dest, source, offset, even);
        source = advance(source, stride);
        dest += 12;
        if (--count == 0) break;
        writeSegment(dest, source, offset, odd);
        source = advance(source, stride);
        dest += 12;
    } while (--count != 0);
}

// The same with a middle vector that starts at table[0..3] and advances by table[4..7] after every segment. The table
// itself is not written back.
inline void writeAdvancingRun(float * dest, const float * source, UINT count, int stride, const float * table,
    Float4 offset) {
    Float4 middle = load4(table);
    const Float4 step = load4(table + 4);
    do {
        writeSegment(dest, source, offset, middle);
        middle = add4(middle, step);
        source = advance(source, stride);
        dest += 12;
    } while (--count != 0);
}

// For each pair of neighbouring points, two segments widened across the line's main direction: along y when
// |dx| > |dy| (COMISS, JA: not taken for equal or unordered), along x otherwise. The middle vectors are table[0..3]
// and table[4..7]; with Advance it is table[0..3], advanced by table[4..7] after every segment. `count` points make
// count - 1 pairs, so count must be at least 2.
template <bool Advance>
inline void writeEdgeRun(float * dest, const float * source, UINT count, int stride, const float * table,
    float halfWidth) {
    const Float4 alongX = offsetAlongX(halfWidth);
    const Float4 alongY = offsetAlongY(halfWidth);
    Float4 first = load4(table);
    const Float4 second = load4(table + 4);
    count--;
    do {
        const float * next = advance(source, stride);
        const float width = std::fabs(next[0] - source[0]);
        const float height = std::fabs(next[1] - source[1]);
        const Float4 offset = width > height ? alongY : alongX;
        writeSegment(dest, source, offset, first);
        if (Advance) first = add4(first, second);
        writeSegment(dest + 12, next, offset, Advance ? first : second);
        if (Advance) first = add4(first, second);
        source = next;
        dest += 24;
    } while (--count != 0);
}

// ---- bone matrices ----

// Matrix number `bone` of a table of 0x40 byte (16 float, aligned) matrices.
inline const float * boneMatrix(const float * matrices, DWORD bone) { return matrices + bone * 16; }

// The position at `position` through a matrix: (x * row0 + row3) + (y * row1 + z * row2).
inline Float4 transformPosition(const float * matrix, const float * position) {
    const Float4 x = mul4(splat(position), load4(matrix));
    const Float4 y = mul4(splat(position + 1), load4(matrix + 4));
    const Float4 z = mul4(splat(position + 2), load4(matrix + 8));
    return add4(add4(x, load4(matrix + 12)), add4(y, z));
}

// The direction at `direction` through a matrix, without translation: (x * row0 + y * row1) + z * row2.
inline Float4 transformDirection(const float * matrix, const float * direction) {
    const Float4 x = mul4(splat(direction), load4(matrix));
    const Float4 y = mul4(splat(direction + 1), load4(matrix + 4));
    const Float4 z = mul4(splat(direction + 2), load4(matrix + 8));
    return add4(add4(x, y), z);
}

// second + (first - second) * weight
inline Float4 blend(Float4 first, Float4 second, Float4 weight) {
    return add4(second, mul4(sub4(first, second), weight));
}

}  // namespace mesh_lists

// 0x00158DF0 (this unit's copy of CDrawBuffer's CopyRows, into which the linker folds it; hence weak here, so that
// it does not clash with that unit's definition). Copies `rows` rows of 16 bytes, `stride` bytes apart, both 16 byte
// aligned: an odd row first, then pairs, reading both rows of a pair before storing either. rows must be at least 2
// (with 0 or 1 the pair loop's "sub ecx, 2; jne" never reaches zero).
__attribute__((weak)) void CopyRows(void * dest, const void * source, UINT rows, int stride) {
    using namespace mesh_lists;
    float * to = (float *)dest;
    const float * from = (const float *)source;
    if (rows & 1) {
        store4(to, load4(from));
        from = advance(from, stride);
        to += 4;
        rows--;
    }
    do {
        const Float4 first = load4(from);
        const Float4 second = load4(advance(from, stride));
        store4(to, first);
        store4(to + 4, second);
        from = advance(from, stride * 2);
        to += 8;
        rows -= 2;
    } while (rows != 0);
}

// 0x0015B770. One segment; its middle vector is table[0..3] or table[4..7] by the low bit of `selector`, and its
// half width (scale * 0.5) lies along x.
void WriteOutlineSegment(float * dest, const float * source, UINT selector, const float * table, float scale) {
    using namespace mesh_lists;
    const Float4 middle = load4(table + (selector & 1) * 4);
    writeSegment(dest, source, offsetAlongX(scale * g_halfWriteOutlineSegment), middle);
}

// 0x0015B7C0. The same with the half width along y.
void WriteOutlineSegmentSwapped(float * dest, const float * source, UINT selector, const float * table, float scale) {
    using namespace mesh_lists;
    const Float4 middle = load4(table + (selector & 1) * 4);
    writeSegment(dest, source, offsetAlongY(scale * g_halfWriteOutlineSegmentSwapped), middle);
}

// 0x0015B810. One segment with table[0..3], which is then advanced in place (the table is written although the
// declaration says const). `selector` is not read.
void WriteOutlineSegmentAdvance(float * dest, const float * source, UINT selector, const float * table, float scale) {
    using namespace mesh_lists;
    writeSegmentAndAdvance(dest, source, offsetAlongX(scale * g_halfWriteOutlineSegmentAdvance), (float *)table);
}

// 0x0015B860. The same with the half width along y.
void WriteOutlineSegmentAdvanceSwapped(float * dest, const float * source, UINT selector, const float * table,
    float scale) {
    using namespace mesh_lists;
    writeSegmentAndAdvance(dest, source, offsetAlongY(scale * g_halfWriteOutlineSegmentAdvanceSwapped),
        (float *)table);
}

// 0x0015B9E0. `count` (at least 1) segments, middles alternating table[0..3] and table[4..7], half width along x.
void WriteOutlineSegments(float * dest, const float * source, UINT count, int stride, const float * table,
    float scale) {
    using namespace mesh_lists;
    writeSegmentRun(dest, source, count, stride, table, offsetAlongX(scale * g_halfWriteOutlineSegments));
}

// 0x0015BA70. The same with the half width along y.
void WriteOutlineSegmentsSwapped(float * dest, const float * source, UINT count, int stride, const float * table,
    float scale) {
    using namespace mesh_lists;
    writeSegmentRun(dest, source, count, stride, table, offsetAlongY(scale * g_halfWriteOutlineSegmentsSwapped));
}

// 0x0015BB00. `count` (at least 1) segments with an advancing middle vector, half width along x.
void WriteOutlineSegmentsAdvance(float * dest, const float * source, UINT count, int stride, const float * table,
    float scale) {
    using namespace mesh_lists;
    writeAdvancingRun(dest, source, count, stride, table, offsetAlongX(scale * g_halfWriteOutlineSegmentsAdvance));
}

// 0x0015BB90. The same with the half width along y.
void WriteOutlineSegmentsAdvanceSwapped(float * dest, const float * source, UINT count, int stride,
    const float * table, float scale) {
    using namespace mesh_lists;
    writeAdvancingRun(dest, source, count, stride, table,
        offsetAlongY(scale * g_halfWriteOutlineSegmentsAdvanceSwapped));
}

// 0x0015BE30. Two segments for each pair of neighbouring points (count at least 2), see writeEdgeRun.
void WriteOutlineEdges(float * dest, const float * source, UINT count, int stride, const float * table,
    float scale) {
    mesh_lists::writeEdgeRun<false>(dest, source, count, stride, table, scale * g_halfWriteOutlineEdges);
}

// 0x0015BF30. The same with an advancing middle vector.
void WriteOutlineEdgesAdvance(float * dest, const float * source, UINT count, int stride, const float * table,
    float scale) {
    mesh_lists::writeEdgeRun<true>(dest, source, count, stride, table, scale * g_halfWriteOutlineEdgesAdvance);
}

// 0x0015C280. The four vertices (6 words: x, y, z, colour, two words copied) of block desc->block (0x60 bytes) of
// `memory`. The centre is desc->xyz through the current matrix, (z * row2 + y * row1) + (x * row0 + row3). Each block
// position is scaled by (scaleX, scaleY), rotated if desc->angle is not zero, and moved by the centre. The two copied
// words are read after the position and colour of their vertex are stored; with a rotation the scales are read again
// for every vertex.
void __fastcall BuildQuadVertices(DWORD * dest, const QuadDesc * desc, const BYTE * memory) {
    using namespace mesh_lists;
    const float * matrix = *(const float * const *)g_currentMatrixSlot;
    const Float4 x = mul4(splat(&desc->x), load4(matrix));
    const Float4 y = mul4(splat(&desc->y), load4(matrix + 4));
    const Float4 z = mul4(splat(&desc->z), load4(matrix + 8));
    float centre[4];
    store4(centre, add4(add4(z, y), add4(x, load4(matrix + 12))));

    const float * block = (const float *)(memory + desc->block * 0x60u);
    const DWORD angle = desc->angle;
    const DWORD color = desc->color;
    if (angle == 0) {
        const float scaleX = desc->scaleX;
        const float scaleY = desc->scaleY;
        for (int vertex = 0; vertex < 4; vertex++, block += 6, dest += 6) {
            const float px = block[0] * scaleX + centre[0];
            const float py = block[1] * scaleY + centre[1];
            const float pz = block[2] + centre[2];
            ((float *)dest)[0] = px;
            ((float *)dest)[1] = py;
            ((float *)dest)[2] = pz;
            dest[3] = color;
            const DWORD word0 = ((const DWORD *)block)[3];
            const DWORD word1 = ((const DWORD *)block)[4];
            dest[4] = word0;
            dest[5] = word1;
        }
    } else {
        // the byte offset of a (sine, cosine) pair of 4 byte floats
        const float * pair = (const float *)((const char *)g_sinCosTable + (((int)angle >> 1) & 0x7FF8));
        for (int vertex = 0; vertex < 4; vertex++, block += 6, dest += 6) {
            const float sx = block[0] * desc->scaleX;
            const float sy = block[1] * desc->scaleY;
            const float px = (sx * pair[1] - sy * pair[0]) + centre[0];
            const float py = (sy * pair[1] + sx * pair[0]) + centre[1];
            const float pz = block[2] + centre[2];
            ((float *)dest)[0] = px;
            ((float *)dest)[1] = py;
            ((float *)dest)[2] = pz;
            dest[3] = color;
            const DWORD word0 = ((const DWORD *)block)[3];
            const DWORD word1 = ((const DWORD *)block)[4];
            dest[4] = word0;
            dest[5] = word1;
        }
    }
}

// 0x0015CBF0. Source vertex: position, weight at +0xC, bone indices at +0x10 (bits 0-7 and 8-15), direction at +0x14.
// Destination vertex: position, direction; its stride is 8 bytes less. Position and direction are each
// second + (first - second) * weight of the two bones' results. All of a vertex is read before it is stored.
void SkinVertices(float * dest, const float * source, const float * matrices, UINT count, int stride) {
    using namespace mesh_lists;
    do {
        const DWORD bones = *(const DWORD *)(source + 4);
        const float * first = boneMatrix(matrices, bones & 0xFF);
        const float * second = boneMatrix(matrices, (bones >> 8) & 0xFF);
        const Float4 firstPosition = transformPosition(first, source);
        const Float4 firstDirection = transformDirection(first, source + 5);
        const Float4 secondPosition = transformPosition(second, source);
        const Float4 secondDirection = transformDirection(second, source + 5);
        const Float4 weight = splat(source + 3);
        store3(dest, blend(firstPosition, secondPosition, weight));
        store3(dest + 3, blend(firstDirection, secondDirection, weight));
        dest = advance(dest, stride - 8);
        source = advance(source, stride);
    } while (--count != 0);
}

// 0x0015CD40. SkinVertices for vertices without a direction.
void SkinPositions(float * dest, const float * source, const float * matrices, UINT count, int stride) {
    using namespace mesh_lists;
    do {
        const DWORD bones = *(const DWORD *)(source + 4);
        const float * first = boneMatrix(matrices, bones & 0xFF);
        const float * second = boneMatrix(matrices, (bones >> 8) & 0xFF);
        const Float4 firstPosition = transformPosition(first, source);
        const Float4 secondPosition = transformPosition(second, source);
        const Float4 weight = splat(source + 3);
        store3(dest, blend(firstPosition, secondPosition, weight));
        dest = advance(dest, stride - 8);
        source = advance(source, stride);
    } while (--count != 0);
}

// 0x0015CEC0. Source vertex: position, bone index in the low byte of the word at +0xC, direction at +0x10.
// Destination vertex: position, direction; its stride is 4 bytes less.
void TransformVerticesByBone(float * dest, const float * source, const float * matrices, UINT count, int stride) {
    using namespace mesh_lists;
    do {
        const float * matrix = boneMatrix(matrices, *(const DWORD *)(source + 3) & 0xFF);
        const Float4 position = transformPosition(matrix, source);
        const Float4 direction = transformDirection(matrix, source + 4);
        store3(dest, position);
        store3(dest + 3, direction);
        dest = advance(dest, stride - 4);
        source = advance(source, stride);
    } while (--count != 0);
}

// 0x0015CF80. TransformVerticesByBone for vertices without a direction.
void TransformPositionsByBone(float * dest, const float * source, const float * matrices, UINT count, int stride) {
    using namespace mesh_lists;
    do {
        const float * matrix = boneMatrix(matrices, *(const DWORD *)(source + 3) & 0xFF);
        store3(dest, transformPosition(matrix, source));
        dest = advance(dest, stride - 4);
        source = advance(source, stride);
    } while (--count != 0);
}

// 0x0015D0A0. dest = (to - from) * t + from for the position of each vertex.
void InterpolatePositions(float * dest, const float * from, const float * to, UINT count, int stride, float t) {
    using namespace mesh_lists;
    const Float4 weight = splat(&t);
    do {
        const Float4 start = load3(from);
        const Float4 end = load3(to);
        store3(dest, add4(mul4(sub4(end, start), weight), start));
        from = advance(from, stride);
        to = advance(to, stride);
        dest = advance(dest, stride);
    } while (--count != 0);
}

// 0x0015D100. InterpolatePositions, and the direction at `directionOffset` bytes interpolated the same way and then
// normalised: times the RSQRTSS estimate of (x*x + y*y) + z*z. The position is stored before the direction.
void InterpolateVertices(float * dest, const float * from, const float * to, UINT count, int stride, float t,
    int directionOffset) {
    using namespace mesh_lists;
    const Float4 weight = splat(&t);
    do {
        const Float4 start = load3(from);
        const Float4 end = load3(to);
        const Float4 startDirection = load3(advance(from, directionOffset));
        const Float4 endDirection = load3(advance(to, directionOffset));
        __builtin_prefetch(dest, 0, 0);   // PREFETCHNTA [edi]
        const Float4 position = add4(start, mul4(sub4(end, start), weight));
        float direction[4];
        store4(direction, add4(mul4(sub4(endDirection, startDirection), weight), startDirection));
        const float x = direction[0];
        const float y = direction[1];
        const float z = direction[2];
        const float scale = engine::reciprocal_sqrt_estimate(x * x + y * y + z * z);
        const float nx = x * scale;
        const float ny = y * scale;
        const float nz = z * scale;
        store3(dest, position);
        float * normal = advance(dest, directionOffset);
        normal[0] = nx;
        normal[1] = ny;
        normal[2] = nz;
        from = advance(from, stride);
        to = advance(to, stride);
        dest = advance(dest, stride);
    } while (--count != 0);
}

JET2_ENGINE_END
