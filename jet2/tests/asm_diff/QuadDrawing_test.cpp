// MUSASHI/QuadDrawing.cpp: the assembly against jet2/vita/engine/QuadDrawing.cpp. Every trial starts two identical
// buffers, runs the original on one and the C++ on the other, and compares the whole buffer, guard bytes included.
// Counts of 0 are not run: the original's DEC/JNE loop would run 2^32 times and fault.
#include "asm_diff.h"

#include "MUSASHI/CDrawBuffer.hpp"

namespace engine_under_test {
void __fastcall CopyGlyphColours(float * dest, const BYTE * indices, const float * table, int stride);
void __fastcall BuildQuads(float * dest, const float * source, float u, float v, int count, float du);
void __fastcall BuildCornerQuads(float * dest, const float * source, float u, float v, int count, float du);
void __fastcall BuildTriangleQuads(float * dest, const float * source, float u, float v, int count, float du);
void __fastcall BuildQuad(float * dest, const float * source, float u, float v);
void __fastcall BuildCornerQuad(float * dest, const float * source, float u, float v);
void __fastcall BuildTriangle(float * dest, const float * source, float u, float v);
void __fastcall BuildTriangleQuad(float * dest, const float * source, float u, float v);
}

using namespace asm_diff;

// The unit's C++ functions (not under test, never called here) use globals and functions of other units. The test
// must define them all, or the dynamic loader refuses the program. They are defined by their linker names: the
// variables as zeroed words, the functions as a trap.
__asm__(".pushsection .data\n"
        ".irp name, g_currentMatrixSlot, g_drawGraphics, g_registry, g_registryCapacity, g_setupDrawFactory, "
        "g_sinCosTable\n"
        ".globl \\name\n"
        "\\name: .long 0\n"
        ".endr\n"
        ".popsection\n"
        ".pushsection .text\n"
        ".irp name, GlobalAlloc, LocalFree, _Z15InitShadowLightP12CDrawFactory, _Z15ReleaseRegistryPv, "
        "_Z19InitDrawPart2_MAYBEP12CDrawFactory, _Z19InitDrawPart4_MAYBEP12CDrawFactory, "
        "_Z19InitDrawPart5_MAYBEP12CDrawFactory, _Z19InitDrawPart6_MAYBEP12CDrawFactory, "
        "_Z19InitDrawPart7_MAYBEP12CDrawFactory, _Z19InitDrawPart8_MAYBEP12CDrawFactory, "
        "_Z19MMath_ImportLibraryP12SMMathExport, _Z19ReleaseShadowShaderP12CDrawFactory, "
        "_Z21MMatrix_ImportLibraryP14SMMatrixExport, _Z22ReleaseDrawPart2_MAYBEP12CDrawFactory, "
        "_Z22ReleaseDrawPart4_MAYBEP12CDrawFactory, _Z22ReleaseDrawPart5_MAYBEP12CDrawFactory, "
        "_Z22ReleaseDrawPart6_MAYBEP12CDrawFactory, _Z22ReleaseDrawPart7_MAYBEP12CDrawFactory, "
        "_Z22ReleaseDrawPart8_MAYBEP12CDrawFactory\n"
        ".globl \\name\n"
        "\\name: ud2\n"
        ".endr\n"
        ".popsection\n");

