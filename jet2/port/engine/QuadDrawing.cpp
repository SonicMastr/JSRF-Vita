// MUSASHI/QuadDrawing.cpp's assembly functions (0x0015A170-0x0015A810) in C++: the SSE builders of the quad list's
// vertices and the glyph colour copy. Each comment gives the assembly's order of reads and writes, which the C++ keeps,
// because an output buffer may overlap an input.
//
// A built vertex is 8 floats: the first two of the source vertex (6 floats), the texture coordinates u and v, then the
// source vertex's other four. A "quad" is four vertices (0x80 bytes). The output must be 16 byte aligned, as the
// original's MOVAPS needs.
#include "engine.h"

#include "MUSASHI/CDrawBuffer.hpp"

JET2_ENGINE_BEGIN

namespace {

const int kSourceVertexFloats = 6;
const int kVertexFloats = 8;
const int kQuadFloats = 4 * kVertexFloats;

// MOVUPS (or MOVAPS) of one register: reads all 16 bytes, then writes them. Neither address needs any alignment.
inline void copy_16_bytes(void * dest, const void * source) {
#if defined(__i386__) || defined(__x86_64__)
    _mm_storeu_ps((float *)dest, _mm_loadu_ps((const float *)source));
#else
    vst1q_u8((uint8_t *)dest, vld1q_u8((const uint8_t *)source));
#endif
}

// One built vertex, held in registers between the reads and the writes.
struct Vertex {
    float values[kVertexFloats];
};

inline Vertex load_vertex(const float * source, float u, float v) {
    const Vertex vertex = {{source[0], source[1], u, v, source[2], source[3], source[4], source[5]}};
    return vertex;
}

inline void store_vertex(float * dest, const Vertex & vertex) {
    copy_16_bytes(dest, &vertex.values[0]);
    copy_16_bytes(dest + 4, &vertex.values[4]);
}

// Vertex `index` of a quad at `dest`, read from vertex `index` of `source`: its 6 floats are read, then 8 are written.
inline Vertex copy_vertex(float * dest, const float * source, int index, float u, float v) {
    const Vertex vertex = load_vertex(source + index * kSourceVertexFloats, u, v);
    store_vertex(dest + index * kVertexFloats, vertex);
    return vertex;
}

// Four vertices from four source vertices (24 floats).
inline void build_quad(float * dest, const float * source, float u, float v) {
    for (int i = 0; i < 4; i++) {
        copy_vertex(dest, source, i, u, v);
    }
}

// Three vertices from three source vertices (18 floats).
inline Vertex build_triangle(float * dest, const float * source, float u, float v) {
    copy_vertex(dest, source, 0, u, v);
    copy_vertex(dest, source, 1, u, v);
    return copy_vertex(dest, source, 2, u, v);
}

// A triangle whose third vertex is stored again as the fourth (from registers, not re-read).
inline void build_triangle_quad(float * dest, const float * source, float u, float v) {
    const Vertex third = build_triangle(dest, source, u, v);
    store_vertex(dest + 3 * kVertexFloats, third);
}

// A quad from its two opposite corners a and c (12 floats). The order is: read a, write vertex 0, read c, write
// vertex 3 (= c), then write vertices 1 and 2, which mix the corners:
//   vertex 1: c0 a1 u v a2 a3 c4 c3
//   vertex 2: a0 c1 u v c2 c3 a4 c5
inline void build_corner_quad(float * dest, const float * source, float u, float v) {
    const Vertex a = load_vertex(source, u, v);
    store_vertex(dest, a);
    const Vertex c = load_vertex(source + kSourceVertexFloats, u, v);
    store_vertex(dest + 3 * kVertexFloats, c);

    // Indices into a built vertex: 0,1 are source floats 0,1 and 4..7 are source floats 2..5.
    const float * av = a.values;
    const float * cv = c.values;
    const Vertex second = {{cv[0], av[1], u, v, av[4], av[5], cv[6], cv[5]}};
    const Vertex third = {{av[0], cv[1], u, v, cv[4], cv[5], av[6], cv[7]}};
    store_vertex(dest + kVertexFloats, second);
    store_vertex(dest + 2 * kVertexFloats, third);
}

// The ADDPS between two quads adds (du, 0) to (u, v). Adding the 0 is not a no-op: it turns a v of -0 into +0.
inline void advance_uv(float & u, float & v, float du) {
    u = u + du;
    v = v + 0.0f;
}

}  // namespace

// 0x0015A170. 24 rows of three 16 byte vectors, the vectors picked from `table` by the byte indices (three per row);
// rows are `stride` bytes apart. Each index is read, its vector loaded and stored before the next index is read.
// `dest` is a pixel address in a 16 bit surface, so it need not be 16 (or even 4) byte aligned.
void __fastcall CopyGlyphColours(float * dest, const BYTE * indices, const float * table, int stride) {
    BYTE * row = (BYTE *)dest;
    const BYTE * vectors = (const BYTE *)table;
    for (int y = 0; y < 24; y++) {
        copy_16_bytes(row, vectors + indices[0] * 16);
        copy_16_bytes(row + 16, vectors + indices[1] * 16);
        copy_16_bytes(row + 32, vectors + indices[2] * 16);
        indices += 3;
        row += stride;
    }
}

// The three loops below are DEC/JNE loops: they run `count` times, and a count of 0 would run 2^32 times (and fault),
// as in the original. Each quad reads and writes in the order of the single-quad function; u advances by du per quad.

// 0x0015A3A0. `count` quads of four vertices (24 source floats each).
void __fastcall BuildQuads(float * dest, const float * source, float u, float v, int count, float du) {
    unsigned int remaining = (unsigned int)count;
    do {
        build_quad(dest, source, u, v);
        advance_uv(u, v, du);
        source += 4 * kSourceVertexFloats;
        dest += kQuadFloats;
    } while (--remaining != 0);
}

// 0x0015A430. `count` quads given by two corners (12 source floats each).
void __fastcall BuildCornerQuads(float * dest, const float * source, float u, float v, int count, float du) {
    unsigned int remaining = (unsigned int)count;
    do {
        build_corner_quad(dest, source, u, v);
        advance_uv(u, v, du);
        source += 2 * kSourceVertexFloats;
        dest += kQuadFloats;
    } while (--remaining != 0);
}

// 0x0015A4D0. `count` quads given by three vertices (18 source floats each); the fourth repeats the third.
void __fastcall BuildTriangleQuads(float * dest, const float * source, float u, float v, int count, float du) {
    unsigned int remaining = (unsigned int)count;
    do {
        build_triangle_quad(dest, source, u, v);
        advance_uv(u, v, du);
        source += 3 * kSourceVertexFloats;
        dest += kQuadFloats;
    } while (--remaining != 0);
}

// 0x0015A6A0. One quad of BuildQuads.
void __fastcall BuildQuad(float * dest, const float * source, float u, float v) {
    build_quad(dest, source, u, v);
}

// 0x0015A720. One quad of BuildCornerQuads.
void __fastcall BuildCornerQuad(float * dest, const float * source, float u, float v) {
    build_corner_quad(dest, source, u, v);
}

// 0x0015A7B0. The first three vertices of BuildQuad (only 0x60 bytes are written).
void __fastcall BuildTriangle(float * dest, const float * source, float u, float v) {
    build_triangle(dest, source, u, v);
}

// 0x0015A810. One quad of BuildTriangleQuads.
void __fastcall BuildTriangleQuad(float * dest, const float * source, float u, float v) {
    build_triangle_quad(dest, source, u, v);
}

JET2_ENGINE_END
