#include "view_cull.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>

namespace jet2::device {

namespace {

constexpr float kLargestW = 1e15f;   // past this rcc's clamp at 5.4e-20 begins to matter

// k[0]*x + k[1]*y + k[2]*z + c over the box (w is 1 there, and folded into c).
struct Form {
    float k[3];
    float c;
};

Form form_of(const AffineLane & lane) { return { { lane.k[0], lane.k[1], lane.k[2] }, lane.k[3] + lane.k[4] }; }

// a * p + b * q
Form mix(float a, const Form & p, float b, const Form & q) {
    Form out;
    for (int j = 0; j < 3; j++) out.k[j] = a * p.k[j] + b * q.k[j];
    out.c = a * p.c + b * q.c;
    return out;
}

// The least and the greatest value of an affine form on the box: at a corner, each axis picked by itself.
struct Range {
    float low, high;
};

Range range_of(const Form & f, const GeometryBounds & b) {
    Range r = { f.c, f.c };
    for (int j = 0; j < 3; j++) {
        const float a = f.k[j] * b.lo[j], z = f.k[j] * b.hi[j];
        r.low += std::min(a, z);
        r.high += std::max(a, z);
    }
    return r;
}

bool finite(const Range & r) { return isfinite(r.low) && isfinite(r.high); }

}  // namespace

void bound_geometry(GeometryBounds & out, const float * vertices, uint32_t count, uint16_t attributes) {
    out = GeometryBounds();
    if (!attributes || !count) return;
    out.attributes = attributes;
    uint32_t width = 0, position_at = 0;
    bool found = false;
    for (int k = 0; k < 16; k++) {
        if (!(attributes & (1 << k))) continue;
        if (!found) {   // the lowest: v0 where there is one
            out.position = static_cast<uint8_t>(k);
            position_at = width;
            found = true;
        }
        out.same |= uint64_t(15) << (4 * k);
        width += 4;
    }
    out.first.assign(vertices, vertices + width);
    // compared as bits: a NaN that is the same everywhere is the same, and then makes nothing provable
    for (uint32_t n = 1; n < count; n++) {
        const float * vertex = vertices + size_t(n) * width;
        uint32_t at = 0;
        for (int k = 0; k < 16; k++) {
            if (!(attributes & (1 << k))) continue;
            for (int l = 0; l < 4; l++)
                if (memcmp(&vertex[at + l], &vertices[at + l], 4) != 0) out.same &= ~(uint64_t(1) << (4 * k + l));
            at += 4;
        }
    }
    const float * first_position = vertices + position_at;
    for (int j = 0; j < 3; j++) out.lo[j] = out.hi[j] = first_position[j];
    for (uint32_t n = 0; n < count; n++) {
        const float * p = vertices + size_t(n) * width + position_at;
        if (!isfinite(p[0]) || !isfinite(p[1]) || !isfinite(p[2]) || p[3] != 1) return;
        for (int j = 0; j < 3; j++) {
            out.lo[j] = std::min(out.lo[j], p[j]);
            out.hi[j] = std::max(out.hi[j], p[j]);
        }
    }
    out.box = true;
}

CullVerdict judge_box(const AffineResult & rows, const GeometryBounds & bounds, const ScreenMap & map) {
    const float sx = map.screen[0], sy = map.screen[1], wide = map.screen[2], shift = map.screen[3];
    const float dx = map.half_pixel[0], dy = map.half_pixel[1];
    const float x_scale = map.row58[0], x_offset = map.row59[0];
    const float y_scale = map.row58[1], y_offset = map.row59[1];

    // the screen-space end and the epilogue as X = ax * r12.x + bx * w and Y = ay * r12.y + by * w (view_cull.h)
    const float ax = wide * sx * x_scale, bx = wide * (sx * x_offset + dx - 1) + shift;
    const float ay = -sy * y_scale, by = 1 - dy - sy * y_offset;
    // the same steps with magnitudes added where they could cancel, for the rounding of the GPU's floats
    const float big_bx = fabsf(wide) * (fabsf(sx * x_offset) + 1 + fabsf(dx)) + fabsf(shift);
    const float big_by = 1 + fabsf(dy) + fabsf(sy * y_offset);

    float reach[4] = { 1, 1, 1, 1 };   // the greatest |x|, |y|, |z| on the box, and w = 1
    for (int j = 0; j < 3; j++) reach[j] = std::max(fabsf(bounds.lo[j]), fabsf(bounds.hi[j]));
    auto magnitude = [&](const AffineLane & lane) {
        return lane.m[0] * reach[0] + lane.m[1] * reach[1] + lane.m[2] * reach[2] + lane.m[3] * reach[3] + lane.m[4];
    };
    const float m_w = magnitude(rows.w);
    const float e_x = fabsf(ax) * magnitude(rows.x) + big_bx * m_w;
    const float e_y = fabsf(ay) * magnitude(rows.y) + big_by * m_w;

    const Form w = form_of(rows.w);
    const Form x = mix(ax, form_of(rows.x), bx, w);
    const Form y = mix(ay, form_of(rows.y), by, w);
    const Range w_range = range_of(w, bounds);
    if (!isfinite(e_x) || !isfinite(e_y) || !isfinite(m_w) || !finite(w_range) || !finite(range_of(x, bounds)) ||
        !finite(range_of(y, bounds)) || fabsf(w_range.low) > kLargestW || fabsf(w_range.high) > kLargestW)
        return CullVerdict::kNotFinite;

    const float eye = kCullEye + kCullRounding * m_w;
    if (w_range.high < -eye) return CullVerdict::kBehind;
    if (!(w_range.low > eye)) return CullVerdict::kCrossing;

    const float margin_x = kCullRounding * (e_x + m_w) + kCullAbsolute;
    const float margin_y = kCullRounding * (e_y + m_w) + kCullAbsolute;
    if (range_of(mix(1, x, -kCullWiden, w), bounds).low > margin_x) return CullVerdict::kRight;
    if (range_of(mix(1, x, kCullWiden, w), bounds).high < -margin_x) return CullVerdict::kLeft;
    if (range_of(mix(1, y, -kCullWiden, w), bounds).low > margin_y) return CullVerdict::kTop;
    if (range_of(mix(1, y, kCullWiden, w), bounds).high < -margin_y) return CullVerdict::kBottom;
    return CullVerdict::kKept;
}

CullVerdict judge_draw(const CullDraw & draw) {
    if (!draw.program) return CullVerdict::kNoProgram;
    if (!draw.triangles) return CullVerdict::kNotTriangles;
    if (!draw.whole_picture) return CullVerdict::kPlaced;
    if (draw.feedback) return CullVerdict::kFeedback;
    const GeometryBounds * bounds = draw.bounds;
    if (!bounds || !bounds->box) return CullVerdict::kNoBox;

    AffineInputs inputs;
    inputs.position = bounds->position;
    inputs.attributes = bounds->attributes;
    inputs.same = bounds->same;
    inputs.attribute_values = bounds->first.data();
    inputs.other = draw.vertex_data;
    const AffineResult rows = affine_run(*draw.program, inputs, draw.constants, draw.map.row58, draw.map.row59);
    switch (rows.failure) {
    case AffineFailure::kEnd: return CullVerdict::kEnd;
    case AffineFailure::kOtherInput: return CullVerdict::kOtherInput;
    case AffineFailure::kUnknownLane: return CullVerdict::kUnknownLane;
    case AffineFailure::kNone: break;
    }
    return judge_box(rows, *bounds, draw.map);
}

const char * cull_mode_name(CullMode mode) {
    switch (mode) {
    case CullMode::kOff: return "off";
    case CullMode::kCount: return "count";
    case CullMode::kOn: return "on";
    case CullMode::kCheck: return "check";
    }
    return "?";
}

bool parse_cull_mode(const char * value, CullMode & mode) {
    for (CullMode m : { CullMode::kOff, CullMode::kCount, CullMode::kOn, CullMode::kCheck })
        if (!strcmp(value, cull_mode_name(m))) {
            mode = m;
            return true;
        }
    return false;
}

CullAction ViewCull::kept_draw(const CullDraw & draw) {
    if (mode == CullMode::kOff) return CullAction::kDraw;
    const CullVerdict verdict = judge_draw(draw);
    counts_.tried++;
    counts_.draws[static_cast<int>(verdict)]++;
    counts_.indices[static_cast<int>(verdict)] += draw.indices;
    if (!is_outside(verdict)) return CullAction::kDraw;
    if (mode == CullMode::kOn) return CullAction::kLeaveOut;
    return mode == CullMode::kCheck ? CullAction::kDrawMarked : CullAction::kDraw;
}

void ViewCull::add_time(uint64_t us) {
    counts_.timed++;
    counts_.time_us += us;
}

bool ViewCull::end_frame(uint64_t now_us, char * line, size_t size) {
    if (!since_us_) {   // the first frame only starts the clock
        counts_ = Counts();
        since_us_ = now_us;
        return false;
    }
    counts_.frames++;
    if (now_us - since_us_ < 1000000) return false;
    const double f = counts_.frames;
    const Counts & c = counts_;
    auto draws = [&](CullVerdict v) { return c.draws[static_cast<int>(v)] / f; };
    auto indices = [&](CullVerdict v) { return double(c.indices[static_cast<int>(v)]) / f; };
    double out_draws = 0, out_indices = 0;
    for (CullVerdict v : { CullVerdict::kLeft, CullVerdict::kRight, CullVerdict::kTop, CullVerdict::kBottom,
                           CullVerdict::kBehind }) {
        out_draws += draws(v);
        out_indices += indices(v);
    }
    const double each = c.timed ? double(c.time_us) / c.timed : 0;
    snprintf(line, size,
             "device: cull %s: %u frames; per frame: tried %.1f, outside %.1f draws %.0f indices (left %.1f/%.0f, "
             "right %.1f/%.0f, top %.1f/%.0f, bottom %.1f/%.0f, behind %.1f/%.0f), kept %.1f, crossing the eye %.1f; "
             "not tried: no program %.1f, not triangles %.1f, placed %.1f, feedback %.1f, no box %.1f, end %.1f, "
             "other input %.1f, unknown %.1f, not finite %.1f; test %.2f us a draw, %.2f ms a frame",
             cull_mode_name(mode), c.frames, c.tried / f, out_draws, out_indices, draws(CullVerdict::kLeft),
             indices(CullVerdict::kLeft), draws(CullVerdict::kRight), indices(CullVerdict::kRight),
             draws(CullVerdict::kTop), indices(CullVerdict::kTop), draws(CullVerdict::kBottom),
             indices(CullVerdict::kBottom), draws(CullVerdict::kBehind), indices(CullVerdict::kBehind),
             draws(CullVerdict::kKept), draws(CullVerdict::kCrossing), draws(CullVerdict::kNoProgram),
             draws(CullVerdict::kNotTriangles), draws(CullVerdict::kPlaced), draws(CullVerdict::kFeedback),
             draws(CullVerdict::kNoBox), draws(CullVerdict::kEnd), draws(CullVerdict::kOtherInput),
             draws(CullVerdict::kUnknownLane), draws(CullVerdict::kNotFinite), each, each * c.tried / f / 1000);
    counts_ = Counts();
    since_us_ = now_us;
    return true;
}

}  // namespace jet2::device
