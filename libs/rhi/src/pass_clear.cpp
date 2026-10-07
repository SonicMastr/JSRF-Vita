#include "pass_clear.h"

namespace rhi::detail {

ClearOp first_use_clear(const ClearOp& clear, bool& color_written, bool& depth_written) {
    ClearOp what = clear;
    if (!color_written && !what.color) {
        what.color = true;
        what.rgba[0] = what.rgba[1] = what.rgba[2] = 0.0f;
        what.rgba[3] = 1.0f;
    }
    if (!depth_written) {
        if (!what.depth) {
            what.depth = true;
            what.z = 1.0f;
        }
        if (!what.stencil) {
            what.stencil = true;
            what.s = 0;
        }
    }
    color_written = true;
    depth_written = true;
    return what;
}

}  // namespace rhi::detail
