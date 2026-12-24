#include "runs.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

#include "prefetch.h"
// The runs are tested four at a time where there is NEON (the Vita; on a PC with tests/runs/neon_shim), else one by one.
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#define JET2_RUNS_NEON 1
#include <arm_neon.h>
#else
#define JET2_RUNS_NEON 0
#endif

namespace jet2::gxm {
namespace {

// Below this cosine (above 84 degrees) a cone says nothing worth testing.
constexpr double kNarrowestCos = 0.1;
// A mesh of fewer runs than this whose runs all lack a cone keeps none.
constexpr uint32_t kSmallMeshRuns = 4;

struct Vec {
    double x = 0, y = 0, z = 0;
    Vec operator-(const Vec& o) const { return {x - o.x, y - o.y, z - o.z}; }
    double dot(const Vec& o) const { return x * o.x + y * o.y + z * o.z; }
    Vec cross(const Vec& o) const { return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x}; }
    bool operator==(const Vec& o) const { return x == o.x && y == o.y && z == o.z; }
};

// The smallest float not below v, and the largest not above it.
float up(double v) {
    float f = static_cast<float>(v);
    return f < v ? std::nextafterf(f, std::numeric_limits<float>::infinity()) : f;
}
float down(double v) {
    float f = static_cast<float>(v);
    return f > v ? std::nextafterf(f, -std::numeric_limits<float>::infinity()) : f;
}

struct Box {
    Vec low{std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity(),
            std::numeric_limits<double>::infinity()};
    Vec high{-std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(),
             -std::numeric_limits<double>::infinity()};
    void add(const Vec& p) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    // Centre and half sizes as floats; the float box holds every point added.
    void store(float centre[3], float half[3]) const {
        const double low_of[3] = {low.x, low.y, low.z}, high_of[3] = {high.x, high.y, high.z};
        for (int axis = 0; axis < 3; ++axis) {
            centre[axis] = static_cast<float>((low_of[axis] + high_of[axis]) * 0.5);
            half[axis] = up(std::max(high_of[axis] - centre[axis], centre[axis] - low_of[axis]));
        }
    }
};

// One run: its box, its cone and its planes' offsets, into lane `lane` of `group`.
struct RunBuilder {
    Box box;
    std::vector<Vec> normals;   // unit, of the triangles that have an area
    std::vector<Vec> corners;   // three for each of them
    bool no_cone = false;

    void clear() {
        box = Box();
        normals.clear();
        corners.clear();
        no_cone = false;
    }

    // `odd`: a strip's odd triangle, whose corners go round the other way.
    void add(const Vec& a, const Vec& b, const Vec& c, bool odd) {
        box.add(a);
        box.add(b);
        box.add(c);
        // Two corners at one position: an area of exactly zero after any transform, it draws nothing.
        if (a == b || b == c || a == c) return;
        Vec n = (b - a).cross(c - a);
        const double length = std::sqrt(n.dot(n));
        // Three corners in one line: no normal to speak of, but the GPU's snapped corners need not be in one line.
        if (!(length > 0)) {
            no_cone = true;
            return;
        }
        const double scale = (odd ? -1.0 : 1.0) / length;
        normals.push_back({n.x * scale, n.y * scale, n.z * scale});
        corners.push_back(a);
        corners.push_back(b);
        corners.push_back(c);
    }

    // Into lane `lane`; true when the run has a cone.
    bool store(RunGroup& group, uint32_t lane) {
        float centre[3], half[3];
        box.store(centre, half);
        for (int axis = 0; axis < 3; ++axis) {
            group.centre[axis][lane] = centre[axis];
            group.half[axis][lane] = half[axis];
            group.axis[axis][lane] = 0;
        }
        group.radius[lane] = up(std::sqrt(double(half[0]) * half[0] + double(half[1]) * half[1] +
                                          double(half[2]) * half[2]));
        group.cone_cos[lane] = -2;
        group.cone_sin[lane] = 0;
        group.offset_min[lane] = group.offset_max[lane] = 0;
        Vec sum;
        for (const Vec& n : normals) sum = {sum.x + n.x, sum.y + n.y, sum.z + n.z};
        const double length = std::sqrt(sum.dot(sum));
        if (no_cone || normals.empty() || !(length > 1e-6)) return false;
        const float stored[3] = {static_cast<float>(sum.x / length), static_cast<float>(sum.y / length),
                                 static_cast<float>(sum.z / length)};
        const Vec axis{stored[0], stored[1], stored[2]};
        double smallest = 1;
        for (const Vec& n : normals) smallest = std::min(smallest, axis.dot(n));
        smallest -= 1e-6;   // the stored axis is not quite a unit vector
        if (smallest < kNarrowestCos) return false;
        for (int at = 0; at < 3; ++at) group.axis[at][lane] = stored[at];
        group.cone_cos[lane] = down(smallest);
        group.cone_sin[lane] = up(std::sqrt(std::max(0.0, 1 - smallest * smallest)) + 1e-6);
        const Vec middle{centre[0], centre[1], centre[2]};
        double low = std::numeric_limits<double>::infinity(), high = -low;
        for (size_t i = 0; i < corners.size(); ++i) {
            const double offset = normals[i / 3].dot(corners[i] - middle);
            low = std::min(low, offset);
            high = std::max(high, offset);
        }
        group.offset_min[lane] = down(low);
        group.offset_max[lane] = up(high);
        return true;
    }
};

}  // namespace

