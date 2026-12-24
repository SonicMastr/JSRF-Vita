// The NEON branch of calls/bone_transpose.h, over the lane-by-lane model of neon_shim (run.sh compiles it with
// __ARM_NEON): every register of a palette, and of a palette cut inside a bone, is the matching column of its bone.
#include <stdint.h>
#include <string.h>

#include <random>
#include <vector>

#include "../../calls/bone_transpose.h"
#include "doctest.h"

#ifndef __ARM_NEON
#error "this test is of the NEON branch"
#endif

TEST_CASE("bone transpose: register r of a bone is column r of its matrix, bit for bit") {
    std::mt19937 random(31);
    for (uint32_t registers = 0; registers <= 192; registers++) {
        CAPTURE(registers);
        std::vector<float> matrices(48 * 16);
        for (float & value : matrices) {
            const uint32_t bits = random();
            memcpy(&value, &bits, 4);
        }
        std::vector<uint32_t> out(192 * 4 + 4, 0xDEADBEEFu), expected = out;
        for (uint32_t r = 0; r < registers; r++)
            for (uint32_t column = 0; column < 4; column++)
                memcpy(&expected[r * 4 + column], &matrices[(r / 4) * 16 + column * 4 + r % 4], 4);
        jet2::calls::transpose_bones(reinterpret_cast<float *>(out.data()), matrices.data(), registers);
        CHECK(out == expected);
    }
}
