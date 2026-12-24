// MUSASHI/CDrawBuffer.cpp's assembly function (0x00158DF0) in C++: the copy of 16-byte rows into a vertex buffer.
// The linker folds MeshLists.cpp's identical static copy into it.
#include "engine.h"

#include "MUSASHI/MGameGL.hpp"

JET2_ENGINE_BEGIN

// One 16-byte row (MOVAPS). Loads and stores are apart so that two rows can be read before either is written.
#if defined(__i386__) || defined(__x86_64__)
typedef __m128 VectorRow;
static inline VectorRow LoadRow(const unsigned char * from) { return _mm_loadu_ps((const float *)from); }
static inline void StoreRow(unsigned char * to, VectorRow row) { _mm_storeu_ps((float *)to, row); }
#else
typedef uint8x16_t VectorRow;
static inline VectorRow LoadRow(const unsigned char * from) { return vld1q_u8(from); }
static inline void StoreRow(unsigned char * to, VectorRow row) { vst1q_u8(to, row); }
#endif

// 0x00158DF0. Gathers 16 bytes from every `stride` bytes of `source`, `rows` times, and packs them at `dest`.
// An odd count copies one row first; the rest go in pairs, both rows of a pair read before the first is written
// (this matters when the ranges overlap). With rows 0 or 1 the assembly's pair loop starts at count 0 and runs off
// the end of memory, so no caller passes those; here they copy that many rows and stop.
void CopyRows(void * dest, const void * source, UINT rows, int stride) {
    unsigned char * out = (unsigned char *)dest;
    const unsigned char * in = (const unsigned char *)source;
    if (rows & 1) {
        StoreRow(out, LoadRow(in));
        in += stride;
        out += 16;
        rows--;
    }
    for (; rows != 0; rows -= 2) {
        const VectorRow first = LoadRow(in);
        const VectorRow second = LoadRow(in + stride);
        StoreRow(out, first);
        StoreRow(out + 16, second);
        in += 2 * stride;
        out += 32;
    }
}

JET2_ENGINE_END