void MeshRuns::triangles_of(uint32_t run, uint32_t& first, uint32_t& last) const {
    first = run * run_triangles;
    last = std::min(first + run_triangles, triangles);
}

DrawRange MeshRuns::indices_of(uint32_t first, uint32_t last) const {
    if (order == CellOrder::kStrip) return {first, last - first + 2};
    return {first * 3, (last - first) * 3};
}

std::unique_ptr<MeshRuns> build_runs(const float* vertices, uint32_t stride_floats, uint32_t vertex_count,
                                     const uint32_t* indices, uint32_t index_count, const RunSettings& settings) {
    if (settings.order == CellOrder::kNone || stride_floats < 4 || index_count < 3) return nullptr;
    const bool strip = settings.order == CellOrder::kStrip;
    const uint32_t triangles = strip ? index_count - 2 : index_count / 3;
    uint32_t size = std::clamp(settings.run_triangles, kMinRunTriangles, kMaxRunTriangles) & ~1u;
    while ((triangles + size - 1) / size > kMaxRuns) size *= 2;
    if (triangles <= size) return nullptr;
    // Every index names a vertex, and every vertex named has a finite position and a w of 1: the programs' clip rows
    // take w as 1 (position_form.h).
    for (uint32_t i = 0; i < index_count; ++i) {
        const uint32_t index = indices[i];
        if (index >= vertex_count) return nullptr;
        const float* const at = vertices + static_cast<size_t>(index) * stride_floats;
        jet2gxm::prefetch_ahead(at);
        if (at[3] != 1.0f || !(std::fabs(at[0]) <= 1e9f) || !(std::fabs(at[1]) <= 1e9f) ||
            !(std::fabs(at[2]) <= 1e9f))
            return nullptr;
    }
    const auto position = [vertices, stride_floats](uint32_t index) {
        const float* const at = vertices + static_cast<size_t>(index) * stride_floats;
        return Vec{at[0], at[1], at[2]};
    };

    auto runs = std::make_unique<MeshRuns>();
    runs->order = settings.order;
    runs->run_triangles = size;
    runs->triangles = triangles;
    runs->count = (triangles + size - 1) / size;
    runs->groups.resize((runs->count + 3) / 4);
    std::memset(runs->groups.data(), 0, runs->groups.size() * sizeof(RunGroup));
    Box mesh;
    RunBuilder run;
    uint32_t cones = 0;
    for (uint32_t k = 0; k < runs->count; ++k) {
        uint32_t first, last;
        runs->triangles_of(k, first, last);
        run.clear();
        for (uint32_t t = first; t < last; ++t) {
            const uint32_t at = strip ? t : t * 3;
            run.add(position(indices[at]), position(indices[at + 1]), position(indices[at + 2]), strip && (t & 1));
        }
        mesh.add(run.box.low);
        mesh.add(run.box.high);
        if (run.store(runs->groups[k / 4], k % 4)) ++cones;
    }
    if (cones == 0 && runs->count < kSmallMeshRuns) return nullptr;
    mesh.store(runs->centre, runs->half);
    if (settings.keep_indices) runs->indices.assign(indices, indices + index_count);
    return runs;
}

// ---- a draw ------------------------------------------------------------------------------------------------------

namespace {

// det of the 3x3 of rows' columns a, b, c.
double det3(const double* r0, const double* r1, const double* r2, int a, int b, int c) {
    return r0[a] * (r1[b] * r2[c] - r1[c] * r2[b]) - r0[b] * (r1[a] * r2[c] - r1[c] * r2[a]) +
           r0[c] * (r1[a] * r2[b] - r1[b] * r2[a]);
}

}  // namespace

