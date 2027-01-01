#include "scenes.h"

#include <cstring>

namespace jet2::gxm {

SceneStart Scenes::begin(SurfaceState* colour, SurfaceState* depth, bool multisampled) {
    open_ = true;
    colour_ = colour;
    depth_ = depth;
    ++count_;

    SceneStart start;
    if (colour != nullptr && colour->pending_colour) {
        colour->pending_colour = false;
        start.colour_quad = true;
        std::memcpy(start.rgba, colour->rgba, sizeof start.rgba);
    }
    if (depth == nullptr) return start;

    const bool both = depth->pending_depth && depth->pending_stencil;
    start.load = depth->stored && depth->stored_multisampled == multisampled && !both;
    start.store = true;
    depth->stored = true;
    depth->stored_multisampled = multisampled;
    if (start.load) {
        // The other plane is kept, so the cleared one is drawn over the loaded values.
        start.depth_quad = depth->pending_depth;
        start.stencil_quad = depth->pending_stencil;
        start.z = depth->z;
        start.s = depth->stencil;
    } else {
        start.background_depth = depth->pending_depth ? depth->z : 0.0f;
        start.background_stencil = depth->pending_stencil ? depth->stencil : 0;
    }
    depth->pending_depth = depth->pending_stencil = false;
    return start;
}

bool Scenes::clear_colour(SurfaceState* target, const float rgba[4]) {
    if (open_ && target == colour_) return true;
    target->pending_colour = true;
    std::memcpy(target->rgba, rgba, sizeof target->rgba);
    return false;
}

bool Scenes::clear_depth(SurfaceState* target, bool depth, bool stencil, float z, uint8_t s) {
    if (open_ && target == depth_) return true;
    if (depth) {
        target->pending_depth = true;
        target->z = z;
    }
    if (stencil) {
        target->pending_stencil = true;
        target->stencil = s;
    }
    return false;
}

}  // namespace jet2::gxm
