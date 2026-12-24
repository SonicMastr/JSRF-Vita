#include "runs.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

#include "prefetch.h"
// Four edges at once where there is NEON (the Vita; on a PC with tests/runs/neon_shim), else one by one.
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#define JET2_RUNS_NEON 1
#include <arm_neon.h>
#else
#define JET2_RUNS_NEON 0
#endif

namespace jet2::gxm {
namespace {

struct Vec {
    double x = 0, y = 0, z = 0;
};

// The smallest float not below v.
float up(double v) {
    float f = static_cast<float>(v);
    return f < v ? std::nextafterf(f, std::numeric_limits<float>::infinity()) : f;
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

}  // namespace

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
    runs->words.resize((RunSet::bytes_for(runs->count) + 3) / 4);   // zeroes
    auto* const set = reinterpret_cast<RunSet*>(runs->words.data());
    set->triangles = triangles;
    set->strip = strip;
    set->count = static_cast<uint16_t>(runs->count);
    set->run_triangles = static_cast<uint16_t>(size);
    auto* const records = reinterpret_cast<RunBytes*>(set + 1);
    Box mesh;
    std::vector<Box> boxes(runs->count);
    for (uint32_t k = 0; k < runs->count; ++k) {
        uint32_t first, last;
        runs->triangles_of(k, first, last);
        Box& run = boxes[k];
        for (uint32_t t = first; t < last; ++t) {
            const uint32_t at = strip ? t : t * 3;
            for (uint32_t corner = 0; corner < 3; ++corner) run.add(position(indices[at + corner]));
        }
        mesh.add(run.low);
        mesh.add(run.high);
    }
    mesh.store(runs->centre, runs->half);
    // The runs' boxes in steps of the mesh's, rounded outwards. The positions are floats, so the mesh's low is one.
    for (int axis = 0; axis < 3; ++axis) {
        const double low = (&mesh.low.x)[axis], high = (&mesh.high.x)[axis];
        set->origin[axis] = static_cast<float>(low);
        set->step[axis] = up((high - low) / 255.0);
        const double origin = set->origin[axis], step = set->step[axis];
        for (uint32_t k = 0; k < runs->count; ++k) {
            const Box& run = boxes[k];
            uint32_t from = 0, to = 0;   // a flat mesh: every position is the origin
            if (step > 0) {
                from = static_cast<uint32_t>(std::clamp(std::floor(((&run.low.x)[axis] - origin) / step), 0.0, 255.0));
                to = static_cast<uint32_t>(std::clamp(std::ceil(((&run.high.x)[axis] - origin) / step), 0.0, 255.0));
                while (from > 0 && origin + step * from > (&run.low.x)[axis]) --from;
                while (to < 255 && origin + step * to < (&run.high.x)[axis]) ++to;
            }
            records[k].low[axis] = static_cast<uint8_t>(from);
            records[k].high[axis] = static_cast<uint8_t>(to);
        }
    }
    if (settings.keep_indices) runs->indices.assign(indices, indices + index_count);
    return runs;
}

RunBox run_box_of(const MeshRuns* runs) {
    RunBox box;
    if (runs == nullptr) return box;
    std::memcpy(box.centre, runs->centre, sizeof box.centre);
    std::memcpy(box.half, runs->half, sizeof box.half);
    box.count = static_cast<uint16_t>(runs->count);
    box.order = runs->order;
    return box;
}

// ---- a draw ------------------------------------------------------------------------------------------------------

RunView run_view(const ClipRows& clip, const float viewport[4], const PixelRect& pixels) {
    RunView view;
    // The viewport's transform (state.cpp set_viewport): x = x0 + X/W * half_width, y = y0 - Y/W * half_height.
    const double half_width = viewport[2] * 0.5, half_height = viewport[3] * 0.5;
    const double x0 = viewport[0] + half_width, y0 = viewport[1] + half_height;
    float* const by_axis[4] = {view.x, view.y, view.z, view.one};
    for (int k = 0; k < 4; ++k) {
        const double x = clip.x[k] * half_width, y = -clip.y[k] * half_height, w = clip.w[k];
        by_axis[k][0] = static_cast<float>(x + w * (x0 - pixels.left));
        by_axis[k][1] = static_cast<float>(-(x + w * (x0 - pixels.right)));
        by_axis[k][2] = static_cast<float>(y + w * (y0 - pixels.top));
        by_axis[k][3] = static_cast<float>(-(y + w * (y0 - pixels.bottom)));
        view.w[k] = static_cast<float>(w);
    }
    return view;
}

// The margins for rounding: a float transform errs by some 1e-7 of its terms; 1e-5 of the largest terms the mesh can
// give covers it, the GPU's too. w's has 1e-3 besides: w is a distance in the game's units, and libgxm's clamp of w is
// 1e-5.
//
// A run is left out where a plane's largest value over its box is below the margin's negative: behind the eye (w), or,
// for a box in front of the eye, outside one edge.

namespace {

constexpr float kMargin = 1e-5f, kWMargin = 1e-3f;

// The w plane over the mesh's box: where the box lies against the eye's plane, and w's margin.
MeshSide eye_side(const RunBox& box, const RunView& view, float& margin) {
    const float* const g = view.w;
    const float* const c = box.centre;
    const float* const h = box.half;
    const float middle = g[0] * c[0] + g[1] * c[1] + g[2] * c[2] + g[3];
    const float spread = std::fabs(g[0]) * h[0] + std::fabs(g[1]) * h[1] + std::fabs(g[2]) * h[2];
    const float terms = std::fabs(g[0] * c[0]) + std::fabs(g[1] * c[1]) + std::fabs(g[2] * c[2]) + std::fabs(g[3]);
    margin = (terms + spread) * kMargin + kWMargin;
    if (middle + spread + margin < 0) return MeshSide::kOut;
    return middle - spread - margin > 0 ? MeshSide::kWhole : MeshSide::kCross;
}

}  // namespace

#if !JET2_RUNS_NEON

MeshTest test_mesh(const RunBox& box, const RunView& view) {
    MeshTest mesh;
    mesh.side = eye_side(box, view, mesh.w_margin);
    const float* const c = box.centre;
    const float* const h = box.half;
    bool out = false, inside = true;
    for (int i = 0; i < 4; ++i) {
        const float x = view.x[i], y = view.y[i], z = view.z[i], one = view.one[i];
        const float middle = x * c[0] + y * c[1] + z * c[2] + one;
        const float spread = std::fabs(x) * h[0] + std::fabs(y) * h[1] + std::fabs(z) * h[2];
        const float terms = std::fabs(one) + spread + std::fabs(x) * std::fabs(c[0]) + std::fabs(y) * std::fabs(c[1]) +
                            std::fabs(z) * std::fabs(c[2]);
        mesh.edge_margin[i] = terms * kMargin;
        const float base = middle + mesh.edge_margin[i];
        out |= base + spread < 0;
        inside &= !(base - spread < 0);
    }
    if (mesh.side != MeshSide::kWhole) return mesh;   // behind the eye, or across its plane: the edges do not say
    // In front of the eye. A run is left out only where it is outside one edge, which no part of the box's runs can be
    // while the whole box is on the inner side of every edge.
    mesh.side = out ? MeshSide::kOut : inside ? MeshSide::kWhole : MeshSide::kCut;
    return mesh;
}

#else

MeshTest test_mesh(const RunBox& box, const RunView& view) {
    static_assert(sizeof(RunBox) == 28, "eight floats are read from its start");
    MeshTest mesh;
    mesh.side = eye_side(box, view, mesh.w_margin);
    const float32x4_t c = vld1q_f32(box.centre);   // x, y, z, then half x
    const float32x4_t h = vld1q_f32(box.half);     // x, y, z, then count and order
    const float32x4_t x = vld1q_f32(view.x), y = vld1q_f32(view.y), z = vld1q_f32(view.z), one = vld1q_f32(view.one);
    const float32x4_t ax = vabsq_f32(x), ay = vabsq_f32(y), az = vabsq_f32(z), ac = vabsq_f32(c);
    float32x4_t middle = vmlaq_lane_f32(one, x, vget_low_f32(c), 0);
    middle = vmlaq_lane_f32(middle, y, vget_low_f32(c), 1);
    middle = vmlaq_lane_f32(middle, z, vget_high_f32(c), 0);
    float32x4_t spread = vmulq_lane_f32(ax, vget_low_f32(h), 0);
    spread = vmlaq_lane_f32(spread, ay, vget_low_f32(h), 1);
    spread = vmlaq_lane_f32(spread, az, vget_high_f32(h), 0);
    float32x4_t terms = vaddq_f32(vabsq_f32(one), spread);
    terms = vmlaq_lane_f32(terms, ax, vget_low_f32(ac), 0);
    terms = vmlaq_lane_f32(terms, ay, vget_low_f32(ac), 1);
    terms = vmlaq_lane_f32(terms, az, vget_high_f32(ac), 0);
    const float32x4_t margin = vmulq_n_f32(terms, kMargin);
    vst1q_f32(mesh.edge_margin, margin);
    if (mesh.side != MeshSide::kWhole) return mesh;   // behind the eye, or across its plane: the edges do not say
    const float32x4_t base = vaddq_f32(middle, margin), zero = vdupq_n_f32(0);
    const uint32x4_t out = vcltq_f32(vaddq_f32(base, spread), zero);
    const uint32x4_t not_inside = vcltq_f32(vsubq_f32(base, spread), zero);
    // lane 0: an edge the box is outside of; lane 1: an edge it is not inside of
    uint32_t flags[2];
    vst1_u32(flags, vpmax_u32(vorr_u32(vget_low_u32(out), vget_high_u32(out)),
                              vorr_u32(vget_low_u32(not_inside), vget_high_u32(not_inside))));
    mesh.side = flags[0] ? MeshSide::kOut : flags[1] ? MeshSide::kCut : MeshSide::kWhole;
    return mesh;
}

#endif

// ---- the runs --------------------------------------------------------------------------------------------------------
// A run's box is in steps of the mesh's (MeshRuns::origin, step), so the planes are taken into steps once for the mesh.
// A plane's largest value over a box is then, along each axis, its coefficient times the box's high side where the
// coefficient is above 0, and times its low side where it is below. Of the eye's plane two are tested: w, whose largest
// value below 0 means behind, and -w, whose largest value below 0 means in front.

namespace {

#if !JET2_RUNS_NEON

// A plane in steps, its coefficients split by their signs.
struct Steps {
    float one, low[3], high[3];
};

Steps in_steps(float x, float y, float z, float one, const RunSet& runs) {
    const float g[3] = {x, y, z};
    Steps out;
    out.one = one + x * runs.origin[0] + y * runs.origin[1] + z * runs.origin[2];
    for (int k = 0; k < 3; ++k) {
        const float per_step = g[k] * runs.step[k];
        out.low[k] = std::min(per_step, 0.0f);
        out.high[k] = std::max(per_step, 0.0f);
    }
    return out;
}

inline float largest(const Steps& plane, const RunBytes& box) {
    float low = plane.one, high = plane.high[0] * box.high[0];
    for (int k = 0; k < 3; ++k) low += plane.low[k] * box.low[k];
    for (int k = 1; k < 3; ++k) high += plane.high[k] * box.high[k];
    return low + high;
}

// Bit n of `gone` (words of 32) for run n that shows nothing.
template <bool kInFront>
void test_boxes(const RunSet& runs, const RunView& view, const MeshTest& mesh, uint32_t* gone) {
    Steps edges[4];
    for (int i = 0; i < 4; ++i)
        edges[i] = in_steps(view.x[i], view.y[i], view.z[i], view.one[i] + mesh.edge_margin[i], runs);
    Steps eye[2];   // behind, and in front
    for (int i = 0; !kInFront && i < 2; ++i) {
        const float sign = i == 0 ? 1.0f : -1.0f;
        eye[i] = in_steps(sign * view.w[0], sign * view.w[1], sign * view.w[2], sign * view.w[3] + mesh.w_margin, runs);
    }
    for (uint32_t k = 0; k < runs.count; ++k) {
        const RunBytes& box = runs.boxes()[k];
        bool outside = false;
        for (const Steps& edge : edges) outside |= largest(edge, box) < 0;
        if (!kInFront) outside = largest(eye[0], box) < 0 || (outside && largest(eye[1], box) < 0);
        if (outside) gone[k / 32] |= 1u << (k % 32);
    }
}

#else

// The four edges in steps, a lane an edge.
struct Edges4 {
    float32x4_t one, low[3], high[3];
};
// The eye's two planes in steps: lane 0 w (behind), lane 1 -w (in front).
struct Eye2 {
    float32x2_t one, low[3], high[3];
};

// The 8 bytes of a run's record. On the Vita said in the instruction itself: of vld1_u8, with the halves converted
// apart, clang makes two core loads and a round trip through the stack, and a NEON load straight after a core store
// waits for it.
inline uint8x8_t load_record(const uint8_t* at) {
#if defined(__arm__)
    uint8x8_t bytes;
    __asm__("vld1.8 {%P0}, [%1]" : "=w"(bytes) : "r"(at), "m"(*reinterpret_cast<const uint8_t(*)[8]>(at)));
    return bytes;
#else
    return vld1_u8(at);
#endif
}

// Bit n of `gone` (words of 32) for run n that shows nothing. `gone` is zeroed by the caller.
template <bool kInFront>
void test_boxes(const RunSet& runs, const RunView& view, const MeshTest& mesh, uint32_t* gone) {
    Edges4 edges;
    {
        const float32x4_t zero = vdupq_n_f32(0);
        const float32x4_t g[3] = {vld1q_f32(view.x), vld1q_f32(view.y), vld1q_f32(view.z)};
        edges.one = vaddq_f32(vld1q_f32(view.one), vld1q_f32(mesh.edge_margin));
        for (int k = 0; k < 3; ++k) {
            edges.one = vmlaq_n_f32(edges.one, g[k], runs.origin[k]);
            const float32x4_t per_step = vmulq_n_f32(g[k], runs.step[k]);
            edges.low[k] = vminq_f32(per_step, zero);
            edges.high[k] = vmaxq_f32(per_step, zero);
        }
    }
    Eye2 eye;
    if (!kInFront) {
        static const float kSigns[2] = {1, -1};
        const float32x2_t signs = vld1_f32(kSigns), zero = vdup_n_f32(0);
        const float at_origin = view.w[0] * runs.origin[0] + view.w[1] * runs.origin[1] + view.w[2] * runs.origin[2] +
                                view.w[3];
        eye.one = vadd_f32(vmul_n_f32(signs, at_origin), vdup_n_f32(mesh.w_margin));
        for (int k = 0; k < 3; ++k) {
            const float32x2_t per_step = vmul_n_f32(signs, view.w[k] * runs.step[k]);
            eye.low[k] = vmin_f32(per_step, zero);
            eye.high[k] = vmax_f32(per_step, zero);
        }
    }
    static const uint32_t kFirstLane[2] = {~0u, 0};
    const uint32x2_t first_lane = vld1_u32(kFirstLane);
    const float32x2_t zero = vdup_n_f32(0);
    const auto* at = reinterpret_cast<const uint8_t*>(runs.boxes());
    for (uint32_t word = 0; word * 32 < runs.count; ++word) {
        const uint32_t n = std::min(runs.count - word * 32, 32u);
        uint32x2_t bits = vdup_n_u32(0), weight = vdup_n_u32(1);
        for (uint32_t j = 0; j < n; ++j, at += sizeof(RunBytes)) {
            __builtin_prefetch(at + 2 * jet2gxm::kCacheLine);
            const uint16x8_t bytes = vmovl_u8(load_record(at));   // low x y z, high x y z, two of the next
            const float32x4_t first = vcvtq_f32_u32(vmovl_u16(vget_low_u16(bytes)));    // low x y z, high x
            const float32x4_t second = vcvtq_f32_u32(vmovl_u16(vget_high_u16(bytes)));  // high y z
            const float32x2_t low_xy = vget_low_f32(first), low_z_high_x = vget_high_f32(first),
                              high_yz = vget_low_f32(second);
            // two sums side by side, so that neither waits for every product before it
            float32x4_t low = vmlaq_lane_f32(edges.one, edges.low[0], low_xy, 0);
            float32x4_t high = vmulq_lane_f32(edges.high[0], low_z_high_x, 1);
            low = vmlaq_lane_f32(low, edges.low[1], low_xy, 1);
            high = vmlaq_lane_f32(high, edges.high[1], high_yz, 0);
            low = vmlaq_lane_f32(low, edges.low[2], low_z_high_x, 0);
            high = vmlaq_lane_f32(high, edges.high[2], high_yz, 1);
            const float32x4_t most = vaddq_f32(low, high);
            float32x2_t least = vmin_f32(vget_low_f32(most), vget_high_f32(most));
            least = vpmin_f32(least, least);
            uint32x2_t out = vclt_f32(least, zero);   // outside an edge, in both lanes
            if (!kInFront) {
                float32x2_t w_low = vmla_lane_f32(eye.one, eye.low[0], low_xy, 0);
                float32x2_t w_high = vmul_lane_f32(eye.high[0], low_z_high_x, 1);
                w_low = vmla_lane_f32(w_low, eye.low[1], low_xy, 1);
                w_high = vmla_lane_f32(w_high, eye.high[1], high_yz, 0);
                w_low = vmla_lane_f32(w_low, eye.low[2], low_z_high_x, 0);
                w_high = vmla_lane_f32(w_high, eye.high[2], high_yz, 1);
                const uint32x2_t side = vclt_f32(vadd_f32(w_low, w_high), zero);   // behind, in front
                const uint32x2_t either = vand_u32(side, vorr_u32(out, first_lane));   // behind, in front and outside
                out = vpmax_u32(either, either);
            }
            bits = vorr_u32(bits, vand_u32(out, weight));
            weight = vshl_n_u32(weight, 1);
        }
        gone[word] = vget_lane_u32(bits, 0);
    }
}

#endif

}  // namespace

bool test_runs(const RunSet& runs, const RunView& view, const MeshTest& mesh, uint32_t* mask, RunCounts& counts) {
    const uint32_t words = (runs.count + 31) / 32;
    std::memset(mask, 0, words * sizeof *mask);
    if (mesh.side == MeshSide::kWhole || mesh.side == MeshSide::kCut)
        test_boxes<true>(runs, view, mesh, mask);
    else
        test_boxes<false>(runs, view, mesh, mask);
    // mask holds the runs that are gone: turned into those that are drawn
    uint32_t gone = 0;
    bool any = false;
    const uint32_t last = runs.count - 1;
    const bool last_gone = (mask[last / 32] >> (last % 32) & 1) != 0;
#if defined(__clang__)
#pragma clang loop vectorize(disable)   // a few words: in core registers, without the way to the NEON unit and back
#endif
    for (uint32_t word = 0; word < words; ++word) {
        const uint32_t lanes = runs.count - word * 32;
        const uint32_t valid = lanes >= 32 ? ~0u : (1u << lanes) - 1;
        gone += static_cast<uint32_t>(__builtin_popcount(mask[word]));
        mask[word] = valid & ~mask[word];
        any |= mask[word] != 0;
    }
    counts.outside_runs += gone;
    counts.outside_triangles += gone * runs.run_triangles;
    if (last_gone) {   // the last run's triangles may be fewer than the others'
        uint32_t first, end;
        runs.triangles_of(last, first, end);
        counts.outside_triangles -= runs.run_triangles - (end - first);
    }
    return any;
}

uint32_t run_ranges(const RunSet& runs, const uint32_t* mask, uint32_t gap, DrawRange* out, uint32_t most) {
    uint32_t ranges = 0;
    for (uint32_t word = 0; word * 32 < runs.count; ++word) {
        // the set bits a row of neighbours at a time
        for (uint32_t bits = mask[word]; bits != 0;) {
            const uint32_t at = static_cast<uint32_t>(__builtin_ctz(bits));
            const uint32_t above = ~(bits >> at);
            const uint32_t length = above != 0 ? static_cast<uint32_t>(__builtin_ctz(above)) : 32;
            bits = at + length >= 32 ? 0 : bits & (~0u << (at + length));
            const uint32_t first = (word * 32 + at) * uint32_t{runs.run_triangles};
            const uint32_t last = std::min<uint32_t>(first + length * runs.run_triangles, runs.triangles);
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
