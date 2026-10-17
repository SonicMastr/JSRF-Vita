#pragma once
#include "gles2/gl_api.h"
#include "gles2/state_cache_control.h"

namespace rhi::gles2 {

// Render-thread-only, one binding per Programs owner. Pinned vitaGL
// custom_shaders.c glUseProgram resets uniform dirty flags even for an equal
// program. An invalidation is required before any compiler/context hook or
// external public GL call can change the binding behind this owner.
class ProgramBindingCache {
public:
    void invalidate() { valid_ = false; }

    void bind(const gl::Functions& functions, const void* context, gl::GLuint program) {
#if JSRF_GLES2_STATE_CACHE
        if (valid_ && functions_ == &functions && context_ == context && program_ == program) return;
        functions.UseProgram(program);
        functions_ = &functions;
        context_ = context;
        program_ = program;
        valid_ = true;
#else
        (void)context;
        functions.UseProgram(program);
#endif
    }

private:
    [[maybe_unused]] const gl::Functions* functions_ = nullptr;
    [[maybe_unused]] const void* context_ = nullptr;
    [[maybe_unused]] gl::GLuint program_ = 0;
    bool valid_ = false;
};

} // namespace rhi::gles2
