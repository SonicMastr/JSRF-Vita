// The box test of a mesh against the view volume (engine/view_box.h, M68) and its NEON form (view_box_neon.h, over the
// shim): hand-worked boxes inside, across and outside each plane, a turned and scaled matrix, NaN and infinity, and a
// million random boxes against the eight corners transformed in double precision.
#include <float.h>
#include <math.h>
#include <string.h>

#include <random>

#include "../../engine/view_box.h"
#include "../../engine/view_box_neon.h"
#include "doctest.h"

namespace {

// The game's volume has one row a side, {secant, slope}, in the order top, left, right, bottom: a right plane at x = z, a
// left one at x = -z, a top one at y = 0.75 z, a bottom one at y = -0.75 z.
const float kVolume[4][2] = {{1.25f, 0.75f}, {1.41f, -1.0f}, {1.41f, 1.0f}, {1.25f, -0.75f}};
const float kNear = 1.0f, kFar = 100.0f;

struct Matrix {
    float m[16];
};

Matrix identity() {
    Matrix out = {{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};
    return out;
}

engine::Box box(float x, float y, float z, float half_x, float half_y, float half_z) {
    engine::Box out = {{x, y, z, 1.0f}, {half_x, half_y, half_z, 0.0f}};
    return out;
}

// Both forms, which must agree; the answer of the scalar one.
bool outside(const engine::Box & b, const Matrix & matrix, const float (*volume)[2] = kVolume, float near_plane = kNear,
             float far_plane = kFar) {
    const bool scalar = engine::box_outside(b, matrix.m, volume, near_plane, far_plane);
    const bool neon = engine::box_outside_neon(b, matrix.m, volume, &near_plane, &far_plane);
    CHECK(scalar == neon);
    return scalar;
}

}  // namespace

TEST_CASE("view box: inside the volume and outside each of its six planes") {
    const Matrix one = identity();
    CHECK_FALSE(outside(box(0, 0, 10, 1, 1, 1), one));
    CHECK(outside(box(20, 0, 10, 1, 1, 1), one));    // right: x - z is 10 at the centre, 2 either way
    CHECK(outside(box(-20, 0, 10, 1, 1, 1), one));   // left
    CHECK(outside(box(0, 20, 10, 1, 1, 1), one));    // top
    CHECK(outside(box(0, -20, 10, 1, 1, 1), one));   // bottom
    CHECK(outside(box(0, 0, 0.2f, 0.1f, 0.1f, 0.1f), one));   // near: all z below 1
    CHECK(outside(box(0, 0, 200, 1, 1, 1), one));    // far
}

TEST_CASE("view box: a box across a plane is not outside") {
    const Matrix one = identity();
    CHECK_FALSE(outside(box(10, 0, 10, 1, 1, 1), one));
    CHECK_FALSE(outside(box(-10, 0, 10, 1, 1, 1), one));
    CHECK_FALSE(outside(box(0, 7.5f, 10, 1, 1, 1), one));
    CHECK_FALSE(outside(box(0, -7.5f, 10, 1, 1, 1), one));
    CHECK_FALSE(outside(box(0, 0, 1, 0.5f, 0.5f, 0.5f), one));
    CHECK_FALSE(outside(box(0, 0, 100, 1, 1, 2), one));
}

TEST_CASE("view box: a hair beyond a plane is not outside, a little more is") {
    const Matrix one = identity();
    // the nearest corner is at x - z = 0.0001
    CHECK_FALSE(outside(box(12.0001f, 0, 10, 1, 0, 1), one));
    CHECK(outside(box(12.2f, 0, 10, 1, 0, 1), one));
}

TEST_CASE("view box: behind the eye and around it, and a flat box") {
    const Matrix one = identity();
    CHECK(outside(box(0, 0, -10, 1, 1, 1), one));
    CHECK(outside(box(0, 0, -10, 30, 30, 1), one));
    CHECK_FALSE(outside(box(0, 0, 0, 50, 50, 50), one));
    CHECK_FALSE(outside(box(0, 0, 10, 0, 20, 0), one));
    CHECK(outside(box(30, 0, 10, 0, 1, 1), one));
}

TEST_CASE("view box: a turned and scaled matrix") {
    // a quarter turn about y, twice the size, 50 ahead: (x, y, z) goes to (2 z, 2 y, 50 - 2 x)
    const Matrix turned = {{0, 0, -2, 0, 0, 2, 0, 0, 2, 0, 0, 0, 0, 0, 50, 1}};
    CHECK_FALSE(outside(box(0, 0, 0, 20, 1, 1), turned));
    CHECK_FALSE(outside(box(0, 0, 30, 20, 1, 1), turned));   // x is 58 to 62, z 10 to 90: a corner is left of x = z
    CHECK(outside(box(0, 0, 40, 5, 1, 1), turned));          // x is 78 to 82, z 40 to 60
    CHECK(outside(box(30, 0, 0, 1, 1, 1), turned));          // z is -12 to -8
}

TEST_CASE("view box: a matrix that is not affine answers not outside") {
    Matrix matrix = identity();
    for (int lane : {3, 7, 11}) {
        matrix = identity();
        matrix.m[lane] = 0.001f;
        CHECK_FALSE(outside(box(20, 0, 10, 1, 1, 1), matrix));
    }
    matrix = identity();
    matrix.m[15] = 2.0f;
    CHECK_FALSE(outside(box(20, 0, 10, 1, 1, 1), matrix));
}

TEST_CASE("view box: NaN or infinity anywhere answers not outside") {
    const float poisons[] = {NAN, INFINITY, -INFINITY};
    for (const float poison : poisons) {
        for (int side = 0; side < 6; side++) {   // one box beyond each plane
            const engine::Box outsiders[6] = {box(20, 0, 10, 1, 1, 1),  box(-20, 0, 10, 1, 1, 1),
                                              box(0, 20, 10, 1, 1, 1),  box(0, -20, 10, 1, 1, 1),
                                              box(0, 0, 0.2f, 0.1f, 0.1f, 0.1f), box(0, 0, 200, 1, 1, 1)};
            const Matrix one = identity();
            REQUIRE(outside(outsiders[side], one));
            for (int lane = 0; lane < 3; lane++) {
                engine::Box bad = outsiders[side];
                bad.centre[lane] = poison;
                CHECK_FALSE(outside(bad, one));
                bad = outsiders[side];
                bad.half[lane] = poison;
                CHECK_FALSE(outside(bad, one));
            }
            for (int lane = 0; lane < 16; lane++) {
                Matrix bad = one;
                bad.m[lane] = poison;
                CHECK_FALSE(outside(outsiders[side], bad));
            }
            for (int row = 0; row < 4; row++) {
                float volume[4][2];
                memcpy(volume, kVolume, sizeof volume);
                volume[row][1] = poison;
                CHECK_FALSE(outside(outsiders[side], one, volume));
            }
            CHECK_FALSE(outside(outsiders[side], one, kVolume, poison, kFar));
            CHECK_FALSE(outside(outsiders[side], one, kVolume, kNear, poison));
        }
    }
}

namespace {

// How far beyond each of the six planes the farthest-in corner of the box is (positive: all eight are beyond it), and a
// size of the numbers involved, from the corners in double precision.
struct Corners {
    double beyond[6];
    double size;
};

Corners corners(const engine::Box & b, const Matrix & matrix, const float (*volume)[2], double near_plane,
                double far_plane) {
    Corners out;
    for (double & value : out.beyond) value = 1e300;
    out.size = 1.0;
    for (int corner = 0; corner < 8; corner++) {
        double local[3];
        for (int i = 0; i < 3; i++) local[i] = (double)b.centre[i] + ((corner >> i & 1) ? 1.0 : -1.0) * b.half[i];
        double view[3];
        for (int k = 0; k < 3; k++) {
            view[k] = local[0] * matrix.m[k] + local[1] * matrix.m[4 + k] + local[2] * matrix.m[8 + k] + matrix.m[12 + k];
        }
        const double x = view[0], y = view[1], z = view[2];
        const double values[6] = {y - z * volume[0][1], -(x - z * volume[1][1]), x - z * volume[2][1],
                                  -(y - z * volume[3][1]), near_plane - z, z - far_plane};
        for (int plane = 0; plane < 6; plane++) {
            if (values[plane] < out.beyond[plane]) out.beyond[plane] = values[plane];
        }
        for (double value : {fabs(x), fabs(y), fabs(z)}) {
            if (value > out.size) out.size = value;
        }
    }
    return out;
}

std::mt19937 g_random(68);
float real(float from, float to) { return std::uniform_real_distribution<float>(from, to)(g_random); }
bool one_in(int n) { return std::uniform_int_distribution<int>(1, n)(g_random) == 1; }

// A matrix of a turn about two axes, a scale and a move to somewhere near the volume.
Matrix random_matrix() {
    const float yaw = real(-3.2f, 3.2f), pitch = real(-3.2f, 3.2f), scale = one_in(3) ? real(0.2f, 4.0f) : 1.0f;
    const float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
    Matrix out = {{cy * scale, 0, -sy * scale, 0, sy * sp * scale, cp * scale, cy * sp * scale, 0, sy * cp * scale,
                   -sp * scale, cy * cp * scale, 0, real(-60, 60), real(-60, 60), real(-40, 160), 1}};
    return out;
}

}  // namespace

TEST_CASE("view box: random boxes against their eight corners") {
    unsigned long long culled = 0, clear = 0, kept = 0;
    for (int trial = 0; trial < 1000000; trial++) {
        const float slope = real(0.3f, 1.6f), tall = slope * real(0.4f, 1.0f);
        const float volume[4][2] = {{2.0f, tall}, {2.0f, -slope}, {2.0f, slope}, {2.0f, -tall}};
        const float near_plane = real(0.1f, 2.0f), far_plane = real(40.0f, 300.0f);
        const Matrix matrix = random_matrix();
        engine::Box b = box(real(-30, 30), real(-30, 30), real(-30, 30), real(0, 10), real(0, 10), real(0, 10));
        if (one_in(8)) b.half[one_in(2) ? 0 : 2] = 0.0f;   // flat
        if (one_in(20)) b.half[0] = b.half[1] = b.half[2] = 100.0f;
        const bool answer = engine::box_outside(b, matrix.m, volume, near_plane, far_plane);
        const bool neon = engine::box_outside_neon(b, matrix.m, volume, &near_plane, &far_plane);
        if (answer != neon) {
            FAIL_CHECK("trial " << trial << ": scalar " << answer << " NEON " << neon);
            break;
        }
        const Corners c = corners(b, matrix, volume, near_plane, far_plane);
        bool all_beyond = false, clearly_beyond = false;
        for (double beyond : c.beyond) {
            all_beyond = all_beyond || beyond > 0;
            clearly_beyond = clearly_beyond || beyond > 0.02 * c.size + 0.01;   // past the margin
        }
        // never outside while a corner is inside each plane, and outside whenever it is clearly beyond one
        if (answer && !all_beyond) FAIL_CHECK("trial " << trial << ": outside with a corner inside every plane");
        if (clearly_beyond && !answer) FAIL_CHECK("trial " << trial << ": clearly outside and kept");
        culled += answer;
        clear += clearly_beyond;
        kept += !answer;
    }
    CHECK(culled > 100000);
    CHECK(clear > 100000);
    CHECK(kept > 100000);
}

TEST_CASE("view box: NEON and scalar agree on special values") {
    const float specials[] = {0.0f, -0.0f, 1.0f, -1.0f, 100.0f, FLT_MAX, -FLT_MAX, INFINITY, -INFINITY, NAN, 1e30f, -1e30f};
    const int count = (int)(sizeof specials / sizeof specials[0]);
    for (int trial = 0; trial < 200000; trial++) {
        float volume[4][2] = {{1.2f, 0.75f}, {1.4f, -1.0f}, {1.4f, 1.0f}, {1.2f, -0.75f}};
        float near_plane = 1.0f, far_plane = 100.0f;
        Matrix matrix = random_matrix();
        engine::Box b = box(real(-30, 30), real(-30, 30), real(-30, 30), real(0, 10), real(0, 10), real(0, 10));
        for (int poisons = std::uniform_int_distribution<int>(1, 3)(g_random); poisons > 0; poisons--) {
            const float value = specials[std::uniform_int_distribution<int>(0, count - 1)(g_random)];
            switch (std::uniform_int_distribution<int>(0, 5)(g_random)) {
                case 0: b.centre[std::uniform_int_distribution<int>(0, 2)(g_random)] = value; break;
                case 1: b.half[std::uniform_int_distribution<int>(0, 2)(g_random)] = value; break;
                case 2: matrix.m[std::uniform_int_distribution<int>(0, 15)(g_random)] = value; break;
                case 3: volume[std::uniform_int_distribution<int>(0, 3)(g_random)][1] = value; break;
                case 4: near_plane = value; break;
                default: far_plane = value; break;
            }
        }
        const bool scalar = engine::box_outside(b, matrix.m, volume, near_plane, far_plane);
        const bool neon = engine::box_outside_neon(b, matrix.m, volume, &near_plane, &far_plane);
        if (scalar != neon) {
            FAIL_CHECK("trial " << trial << ": scalar " << scalar << " NEON " << neon);
            break;
        }
    }
}