RunView run_view(const ClipRows& clip, const float viewport[4], const PixelRect& pixels, uint8_t cull) {
    RunView view;
    // The viewport's transform (state.cpp set_viewport): x = x0 + X/W * half_width, y = y0 - Y/W * half_height.
    const double half_width = viewport[2] * 0.5, half_height = viewport[3] * 0.5;
    const double x0 = viewport[0] + half_width, y0 = viewport[1] + half_height;
    for (int k = 0; k < 4; ++k) {
        const double x = clip.x[k] * half_width, y = -clip.y[k] * half_height, w = clip.w[k];
        view.screen[0][k] = static_cast<float>(x + w * (x0 - pixels.left));
        view.screen[1][k] = static_cast<float>(-(x + w * (x0 - pixels.right)));
        view.screen[2][k] = static_cast<float>(y + w * (y0 - pixels.top));
        view.screen[3][k] = static_cast<float>(-(y + w * (y0 - pixels.bottom)));
        view.w[k] = static_cast<float>(w);
    }
    for (float& e : view.eye) e = 0;
    // The side culled. With every w above 0 a triangle of normal n through p is clockwise on the screen (y down) when
    // n . (E.xyz - E.w p) < 0, E the null vector below (the determinant of the three clip x, y, w, expanded along it);
    // libgxm's CULL_FRONT culls clockwise triangles (state.cpp: front faces are clockwise).
    const double sign = cull == gpu::CULL_FRONT ? 1.0 : cull == gpu::CULL_BACK ? -1.0 : 0.0;
    if (sign == 0.0) return view;
    const double eye[4] = {det3(clip.x, clip.y, clip.w, 1, 2, 3), -det3(clip.x, clip.y, clip.w, 0, 2, 3),
                           det3(clip.x, clip.y, clip.w, 0, 1, 3), -det3(clip.x, clip.y, clip.w, 0, 1, 2)};
    double largest = 0;
    for (const double e : eye) largest = std::max(largest, std::fabs(e));
    if (!(largest > 0) || !std::isfinite(largest)) return view;
    for (int k = 0; k < 4; ++k) view.eye[k] = static_cast<float>(sign * eye[k] / largest);
    view.facing = 1;
    return view;
}