namespace {

typedef void (__fastcall * LoopBuilder)(float *, const float *, float, float, int, float);
typedef void (__fastcall * SingleBuilder)(float *, const float *, float, float);

const int kMaxCount = 32;
const int kGuardFloats = 16;
const int kBufferFloats = kGuardFloats + kMaxCount * 32 + kGuardFloats;   // room for the largest output

alignas(16) float g_original[kBufferFloats];
alignas(16) float g_rewritten[kBufferFloats];
float g_source[kMaxCount * 24];

// Mostly ordinary floats, sometimes any bit pattern or one of the values where adding can change bits.
float next_input() {
    const uint32_t kSpecials[] = {0x00000000u, 0x80000000u, 0x7F800000u, 0xFF800000u,
                                  0x7FC01234u, 0x7F801234u, 0x00000001u, 0x3F800000u};
    const uint32_t choice = next_bits() % 8;
    if (choice > 1) return next_float();
    const uint32_t bits = choice == 0 ? next_bits() : kSpecials[next_bits() % 8];
    float value;
    memcpy(&value, &bits, 4);
    return value;
}

int next_count(int trial) {
    const int kCounts[] = {1, 2, 3, 4, 5, 8, 17};
    if (trial % 2 == 0) return kCounts[(trial / 2) % 7];
    return 1 + (int)(next_bits() % kMaxCount);
}

// Both output buffers get the same random bytes, so that unwritten bytes and aliased inputs match.
void fill_buffers() {
    for (int i = 0; i < kBufferFloats; i++) g_original[i] = next_input();
    memcpy(g_rewritten, g_original, sizeof g_original);
}

// An aliased source starts anywhere (to the float) near the output, or exactly at it.
int next_alias_offset(int source_floats) {
    if (next_bits() % 4 == 0) return kGuardFloats;
    int limit = kBufferFloats - source_floats;
    if (limit > 3 * kGuardFloats) limit = 3 * kGuardFloats;
    return (int)(next_bits() % (limit + 1));
}

void test_loop(const char * name, LoopBuilder original, LoopBuilder rewritten, int source_floats_per_quad) {
    for (int trial = 0; trial < 20000; trial++) {
        const int count = next_count(trial);
        const bool aliased = trial % 3 == 0;
        for (int i = 0; i < kMaxCount * 24; i++) g_source[i] = next_input();
        fill_buffers();
        const float u = next_input(), v = next_input(), du = next_input();
        const float * source_a = g_source;
        const float * source_b = g_source;
        if (aliased) {
            const int offset = next_alias_offset(count * source_floats_per_quad);
            source_a = g_original + offset;
            source_b = g_rewritten + offset;
        }
        original(g_original + kGuardFloats, source_a, u, v, count, du);
        rewritten(g_rewritten + kGuardFloats, source_b, u, v, count, du);
        expect_same(name, g_original, g_rewritten, sizeof g_original, trial);
    }
}

void test_single(const char * name, SingleBuilder original, SingleBuilder rewritten, int source_floats) {
    for (int trial = 0; trial < 20000; trial++) {
        for (int i = 0; i < source_floats; i++) g_source[i] = next_input();
        fill_buffers();
        const float u = next_input(), v = next_input();
        const float * source_a = g_source;
        const float * source_b = g_source;
        if (trial % 3 == 0) {
            const int offset = next_alias_offset(source_floats);
            source_a = g_original + offset;
            source_b = g_rewritten + offset;
        }
        original(g_original + kGuardFloats, source_a, u, v);
        rewritten(g_rewritten + kGuardFloats, source_b, u, v);
        expect_same(name, g_original, g_rewritten, sizeof g_original, trial);
    }
}

const int kPixelBytes = 80000;
const int kPixelStart = 40000;

alignas(16) BYTE g_pixels_original[kPixelBytes];
alignas(16) BYTE g_pixels_rewritten[kPixelBytes];
alignas(16) float g_table[256 * 4];

void test_glyph_colours() {
    const int kStrides[] = {48, 64, 1280, -1280, 0, 2, 16, 46};
    BYTE indices[24 * 3];
    for (int trial = 0; trial < 10000; trial++) {
        const int stride = trial % 2 == 0 ? kStrides[(trial / 2) % 8] : (int)(next_bits() % 2561) - 1280;
        for (int i = 0; i < 24 * 3; i++) indices[i] = (BYTE)next_bits();
        for (int i = 0; i < 256 * 4; i++) g_table[i] = next_input();
        for (int i = 0; i < kPixelBytes; i += 4) {
            const uint32_t bits = next_bits();
            memcpy(g_pixels_original + i, &bits, 4);
        }
        memcpy(g_pixels_rewritten, g_pixels_original, kPixelBytes);

        // The destination is a 16 bit pixel: any even address.
        const int dest = kPixelStart + 2 * (int)(next_bits() % 8);
        const BYTE * indices_a = indices;
        const BYTE * indices_b = indices;
        const float * table_a = g_table;
        const float * table_b = g_table;
        if (trial % 4 == 1) {   // the indices lie where the glyph is drawn
            const int offset = kPixelStart + (int)(next_bits() % 128);
            indices_a = g_pixels_original + offset;
            indices_b = g_pixels_rewritten + offset;
        }
        if (trial % 4 == 3) {   // the table (16 byte aligned) lies where the glyph is drawn
            const int offset = kPixelStart - 2048 + 16 * (int)(next_bits() % 16);
            table_a = (const float *)(g_pixels_original + offset);
            table_b = (const float *)(g_pixels_rewritten + offset);
        }
        CopyGlyphColours((float *)(g_pixels_original + dest), indices_a, table_a, stride);
        engine_under_test::CopyGlyphColours((float *)(g_pixels_rewritten + dest), indices_b, table_b, stride);
        expect_same("CopyGlyphColours", g_pixels_original, g_pixels_rewritten, kPixelBytes, trial);
    }
}

}  // namespace

int main() {
    test_glyph_colours();
    test_loop("BuildQuads", BuildQuads, engine_under_test::BuildQuads, 24);
    test_loop("BuildCornerQuads", BuildCornerQuads, engine_under_test::BuildCornerQuads, 12);
    test_loop("BuildTriangleQuads", BuildTriangleQuads, engine_under_test::BuildTriangleQuads, 18);
    test_single("BuildQuad", BuildQuad, engine_under_test::BuildQuad, 24);
    test_single("BuildCornerQuad", BuildCornerQuad, engine_under_test::BuildCornerQuad, 12);
    test_single("BuildTriangle", BuildTriangle, engine_under_test::BuildTriangle, 18);
    test_single("BuildTriangleQuad", BuildTriangleQuad, engine_under_test::BuildTriangleQuad, 18);
    return finish("QuadDrawing");
}
