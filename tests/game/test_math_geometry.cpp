// The math library's planes, triangles, segments and spheres (spec M10 §4, plan Task 7), with hand-worked shapes and
// the constants the original reads (masks, epsilons) set by the test.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

#include "game/float4.h"
#include "math_fixture.h"

namespace m = game::math;
using game::Vector3;
using test_support::MathFixture;

namespace {

const float kNaN = std::numeric_limits<float>::quiet_NaN();

void check_vector(const Vector3& v, float x, float y, float z) {
    CHECK(v.x == x);
    CHECK(v.y == y);
    CHECK(v.z == z);
}

// The geometry constants: absolute-value masks, and the epsilons of closest_points and planes_facing.
void set_constants(MathFixture& f) {
    f.at<uint32_t>(0x0022E57C) = 0x7FFFFFFF;
    f.at<float>(0x0022E580) = 0.001f;
    f.at<float>(0x0022E584) = 1.0f;
    f.at<uint32_t>(0x0022E588) = 0x7FFFFFFF;
    f.at<float>(0x001E0E90) = 0.01f;
    f.at<float>(0x001E0E94) = 1.0f;
    f.at<uint32_t>(0x001E0E98) = 0x7FFFFFFF;
}

// A triangle in guest memory whose other corners are guest vectors at kSpare.
m::Triangle& triangle(MathFixture& f, Vector3 p0, Vector3 v1, Vector3 v2, Vector3 normal) {
    f.at<Vector3>(MathFixture::kSpare) = v1;
    f.at<Vector3>(MathFixture::kSpare + 0x10) = v2;
    m::Triangle& t = f.at<m::Triangle>(MathFixture::kSpare + 0x40);
    t.p0 = p0;
    t.normal = normal;
    t.vertex1 = MathFixture::kSpare;
    t.vertex2 = MathFixture::kSpare + 0x10;
    return t;
}

}  // namespace

TEST_CASE("geometry: spheres touch when the centres' squared distance is not above the squared radii sum") {
    const m::Sphere a = {{0, 0, 0}, 1}, touching = {{3, 0, 0}, 2}, apart = {{3.5f, 0, 0}, 2};
    float d2 = 0;
    CHECK(m::spheres_touch(&d2, &a, &touching) == 1u);
    CHECK(d2 == 9.0f);
    CHECK(m::spheres_touch(nullptr, &a, &apart) == 0u);
    const m::Sphere nan = {{kNaN, 0, 0}, 1};
    CHECK(m::spheres_touch(nullptr, &a, &nan) == 1u);   // CMOVA is not taken for unordered
}

TEST_CASE("geometry: between_ends, closest_on_line and distance_to_plane") {
    MathFixture f;
    m::Segment s = {};
    s.start = {0, 0, 0};
    s.direction = {1, 0, 0};
    s.end = {10, 0, 0};
    const Vector3 middle = {5, 1, 0}, beyond = {12, 0, 0};
    CHECK(m::between_ends(&s, &middle) == 1u);
    CHECK(m::between_ends(&s, &beyond) == 0u);
    const Vector3 nan_point = {kNaN, 0, 0};
    CHECK(m::between_ends(&s, &nan_point) == 1u);   // JA is not taken for unordered: "between"

    const Vector3 p = {3, 4, 0};
    Vector3 c = {};
    CHECK(m::closest_on_line(&c, &p, &s) == 4.0f);
    check_vector(c, 3, 0, 0);
    CHECK(f.geometry_result() == 4.0f);
    CHECK(m::closest_on_line(nullptr, &p, &s) == 4.0f);

    m::Triangle plane = {};
    plane.normal = {0, 1, 0};
    plane.d = 2;   // the plane y = 2
    const Vector3 q = {1, 5, 3};
    Vector3 projected = {};
    CHECK(m::distance_to_plane(&projected, &q, &plane) == 3.0f);   // returned as its absolute value
    CHECK(f.geometry_result() == -3.0f);                           // stored signed
    check_vector(projected, 1, 2, 3);
}

TEST_CASE("geometry: make_segment and make_ray set the start, the normalized direction and (segment) the end") {
    m::Segment s;
    std::memset(&s, 0xAB, sizeof s);
    const Vector3 a = {1, 2, 3}, b = {4, 6, 3};
    m::make_segment(&s, &a, &b);
    const float r = game::rsqrt_estimate(25.0f);
    check_vector(s.start, 1, 2, 3);
    check_vector(s.direction, 3 * r, 4 * r, 0 * r);
    check_vector(s.end, 4, 6, 3);
    CHECK(s.unused0 == 0xABABABABu);   // never touched
    m::Segment ray;
    std::memset(&ray, 0xAB, sizeof ray);
    m::make_ray(&ray, &a, &b);
    check_vector(ray.direction, 3 * r, 4 * r, 0 * r);
    CHECK(ray.end.x != 4.0f);          // not written
}