namespace {

// The planes of a view with the margins for rounding, made once a draw from the mesh's box. A float transform errs by
// some 1e-7 of its terms; 1e-5 of the largest terms the mesh can give covers it, the GPU's too.
struct Planes {
    float screen[4][4];
    float w_front[4], w_behind[4];
};

float margin_of(const float g[4], const float centre[3], const float half[3]) {
    float sum = std::fabs(g[3]);
    for (int k = 0; k < 3; ++k) sum += std::fabs(g[k]) * (std::fabs(centre[k]) + half[k]);
    return sum * 1e-5f;
}

Planes planes_of(const MeshRuns& runs, const RunView& view) {
    Planes planes;
    for (int i = 0; i < 4; ++i) {
        std::memcpy(planes.screen[i], view.screen[i], sizeof planes.screen[i]);
        planes.screen[i][3] += margin_of(view.screen[i], runs.centre, runs.half);
    }
    // 1e-3 besides: w is a distance in the game's units, and libgxm's clamp of w is 1e-5.
    const float w = margin_of(view.w, runs.centre, runs.half) + 1e-3f;
    std::memcpy(planes.w_front, view.w, sizeof view.w);
    std::memcpy(planes.w_behind, view.w, sizeof view.w);
    planes.w_front[3] -= w;
    planes.w_behind[3] += w;
    return planes;
}

// dot(g, (centre, 1)) and the most it can differ from that within the box.
inline void reach(const float g[4], const float centre[3], const float half[3], float& middle, float& spread) {
    middle = g[0] * centre[0] + g[1] * centre[1] + g[2] * centre[2] + g[3];
    spread = std::fabs(g[0]) * half[0] + std::fabs(g[1]) * half[1] + std::fabs(g[2]) * half[2];
}

enum class Side { kBehind, kAcross, kInFront, kOutside };

// Where the box lies: behind the eye, on the eye's plane, in front of it, or in front of it and outside the pixels.
Side side_of(const Planes& planes, const float centre[3], const float half[3]) {
    float middle, spread;
    reach(planes.w_behind, centre, half, middle, spread);
    if (middle + spread < 0) return Side::kBehind;
    reach(planes.w_front, centre, half, middle, spread);
    if (!(middle - spread > 0)) return Side::kAcross;
    for (const auto& plane : planes.screen) {
        reach(plane, centre, half, middle, spread);
        if (middle + spread < 0) return Side::kOutside;
    }
    return Side::kInFront;
}

#if !JET2_RUNS_NEON
// Whether every triangle of run `lane` of `group` faces away: for each unit normal n in the cone and point p of the box,
// n . (eye.xyz - eye.w p) is below -kFacingSine times the longest eye.xyz - eye.w p, and then some for the floats.
bool faces_away(const RunGroup& group, uint32_t lane, const float eye[4], float eye_size) {
    const float cos = group.cone_cos[lane];
    if (!(cos > -1)) return false;
    const float ew = eye[3];
    const float vx = eye[0] - ew * group.centre[0][lane], vy = eye[1] - ew * group.centre[1][lane],
                vz = eye[2] - ew * group.centre[2][lane];
    const float length2 = vx * vx + vy * vy + vz * vz;
    const float length = std::sqrt(length2);
    const float along = vx * group.axis[0][lane] + vy * group.axis[1][lane] + vz * group.axis[2][lane];
    // the largest n . v over the cone
    const float most = along >= length * cos
                           ? length
                           : along * cos + std::sqrt(std::max(length2 - along * along, 0.0f)) * group.cone_sin[lane];
    const float offset = ew >= 0 ? group.offset_min[lane] : group.offset_max[lane];
    const float radius = group.radius[lane];
    const float centre_size = std::fabs(group.centre[0][lane]) + std::fabs(group.centre[1][lane]) +
                              std::fabs(group.centre[2][lane]);
    const float margin = kFacingSine * (length + std::fabs(ew) * radius) +
                         4e-6f * (eye_size + std::fabs(ew) * (centre_size + radius));
    return most - ew * offset < -margin;
}

#endif

#if JET2_RUNS_NEON
// ---- four runs at a time --------------------------------------------------------------------------------------------
// The tests above, lane by lane, over a group's four runs. The planes are used as they are, and the magnitudes of their
// normals, made once a draw.

struct Planes4 {
    const Planes& planes;
    float size[6][3];   // |g.xyz| of w_behind, w_front and the four screen planes
    explicit Planes4(const Planes& of) : planes(of) {
        for (int i = 0; i < 6; ++i)
            for (int k = 0; k < 3; ++k) size[i][k] = std::fabs(plane(i)[k]);
    }
    const float* plane(int i) const { return i == 0 ? planes.w_behind : i == 1 ? planes.w_front : planes.screen[i - 2]; }
};

struct Boxes4 {
    float32x4_t centre[3], half[3];
    explicit Boxes4(const RunGroup& group) {
        for (int k = 0; k < 3; ++k) {
            centre[k] = vld1q_f32(group.centre[k]);
            half[k] = vld1q_f32(group.half[k]);
        }
    }
};

// reach() of one plane for the four boxes.
inline void reach4(const Planes4& planes, int i, const Boxes4& box, float32x4_t& middle, float32x4_t& spread) {
    const float* const g = planes.plane(i);
    middle = vmlaq_n_f32(vmlaq_n_f32(vmlaq_n_f32(vdupq_n_f32(g[3]), box.centre[0], g[0]), box.centre[1], g[1]),
                         box.centre[2], g[2]);
    spread = vmlaq_n_f32(vmlaq_n_f32(vmulq_n_f32(box.half[0], planes.size[i][0]), box.half[1], planes.size[i][1]),
                         box.half[2], planes.size[i][2]);
}

// side_of() for the four: `gone` where kBehind or kOutside, `front` where kInFront or kOutside.
inline void sides4(const Planes4& planes, const Boxes4& box, uint32x4_t& gone, uint32x4_t& front) {
    const float32x4_t zero = vdupq_n_f32(0);
    float32x4_t middle, spread;
    reach4(planes, 0, box, middle, spread);
    const uint32x4_t behind = vcltq_f32(vaddq_f32(middle, spread), zero);
    reach4(planes, 1, box, middle, spread);
    front = vbicq_u32(vcgtq_f32(vsubq_f32(middle, spread), zero), behind);
    reach4(planes, 2, box, middle, spread);
    uint32x4_t outside = vcltq_f32(vaddq_f32(middle, spread), zero);
    for (int i = 3; i < 6; ++i) {
        reach4(planes, i, box, middle, spread);
        outside = vorrq_u32(outside, vcltq_f32(vaddq_f32(middle, spread), zero));
    }
    gone = vorrq_u32(behind, vandq_u32(front, outside));
}

// The square root: the estimate of 1 / sqrt(x), two Newton steps, times x. 0 where x is not above 0; NaN where x is
// infinite, which every comparison of the caller takes as "may show".
inline float32x4_t sqrt4(float32x4_t x) {
    float32x4_t r = vrsqrteq_f32(x);
    r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(x, r), r));
    r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(x, r), r));
    const float32x4_t zero = vdupq_n_f32(0);
    return vbslq_f32(vcgtq_f32(x, zero), vmulq_f32(x, r), zero);
}

