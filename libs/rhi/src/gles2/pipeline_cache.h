#pragma once
#include "gles2/gl_api.h"
#include "gles2/state_cache_control.h"
#include <rhi/draw_types.h>

namespace rhi::gles2 {

// One exact pipeline shadow per render-thread owner. draw_types.cpp's equality
// names every field: blend enable/factors/op, color mask, depth enable/func/write,
// stencil enable/func/ref/read/write masks/three ops, cull mode and front face.
// It compares no floats or padding. Clear and present write masks/state outside
// the draw setter, so their callers must invalidate before the next draw.
class PipelineCache {
public:
    void invalidate() { valid_ = false; }

    template<class Apply>
    void apply(const gl::Functions& functions, const void* context, const PipelineState& state, Apply&& action) {
#if JSRF_GLES2_STATE_CACHE
        if (valid_ && functions_ == &functions && context_ == context && state_ == state) return;
        action();
        state_ = state;
        functions_ = &functions;
        context_ = context;
        valid_ = true;
#else
        (void)functions;
        (void)context;
        (void)state;
        action();
#endif
    }

private:
    [[maybe_unused]] PipelineState state_{};
    [[maybe_unused]] const gl::Functions* functions_ = nullptr;
    [[maybe_unused]] const void* context_ = nullptr;
    bool valid_ = false;
};

} // namespace rhi::gles2
