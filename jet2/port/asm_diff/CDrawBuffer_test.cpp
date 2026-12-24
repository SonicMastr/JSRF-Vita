// MUSASHI/CDrawBuffer.cpp: the assembly against jet2/port/engine/CDrawBuffer.cpp.
#include "asm_diff.h"

#include "MUSASHI/MGameGL.hpp"

void CopyRows(void * dest, const void * source, UINT rows, int stride);

namespace engine_under_test {
void CopyRows(void * dest, const void * source, UINT rows, int stride);
}

using namespace asm_diff;

namespace {

const int kRowBytes = 16;
const int kMaxRows = 65;
const int kArenaBytes = 16384;
const int kMiddle = kArenaBytes / 2;

alignas(16) unsigned char original_arena[kArenaBytes];
alignas(16) unsigned char rewritten_arena[kArenaBytes];

void randomise() {
    for (int i = 0; i < kArenaBytes; i += 4) {
        const uint32_t bits = next_bits();
        memcpy(original_arena + i, &bits, 4);
    }
    memcpy(rewritten_arena, original_arena, kArenaBytes);
}

}  // namespace

int main() {
    for (int trial = 0; trial < 20000; trial++) {
        randomise();
        // rows from 2: with 0 or 1 the original never stops
        const UINT rows = 2 + next_bits() % (kMaxRows - 1);
        const int stride = ((int)(next_bits() % 9) - 4) * kRowBytes;   // -64 .. 64, 0 included
        const int source = kMiddle + ((int)(next_bits() % 9) - 4) * kRowBytes;
        // every other trial the destination overlaps the source (in place included)
        const int dest = (trial & 1) ? kMiddle + ((int)(next_bits() % 17) - 8) * kRowBytes : 0;

        CopyRows(original_arena + dest, original_arena + source, rows, stride);
        engine_under_test::CopyRows(rewritten_arena + dest, rewritten_arena + source, rows, stride);
        expect_same("CopyRows", original_arena, rewritten_arena, kArenaBytes, trial);
    }

    // counts the original cannot take: 0 writes nothing, 1 writes one row
    randomise();
    engine_under_test::CopyRows(rewritten_arena, rewritten_arena + kMiddle, 0, kRowBytes);
    expect_same("CopyRows of 0 rows", original_arena, rewritten_arena, kArenaBytes, 0);
    memcpy(original_arena, original_arena + kMiddle, kRowBytes);
    engine_under_test::CopyRows(rewritten_arena, rewritten_arena + kMiddle, 1, kRowBytes);
    expect_same("CopyRows of 1 row", original_arena, rewritten_arena, kArenaBytes, 0);
    return finish("CDrawBuffer");
}