// faces_away() for the four.
inline uint32x4_t faces_away4(const RunGroup& group, const Boxes4& box, const float eye[4], float eye_size) {
    const float ew = eye[3], ew_size = std::fabs(ew);
    float32x4_t v[3], length2 = vdupq_n_f32(0), along = vdupq_n_f32(0), centre_size = vdupq_n_f32(0);
    for (int k = 0; k < 3; ++k) {
        v[k] = vsubq_f32(vdupq_n_f32(eye[k]), vmulq_n_f32(box.centre[k], ew));
        length2 = vmlaq_f32(length2, v[k], v[k]);
        along = vmlaq_f32(along, v[k], vld1q_f32(group.axis[k]));
        centre_size = vaddq_f32(centre_size, vabsq_f32(box.centre[k]));
    }
    const float32x4_t length = sqrt4(length2), cos = vld1q_f32(group.cone_cos);
    // the largest n . v over the cone
    const float32x4_t across = sqrt4(vsubq_f32(length2, vmulq_f32(along, along)));
    const float32x4_t beside = vmlaq_f32(vmulq_f32(along, cos), across, vld1q_f32(group.cone_sin));
    const float32x4_t most = vbslq_f32(vcgeq_f32(along, vmulq_f32(length, cos)), length, beside);
    const float32x4_t offset = vld1q_f32(ew >= 0 ? group.offset_min : group.offset_max);
    const float32x4_t radius = vld1q_f32(group.radius);
    const float32x4_t turn = vmulq_n_f32(vmlaq_n_f32(length, radius, ew_size), kFacingSine);
    const float32x4_t floats =
        vmulq_n_f32(vmlaq_n_f32(vdupq_n_f32(eye_size), vaddq_f32(centre_size, radius), ew_size), 4e-6f);
    const uint32x4_t away = vcltq_f32(vsubq_f32(most, vmulq_n_f32(offset, ew)),
                                      vsubq_f32(vdupq_n_f32(0), vaddq_f32(turn, floats)));
    return vandq_u32(away, vcgtq_f32(cos, vdupq_n_f32(-1)));
}

// Bit n: lane n of the mask.
inline uint32_t bits4(uint32x4_t mask) {
    static const uint32_t kBits[4] = {1, 2, 4, 8};
    const uint32x4_t bits = vandq_u32(mask, vld1q_u32(kBits));
    const uint32x2_t pairs = vpadd_u32(vget_low_u32(bits), vget_high_u32(bits));
    return vget_lane_u32(vpadd_u32(pairs, pairs), 0);
}
#endif

#if !JET2_RUNS_NEON
inline void set_bit(uint32_t* mask, uint32_t n) { mask[n / 32] |= 1u << (n % 32); }
#endif

}  // namespace

