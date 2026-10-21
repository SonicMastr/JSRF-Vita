#include "gxm/m17/fixed_cull.h"

#include <cmath>
#include <cstring>

namespace rhi::gxm::m17 {

namespace {

// The floor below which a corner's w counts as at or behind the camera, and the margin's relative and absolute parts:
// the GPU computes each clip coordinate with a few float roundings (relative error about 2^-22 of the terms), so a
// relative margin of 2^-10 cannot be crossed by rounding.
constexpr float kMinW = 1.0f / 1024.0f;
constexpr float kRelativeMargin = 1.0f / 1024.0f;
constexpr float kAbsoluteMargin = 1.0f / 1048576.0f;

bool beyond(float distance, float a, float b) {
    return distance > kRelativeMargin * (std::fabs(a) + std::fabs(b)) + kAbsoluteMargin;
}

}  // namespace

bool position_box(const uint8_t* run, size_t bytes, const VertexLayout& layout, PositionBox& box) {
    const VertexAttribute* position = nullptr;
    for (uint8_t a = 0; a < layout.count && a < 8; ++a)
        if (layout.attributes[a].slot == AttribSlot::Position) position = &layout.attributes[a];
    if (!run || !position || (position->type != AttribType::Float3 && position->type != AttribType::Float4)) return false;
    const size_t stride = layout.stride;
    if (stride == 0 || size_t(position->offset) + 12 > stride || bytes < stride) return false;
    bool first = true;
    for (size_t vertex = 0; vertex + stride <= bytes; vertex += stride) {
        float p[3];
        std::memcpy(p, run + vertex + position->offset, sizeof p);
        for (int k = 0; k < 3; ++k) {
            if (!std::isfinite(p[k])) return false;
            if (first || p[k] < box.lo[k]) box.lo[k] = p[k];
            if (first || p[k] > box.hi[k]) box.hi[k] = p[k];
        }
        first = false;
    }
    return true;
}

bool box_outside_clip(const PositionBox& box, const float m[16]) {
    // One flag per side plane: still possibly beyond it at every corner seen so far.
    bool right = true, left = true, top = true, bottom = true;
    for (int corner = 0; corner < 8; ++corner) {
        const float x = (corner & 1) ? box.hi[0] : box.lo[0];
        const float y = (corner & 2) ? box.hi[1] : box.lo[1];
        const float z = (corner & 4) ? box.hi[2] : box.lo[2];
        // Row vectors: clip column c = x m[c] + y m[4 + c] + z m[8 + c] + m[12 + c].
        const float cx = x * m[0] + y * m[4] + z * m[8] + m[12];
        const float cy = x * m[1] + y * m[5] + z * m[9] + m[13];
        const float cw = x * m[3] + y * m[7] + z * m[11] + m[15];
        if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(cw) || !(cw > kMinW)) return false;
        right = right && beyond(cx - cw, cx, cw);
        left = left && beyond(-cx - cw, cx, cw);
        top = top && beyond(cy - cw, cy, cw);
        bottom = bottom && beyond(-cy - cw, cy, cw);
        if (!(right || left || top || bottom)) return false;
    }
    return true;
}

}  // namespace rhi::gxm::m17