TEST_CASE("geometry: coincident segment and ray ends preserve SSE indefinite direction and unused bytes") {
    for (float zero : {0.0f, -0.0f}) {
        const Vector3 point = {zero, zero, zero};
        for (bool ray : {false, true}) {
            m::Segment segment;
            std::memset(&segment, 0xAB, sizeof segment);
            if (ray) m::make_ray(&segment, &point, &point);
            else m::make_segment(&segment, &point, &point);
            uint32_t direction[3];
            std::memcpy(direction, &segment.direction, sizeof direction);
            for (uint32_t bits : direction) CHECK(bits == 0xFFC00000u);
            CHECK(std::memcmp(&segment.start, &point, sizeof point) == 0);
            CHECK(segment.unused0 == 0xABABABABu);
            CHECK(segment.unused1 == 0xABABABABu);
            uint32_t end[3];
            std::memcpy(end, &segment.end, sizeof end);
            if (ray) { for (uint32_t bits : end) CHECK(bits == 0xABABABABu); }
            else CHECK(std::memcmp(&segment.end, &point, sizeof point) == 0);
        }
    }
}

TEST_CASE("geometry: point_in_triangle tests in the two axes where the normal is smallest, by its sign") {
    MathFixture f;
    set_constants(f);
    m::Triangle& t = triangle(f, {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1});
    const Vector3 inside = {0.25f, 0.25f, 5}, outside = {1, 1, 0};
    CHECK(m::point_in_triangle(&t, &inside) == 1u);
    CHECK(m::inside_xy(&t, &inside) == 1u);
    CHECK(m::point_in_triangle(&t, &outside) == 0u);
    t.normal = {0, 0, -1};   // the other side: the same winding now fails
    CHECK(m::point_in_triangle(&t, &inside) == 0u);

    m::Triangle& yz = triangle(f, {0, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 0});
    const Vector3 in_yz = {7, 0.25f, 0.25f};
    CHECK(m::point_in_triangle(&yz, &in_yz) == 1u);
    CHECK(m::inside_yz(&yz, &in_yz) == 1u);
    m::Triangle& zx = triangle(f, {0, 0, 0}, {0, 0, 1}, {1, 0, 0}, {0, 1, 0});
    const Vector3 in_zx = {0.25f, -3, 0.25f};
    CHECK(m::point_in_triangle(&zx, &in_zx) == 1u);
    CHECK(m::inside_zx(&zx, &in_zx) == 1u);

    // An outside point, and the other side, in the other two projections (triangle() reuses one place in memory, so
    // each is built again before its checks).
    const Vector3 out_yz = {7, 1, 1}, out_zx = {1, -3, 1};
    m::Triangle& yz_again = triangle(f, {0, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 0});
    CHECK(m::inside_yz(&yz_again, &out_yz) == 0u);
    yz_again.normal = {-1, 0, 0};
    CHECK(m::inside_yz(&yz_again, &in_yz) == 0u);
    m::Triangle& zx_again = triangle(f, {0, 0, 0}, {0, 0, 1}, {1, 0, 0}, {0, 1, 0});
    CHECK(m::inside_zx(&zx_again, &out_zx) == 0u);
    zx_again.normal = {0, -1, 0};
    CHECK(m::inside_zx(&zx_again, &in_zx) == 0u);
}

TEST_CASE("geometry: the triangle tests' unordered outcomes (spec M10-D4)") {
    MathFixture f;
    set_constants(f);
    m::Triangle& t = triangle(f, {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1});
    const Vector3 inside = {0.25f, 0.25f, 5}, nan_point = {kNaN, 0.25f, 5};
    // A NaN normal component fails COMISS n, 0's JB-not-taken test, so the edges are tested with JA, as for a
    // negative normal: the counter-clockwise inside point is then outside.
    t.normal = {0, 0, kNaN};
    CHECK(m::inside_xy(&t, &inside) == 0u);
    // A NaN cross product: outside under JB (normal not negative), inside under JA (normal negative).
    t.normal = {0, 0, 1};
    CHECK(m::inside_xy(&t, &nan_point) == 0u);
    t.normal = {0, 0, -1};
    CHECK(m::inside_xy(&t, &nan_point) == 1u);

    // point_in_triangle's axis choice: |x| = NaN takes the JB, so |y| is compared with |z|: here |y| >= |z| picks the
    // (z, x) test, which finds the point inside; comparing |x| with |z| instead would pick (x, y), which does not.
    m::Triangle& zx = triangle(f, {0, 0, 0}, {0, 0, 1}, {1, 0, 0}, {kNaN, 1, 0});
    const Vector3 in_zx = {0.25f, -3, 0.25f};
    CHECK(m::point_in_triangle(&zx, &in_zx) == 1u);
    CHECK(m::inside_xy(&zx, &in_zx) == 0u);
}