bool test_runs(const MeshRuns& runs, const RunView& view, uint32_t* mask, RunCounts& counts) {
    std::memset(mask, 0, kRunWords * sizeof *mask);
    const Planes planes = planes_of(runs, view);
    const Side mesh = side_of(planes, runs.centre, runs.half);
    if (mesh == Side::kBehind || mesh == Side::kOutside) {
        counts.outside_runs += runs.count;
        counts.outside_triangles += runs.triangles;
        return false;
    }
    const float eye_size = std::fabs(view.eye[0]) + std::fabs(view.eye[1]) + std::fabs(view.eye[2]) +
                           std::fabs(view.eye[3]);
#if JET2_RUNS_NEON
    const Planes4 planes4(planes);
    bool any = false;
    // the last run's triangles may be fewer than the others'
    uint32_t last_first, last_end;
    runs.triangles_of(runs.count - 1, last_first, last_end);
    const uint32_t short_of = runs.run_triangles - (last_end - last_first);
    for (uint32_t g = 0; g < (runs.count + 3) / 4; ++g) {
        const RunGroup& group = runs.groups[g];
        jet2gxm::prefetch_ahead(&group);
        const Boxes4 box(group);
        const uint32_t lanes = runs.count - 4 * g;   // of this group that are runs
        const uint32_t valid = lanes >= 4 ? 15u : (1u << lanes) - 1;
        uint32x4_t gone4, front4;
        sides4(planes4, box, gone4, front4);
        const uint32_t gone = bits4(gone4) & valid;
        uint32_t away = 0;
        if (view.facing != 0 && (bits4(vbicq_u32(front4, gone4)) & valid) != 0)
            away = bits4(vandq_u32(vbicq_u32(front4, gone4), faces_away4(group, box, view.eye, eye_size))) & valid;
        const uint32_t drawn = valid & ~(gone | away);
        mask[g / 8] |= drawn << (4 * (g % 8));
        any |= drawn != 0;
        const bool holds_last = lanes <= 4;
        const auto count = [&](uint32_t which, uint32_t& of_runs, uint32_t& of_triangles) {
            const uint32_t n = static_cast<uint32_t>(__builtin_popcount(which));
            of_runs += n;
            of_triangles += n * runs.run_triangles;
            if (holds_last && (which >> (lanes - 1) & 1) != 0) of_triangles -= short_of;
        };
        count(gone, counts.outside_runs, counts.outside_triangles);
        count(away, counts.facing_runs, counts.facing_triangles);
    }
#else
    bool any = false;
    for (uint32_t k = 0; k < runs.count; ++k) {
        const RunGroup& group = runs.groups[k / 4];
        const uint32_t lane = k % 4;
        if (lane == 0) jet2gxm::prefetch_ahead(&group);
        const float centre[3] = {group.centre[0][lane], group.centre[1][lane], group.centre[2][lane]};
        const float half[3] = {group.half[0][lane], group.half[1][lane], group.half[2][lane]};
        const Side side = side_of(planes, centre, half);
        uint32_t first, last;
        runs.triangles_of(k, first, last);
        if (side == Side::kBehind || side == Side::kOutside) {
            ++counts.outside_runs;
            counts.outside_triangles += last - first;
        } else if (side == Side::kInFront && view.facing != 0 && faces_away(group, lane, view.eye, eye_size)) {
            ++counts.facing_runs;
            counts.facing_triangles += last - first;
        } else {
            set_bit(mask, k);
            any = true;
        }
    }
#endif
    return any;
}

uint32_t run_ranges(const MeshRuns& runs, const uint32_t* mask, uint32_t gap, DrawRange* out, uint32_t most) {
    uint32_t ranges = 0;
    for (uint32_t word = 0; word * 32 < runs.count; ++word) {
        for (uint32_t bits = mask[word]; bits != 0; bits &= bits - 1) {
            const uint32_t k = word * 32 + static_cast<uint32_t>(__builtin_ctz(bits));
            uint32_t first, last;
            runs.triangles_of(k, first, last);
            const DrawRange range = runs.indices_of(first, last);
            if (ranges != 0) {
                DrawRange& before = out[ranges - 1];
                // a strip's neighbours share two indices
                if (range.first <= before.first + before.count + gap || ranges == most) {
                    before.count = range.first + range.count - before.first;
                    continue;
                }
            }
            out[ranges++] = range;
        }
    }
    return ranges;
}

uint32_t vertices_left_out(const MeshRuns& runs, const DrawRange* ranges, uint32_t range_count,
                           std::vector<uint8_t>& scratch) {
    const std::vector<uint32_t>& indices = runs.indices;
    uint32_t highest = 0;
    for (const uint32_t index : indices) highest = std::max(highest, index);
    scratch.assign(static_cast<size_t>(highest) + 1, 0);
    // bit 0: a drawn triangle uses it; bit 1: a left out one does
    const auto mark = [&](uint32_t first, uint32_t end, uint8_t bit) {
        for (uint32_t i = first; i < end; ++i) scratch[indices[i]] |= bit;
    };
    uint32_t at = 0;   // the first index after the ranges so far
    for (uint32_t r = 0; r < range_count; ++r) {
        if (ranges[r].first > at) mark(at, ranges[r].first, 2);
        mark(ranges[r].first, ranges[r].first + ranges[r].count, 1);
        at = ranges[r].first + ranges[r].count;
    }
    if (at < indices.size()) mark(at, static_cast<uint32_t>(indices.size()), 2);
    return static_cast<uint32_t>(std::count(scratch.begin(), scratch.end(), uint8_t{2}));
}

}  // namespace jet2::gxm
