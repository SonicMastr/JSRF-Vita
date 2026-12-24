// jet2/port/engine/GameLoops.cpp against the game's scalar code, on the PC (neon_shim), bit for bit.
#include "doctest.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

void jet2_transposed_copy(float * out, const float * in);
void jet2_points_bounds(float * out_min, float * out_max, const float * points, uint32_t count);

namespace {

// MUSASHI/MMath.cpp, 0x0014C850 and 0x0014C870 (the game's fmax and fmin, which PointsBounds calls)
float game_fmax(float x, float y) { return !(y >= x) ? x : y; }
float game_fmin(float x, float y) { return y >= x ? x : y; }

// CSysColiManager::PointsBounds as the game writes it.
void scalar_bounds(float * low, float * high, const float * points, uint32_t count) {
    memcpy(low, points, 12);
    memcpy(high, points, 12);
    for (uint32_t i = 1; i < count; i++)
        for (int axis = 0; axis < 3; axis++) {
            low[axis] = game_fmin(low[axis], points[3 * i + axis]);
            high[axis] = game_fmax(high[axis], points[3 * i + axis]);
        }
}

uint32_t next(uint32_t & seed) { return seed = seed * 1664525u + 1013904223u; }

// Values that tell the comparisons apart: ordinary ones, both zeros, infinities and NaNs of two payloads.
float value(uint32_t & seed) {
    const uint32_t special[] = { 0x00000000u, 0x80000000u, 0x7F800000u, 0xFF800000u, 0x7FC00000u, 0xFFC00001u };
    const uint32_t roll = next(seed) >> 24;
    float result = (float)((int)(next(seed) >> 20) - 2048) * 0.25f;
    if (roll < 40) memcpy(&result, &special[roll % 6], 4);
    return result;
}

}  // namespace

TEST_CASE("the NEON point bounds are the scalar loop's, bit for bit") {
    uint32_t seed = 1;
    for (int trial = 0; trial < 20000; trial++) {
        float points[3 * 9 + 1];
        const uint32_t count = 1 + next(seed) % 9;
        for (float & p : points) p = value(seed);
        float low[4] = {}, high[4] = {}, low_neon[4] = {}, high_neon[4] = {};
        scalar_bounds(low, high, points, count);
        jet2_points_bounds(low_neon, high_neon, points, count);
        REQUIRE(memcmp(low, low_neon, sizeof low) == 0);   // the fourth word is not written
        REQUIRE(memcmp(high, high_neon, sizeof high) == 0);
    }
}

namespace {

// TransformModel's loop as the game has it: TransformVertex (MatrixStack.cpp's transform_point, one lane at a time)
// for every point, then PointsBounds over the points written.
void scalar_pose(float * out, const float * source, uint32_t count, const float * m, float * low, float * high) {
    for (uint32_t i = 0; i < count; i++)
        for (int axis = 0; axis < 3; axis++) {
            const float x = source[3 * i], y = source[3 * i + 1], z = source[3 * i + 2];
            out[3 * i + axis] = (x * m[axis] + m[12 + axis]) + (y * m[4 + axis] + z * m[8 + axis]);
        }
    if (count > 0) scalar_bounds(low, high, out, count);
}

// NEON gives the default NaN (ARM's Advanced SIMD always does), a PC the payload of one of the operands.
void one_nan(float * values, size_t count) {
    for (size_t i = 0; i < count; i++)
        if (values[i] != values[i]) values[i] = NAN;
}

}  // namespace

void jet2_pose_vertices(float * out, const float * source, uint32_t count, const float * matrix, float * out_min,
                        float * out_max);

TEST_CASE("the NEON posing is the loop's of TransformVertex and PointsBounds, bit for bit") {
    uint32_t seed = 7;
    for (int trial = 0; trial < 20000; trial++) {
        float source[3 * 9 + 1], matrix[16];
        const uint32_t count = next(seed) % 10;
        for (float & p : source) p = value(seed);
        for (float & m : matrix) m = value(seed) * (next(seed) % 4 == 0 ? 0.1f : 1.0f);
        float out[3 * 9 + 1], out_neon[3 * 9 + 1], low[4], high[4], low_neon[4], high_neon[4];
        for (int i = 0; i < 3 * 9 + 1; i++) out[i] = out_neon[i] = 1234.5f;   // nothing past the last point is written
        for (int i = 0; i < 4; i++) low[i] = low_neon[i] = high[i] = high_neon[i] = -99.0f;   // nor a fourth bound
        scalar_pose(out, source, count, matrix, low, high);
        jet2_pose_vertices(out_neon, source, count, matrix, low_neon, high_neon);
        one_nan(out, 3 * 9 + 1);
        one_nan(out_neon, 3 * 9 + 1);
        one_nan(low, 4);
        one_nan(low_neon, 4);
        one_nan(high, 4);
        one_nan(high_neon, 4);
        REQUIRE(memcmp(out, out_neon, sizeof out) == 0);
        REQUIRE(memcmp(low, low_neon, sizeof low) == 0);
        REQUIRE(memcmp(high, high_neon, sizeof high) == 0);
    }
}

TEST_CASE("the NEON transposed copy transposes, also onto its source") {
    float in[16], out[16], expected[16];
    for (int i = 0; i < 16; i++) in[i] = (float)i + 0.5f;
    for (int row = 0; row < 4; row++)
        for (int column = 0; column < 4; column++) expected[row * 4 + column] = in[column * 4 + row];
    jet2_transposed_copy(out, in);
    CHECK(memcmp(out, expected, sizeof out) == 0);
    jet2_transposed_copy(in, in);
    CHECK(memcmp(in, expected, sizeof in) == 0);
}
