#pragma once
// M16-D4: GL uniforms belong to a linked program and persist across bindings
// (GLES2 2.10.4). Compare bits, so signed zero and NaN payloads are preserved.
#include "gles2/gl_api.h"
#include <array>
#include <cstring>

namespace rhi { struct DrawCall; }
namespace rhi::gles2 {
struct FixedProgram;
template <size_t Count> struct UniformValue {
    bool changed(const float* values) {
        if (valid && std::memcmp(bits.data(), values, sizeof bits) == 0) return false;
        std::memcpy(bits.data(), values, sizeof bits);
        valid = true;
        return true;
    }
    std::array<float, Count> bits{};
    bool valid = false;
};
struct DrawUniformCache {
    std::array<UniformValue<4>, 42> vectors;
    std::array<UniformValue<16>, 5> blocks;
    std::array<UniformValue<32>, 6> arrays;
};
void upload_draw_uniforms(const gl::Functions&, const FixedProgram&, const DrawCall&);
}
