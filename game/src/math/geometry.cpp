// The math library's planes, triangles, segments and spheres (spec M10 §4, Task 7). Comparisons keep the original's
// outcome for NaN (spec M10-D4): after COMISS a, b, JB is taken for a < b or unordered (!(a >= b)), JA for a > b only,
// JE for a == b or unordered. Sums keep the original's grouping, which is not always x, y, z (make_triangle).
#include <cmath>
#include <cstdint>
#include <cstring>

#include "game/float4.h"
#include "game/global.h"
#include "math/math.h"
#include "split/split.h"

namespace game::math {
namespace {

// Constants the geometry functions read from the XBE's data.
constexpr xmem::GuestAddr kAbsMaskA = 0x0022E57C;    // ANDPS mask of point_in_triangle (an absolute value)
constexpr xmem::GuestAddr kParallelLow = 0x0022E580;   // closest_points: parallel when |c| > high - low
constexpr xmem::GuestAddr kParallelHigh = 0x0022E584;
constexpr xmem::GuestAddr kAbsMaskB = 0x0022E588;    // ANDPS mask of closest_points
constexpr xmem::GuestAddr kFacingLow = 0x001E0E90;   // planes_facing: |n1 . n2| >= high - low
constexpr xmem::GuestAddr kFacingHigh = 0x001E0E94;
constexpr xmem::GuestAddr kAbsMaskC = 0x001E0E98;    // ANDPS mask of planes_facing

// ANDPS with a mask from memory: the bits of `f` and the mask's.
float and_mask(float f, xmem::GuestAddr mask) {
    uint32_t bits;
    std::memcpy(&bits, &f, 4);
    bits &= global<uint32_t>(mask);
    std::memcpy(&f, &bits, 4);
    return f;
}

// (a.x*b.x + a.y*b.y) + a.z*b.z, the original's usual dot product.
float dot3(const Vector3& a, const Vector3& b) {
    return (a.x * b.x + a.y * b.y) + a.z * b.z;
}

float squared_length(const Vector3& v) {
    return (v.x * v.x + v.y * v.y) + v.z * v.z;
}

Vector3 minus(const Vector3& a, const Vector3& b) {
    return Vector3{a.x - b.x, a.y - b.y, a.z - b.z};
}

// d * t + p per component (MULSS, then ADDSS of p).
Vector3 along(const Vector3& d, float t, const Vector3& p) {
    return Vector3{d.x * t + p.x, d.y * t + p.y, d.z * t + p.z};
}

// The geometry result dword (the split worker's own copy on it, spec M25-D1).
float return_geometry_result(float value) {
    split::module_store(kGeometryResult, value);
    return value;
}

// The three edge tests of 0x0014B9B0/0x0014BAB0/0x0014BBB0 after projection to two axes (u, v), with the triangle's
// corners relative to the point: (a, b, c). When the dropped axis' normal component is not negative (COMISS n, 0; JB
// not taken), each cross product a.u*b.v - a.v*b.u must not be negative (JB on a.u*b.v vs a.v*b.u fails); otherwise
// it must not be positive (JA fails).
bool inside_2d(float au, float av, float bu, float bv, float cu, float cv, float normal) {
    if (normal >= 0.0f) {   // COMISS n, 0; JB takes the other branch for n < 0 and for NaN
        if (!(au * bv >= av * bu)) return false;
        if (!(bu * cv >= bv * cu)) return false;
        if (!(cu * av >= cv * au)) return false;
        return true;
    }
    if (au * bv > av * bu) return false;
    if (bu * cv > bv * cu) return false;
    if (cu * av > cv * au) return false;
    return true;
}

const Vector3& vertex(xmem::GuestAddr address) {
    return *xmem::host<Vector3>(address);
}

}  // namespace

// 0x0014B7A0: the squared distance between the centres, stored through `distance_squared` when it is not null, and
// whether it is within (r_a + r_b)^2 (MOV EAX,1; COMISS d2, r2; CMOVA EAX,0: 0 only when d2 > r2).
uint32_t spheres_touch(float* distance_squared, const Sphere* a, const Sphere* b) {
    const Vector3 d = minus(a->center, b->center);
    const float r = a->radius + b->radius;
    const float d2 = squared_length(d);
    const float r2 = r * r;
    if (distance_squared) *distance_squared = d2;
    return d2 > r2 ? 0 : 1;
}

// 0x0014B800: whether the point is between the segment's ends: (start - p) . (end - p) is not positive
// (COMISS dot, 0; JA returns 0).
uint32_t between_ends(const Segment* s, const Vector3* p) {
    return dot3(minus(s->start, *p), minus(s->end, *p)) > 0.0f ? 0 : 1;
}

// 0x0014B860: the point on the segment's line closest to p, through `closest` when not null, and its distance. The
// parameter is 0 - ((start - p) . direction), computed as SUBSS from a zeroed register (so +0 stays +0, not -0).
float closest_on_line(Vector3* closest, const Vector3* p, const Segment* s) {
    const Vector3 w = minus(s->start, *p);
    const float t = 0.0f - dot3(w, s->direction);
    const Vector3 c = along(s->direction, t, s->start);
    if (closest) *closest = c;
    return return_geometry_result(std::sqrt(squared_length(minus(c, *p))));
}

// 0x0014B910 and 0x0014C1C0: a segment from a to b: start = a, direction = (b - a) times the rsqrt estimate of its
// squared length (spec M10-D1); the first also stores end = b. The copies are bit copies (MOVSS).
void make_segment(Segment* out, const Vector3* a, const Vector3* b) {
    const Vector3 start = *a, end = *b;
    out->start = start;
    out->end = end;
    // 0x0014B955-0x0014B98D use SUBSS and the same scalar SSE
    // normalization as math::normalize, including coincident endpoints.
    const Vector3 d = {sse_subtract(end.x, start.x), sse_subtract(end.y, start.y), sse_subtract(end.z, start.z)};
    normalize(&out->direction, &d);
}

void make_ray(Segment* out, const Vector3* a, const Vector3* b) {
    const Vector3 start = *a, end = *b;
    out->start = start;
    // 0x0014C1F6-0x0014C22E repeat the segment's SSE sequence.
    const Vector3 d = {sse_subtract(end.x, start.x), sse_subtract(end.y, start.y), sse_subtract(end.z, start.z)};
    normalize(&out->direction, &d);
}

// 0x0014B9B0 (drops x: (y, z)), 0x0014BAB0 (drops y: (z, x)) and 0x0014BBB0 (drops z: (x, y)): whether p is inside
// the triangle, tested in two axes, the triangle's corners being p0 and the vertices at +0x20 and +0x24.
uint32_t inside_yz(const Triangle* t, const Vector3* p) {
    const Vector3& b = vertex(t->vertex1);
    const Vector3& c = vertex(t->vertex2);
    return inside_2d(t->p0.y - p->y, t->p0.z - p->z, b.y - p->y, b.z - p->z, c.y - p->y, c.z - p->z, t->normal.x) ? 1
                                                                                                              : 0;
}

uint32_t inside_zx(const Triangle* t, const Vector3* p) {
    const Vector3& b = vertex(t->vertex1);
    const Vector3& c = vertex(t->vertex2);
    return inside_2d(t->p0.z - p->z, t->p0.x - p->x, b.z - p->z, b.x - p->x, c.z - p->z, c.x - p->x, t->normal.y) ? 1
                                                                                                              : 0;
}

uint32_t inside_xy(const Triangle* t, const Vector3* p) {
    const Vector3& b = vertex(t->vertex1);
    const Vector3& c = vertex(t->vertex2);
    return inside_2d(t->p0.x - p->x, t->p0.y - p->y, b.x - p->x, b.y - p->y, c.x - p->x, c.y - p->y, t->normal.z) ? 1
                                                                                                              : 0;
}

// 0x0014BCB0: tests in the two axes where the normal is smallest. |n| per component by ANDPS with the mask at
// 0x0022E57C; COMISS |x|, |y|; JB (|x| < |y| or NaN) to compare |y| with |z|, else |x| with |z|; JB picks (x, y).
uint32_t point_in_triangle(const Triangle* t, const Vector3* p) {
    const float ax = and_mask(t->normal.x, kAbsMaskA);
    const float ay = and_mask(t->normal.y, kAbsMaskA);
    const float az = and_mask(t->normal.z, kAbsMaskA);
    if (!(ax >= ay)) return !(ay >= az) ? inside_xy(t, p) : inside_zx(t, p);
    return !(ax >= az) ? inside_xy(t, p) : inside_yz(t, p);
}

// 0x0014BD00: the signed distance of p from the plane, d - n . p, stored at 0x00264B80; through `projected` (when not
// null) p moved onto the plane, n * distance + p; returned as its absolute value (FLD; FABS).
float distance_to_plane(Vector3* projected, const Vector3* p, const Triangle* plane) {
    const float distance = plane->d - dot3(plane->normal, *p);
    split::module_store(kGeometryResult, distance);
    if (projected) *projected = along(plane->normal, distance, *p);
    return std::fabs(distance);
}

// 0x0014BD80: a triangle from three points. p0 is copied (as bits); the normal is the cross product of e1 = p1 - p0
// and e2 = p2 - p1, normalized with the rsqrt estimate of its squared length summed as (z*z + x*x) + y*y; d is
// p0 . normal.
void make_triangle(Triangle* out, const Vector3* p0, const Vector3* p1, const Vector3* p2) {
    const Vector3 a = *p0, b = *p1, c = *p2;
    const Vector3 e1 = minus(b, a), e2 = minus(c, b);
    out->p0 = a;
    const float nx = e1.y * e2.z - e2.y * e1.z;
    const float ny = e1.z * e2.x - e2.z * e1.x;
    const float nz = e1.x * e2.y - e2.x * e1.y;
    const float r = rsqrt_estimate((nz * nz + nx * nx) + ny * ny);
    const Vector3 normal = {nx * r, ny * r, nz * r};
    out->normal = normal;
    out->d = dot3(out->p0, normal);
}

// 0x0014BE70: stores the addresses of p1 and p2 at +0x20 and +0x24, then jumps to 0x0014BD80 with the same arguments.
void make_triangle_with_vertices(Triangle* out, const Vector3* p0, const Vector3* p1, const Vector3* p2) {
    out->vertex1 = xmem::guest(p1);
    out->vertex2 = xmem::guest(p2);
    make_triangle(out, p0, p1, p2);
}

// 0x0014BE90: the closest points of two lines (start, direction), through `on_first` and `on_second` when not null, and
// their distance. With c = d1 . d2: when |c| (ANDPS mask 0x0022E588) > high - low (0x0022E584, 0x0022E580) the lines
// are taken as parallel, and the first start is projected onto the second line; otherwise, with w = s2 - s1,
// e1 = d1 . w and e2 = d2 . w: t1 = (e1 - c*e2) / (high - c*c), t2 = c*t1 - e2.
float closest_points(Vector3* on_first, Vector3* on_second, const Segment* first, const Segment* second) {
    const float c = dot3(first->direction, second->direction);
    const float high = global<float>(kParallelHigh);
    if (and_mask(c, kAbsMaskB) > high - global<float>(kParallelLow)) {
        const Vector3 p1 = first->start;
        const float t = dot3(minus(p1, second->start), second->direction);
        const Vector3 p2 = along(second->direction, t, second->start);
        if (on_first) *on_first = p1;
        if (on_second) *on_second = p2;
        return return_geometry_result(std::sqrt(squared_length(minus(p1, p2))));
    }
    const Vector3 w = minus(second->start, first->start);
    const float e1 = dot3(first->direction, w);
    const float e2 = dot3(second->direction, w);
    const float t1 = (e1 - c * e2) / (high - c * c);
    const float t2 = c * t1 - e2;
    const Vector3 p1 = along(first->direction, t1, first->start);
    const Vector3 p2 = along(second->direction, t2, second->start);
    if (on_first) *on_first = p1;
    if (on_second) *on_second = p2;
    return return_geometry_result(std::sqrt(squared_length(minus(p2, p1))));
}

// 0x0014C100: where the line meets the plane. When n . direction is 0 or NaN (COMISS; JE) it returns 0 and writes
// nothing; otherwise t = (d - n . start) * the reciprocal estimate of n . direction (spec M10-D1), and the point
// direction * t + start goes through `out`.
uint32_t line_meets_plane(Vector3* out, const Segment* line, const Triangle* plane) {
    const float facing = dot3(plane->normal, line->direction);
    if (!(facing < 0.0f || facing > 0.0f)) return 0;
    const float r = reciprocal_estimate(facing);
    const float t = (plane->d - dot3(plane->normal, line->start)) * r;
    *out = along(line->direction, t, line->start);
    return 1;
}

// 0x0014C250: whether two planes face nearly the same or opposite ways: |n1 . n2| (ANDPS mask 0x001E0E98) is at least
// high - low (0x001E0E94, 0x001E0E90); COMISS; JB returns 0, so NaN does too.
uint32_t planes_facing(const Triangle* a, const Triangle* b) {
    const float facing = and_mask(dot3(a->normal, b->normal), kAbsMaskC);
    return !(facing >= global<float>(kFacingHigh) - global<float>(kFacingLow)) ? 0 : 1;
}

}  // namespace game::math