TEST_CASE("geometry: make_triangle's normal, normalized with the rsqrt estimate, and d = p0 . normal") {
    MathFixture f;
    const Vector3 p0 = {0, 0, 2}, p1 = {1, 0, 0}, p2 = {1, 1, 0};
    m::Triangle t = {};
    m::make_triangle(&t, &p0, &p1, &p2);
    // e1 = (1, 0, -2), e2 = (0, 1, 0): n = (0*0 - 1*(-2), -2*0 - 0*1, 1*1 - 0*0) = (2, -0, 1), |n|^2 = (1 + 4) + 0.
    const float r = game::rsqrt_estimate(5.0f);
    check_vector(t.normal, 2 * r, -0.0f * r, 1 * r);
    CHECK(std::signbit(t.normal.y));
    CHECK(t.d == (0 * (2 * r) + 0 * (-0.0f * r)) + 2 * (1 * r));
    check_vector(t.p0, 0, 0, 2);

    Vector3& g1 = f.at<Vector3>(MathFixture::kSpare);
    Vector3& g2 = f.at<Vector3>(MathFixture::kSpare + 0x10);
    g1 = p1;
    g2 = p2;
    m::Triangle& with = f.at<m::Triangle>(MathFixture::kSpare + 0x40);
    m::make_triangle_with_vertices(&with, &p0, &g1, &g2);
    CHECK(with.vertex1 == MathFixture::kSpare);
    CHECK(with.vertex2 == MathFixture::kSpare + 0x10);
    CHECK(with.d == t.d);
}

TEST_CASE("geometry: closest_points of two lines, and of parallel lines") {
    MathFixture f;
    set_constants(f);
    m::Segment a = {}, b = {};
    a.direction = {1, 0, 0};
    b.start = {0, 1, 1};
    b.direction = {0, 0, 1};
    Vector3 pa = {}, pb = {};
    CHECK(m::closest_points(&pa, &pb, &a, &b) == 1.0f);
    check_vector(pa, 0, 0, 0);
    check_vector(pb, 0, 1, 0);
    CHECK(f.geometry_result() == 1.0f);

    b.start = {5, 2, 0};
    b.direction = {1, 0, 0};   // parallel: |c| = 1 > 1 - 0.001
    CHECK(m::closest_points(&pa, nullptr, &a, &b) == 2.0f);
    check_vector(pa, 0, 0, 0);

    // A NaN c is not above the limit (COMISS; JA not taken), so the lines are not parallel: the first point is
    // start + direction * t1, NaN, rather than the start itself.
    a.direction = {kNaN, 0, 0};
    CHECK(std::isnan(m::closest_points(&pa, nullptr, &a, &b)));
    CHECK(std::isnan(pa.x));
}

TEST_CASE("geometry: line_meets_plane, and planes_facing") {
    MathFixture f;
    set_constants(f);
    m::Triangle plane = {};
    plane.normal = {0, 1, 0};
    plane.d = 2;
    m::Segment line = {};
    line.direction = {0, 1, 0};
    Vector3 out = {9, 9, 9};
    CHECK(m::line_meets_plane(&out, &line, &plane) == 1u);
    check_vector(out, 0, 2 * game::reciprocal_estimate(1.0f), 0);
    line.direction = {1, 0, 0};   // parallel to the plane: 0, nothing written
    out = {9, 9, 9};
    CHECK(m::line_meets_plane(&out, &line, &plane) == 0u);
    check_vector(out, 9, 9, 9);
    line.direction = {kNaN, 0, 0};   // JE is taken for unordered too
    CHECK(m::line_meets_plane(&out, &line, &plane) == 0u);

    m::Triangle up = {}, down = {}, side = {};
    up.normal = {0, 1, 0};
    down.normal = {0, -1, 0};
    side.normal = {1, 0, 0};
    CHECK(m::planes_facing(&up, &down) == 1u);
    CHECK(m::planes_facing(&up, &side) == 0u);
    m::Triangle nan_plane = {};
    nan_plane.normal = {kNaN, 1, 0};
    CHECK(m::planes_facing(&up, &nan_plane) == 0u);   // JB is taken for unordered
}
