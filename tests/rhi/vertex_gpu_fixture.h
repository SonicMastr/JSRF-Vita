#pragma once
#include <doctest/doctest.h>
#include <xshader/glsl_vertex.h>
#include <xplat/xplat.h>
#include <array>
#include <cmath>
#include <limits>
#include "gles2/gl_context.h"
#include "gles2/gl_api.h"
#include "rhi_test_helpers.h"
#include "../xplat/headless.h"

namespace vertex_test {
using namespace xshader;
namespace gl = rhi::gl;
namespace gles2 = rhi::gles2;

// Actual driver arithmetic, with synthetic geometry independent of oPos.
// Constant per-vertex results avoid interpolation masking instruction errors.
class GpuFixture {
public:
    GpuFixture() {
        uint32_t flags = XPLAT_WINDOW_HIDDEN;
#if !defined(__vita__)
        flags |= XPLAT_WINDOW_OPENGL_ES;
#endif
        window_ = xplat_window_create_ex("vertex lowering test", 16, 16, flags);
        if (skip_without_video(window_)) return;
        REQUIRE_MESSAGE(window_, xplat_last_error());
        std::string reason;
        context_ = gles2::create_context(window_, {}, reason);
        if (!context_ && rhi_test::gles2_unavailable(reason)) { MESSAGE(reason); return; }
        REQUIRE_MESSAGE(context_, reason);
        REQUIRE_MESSAGE(gl::load_functions(gl_, [](void* user, const char* name) {
            return static_cast<gles2::GlContext*>(user)->proc_address(name);
        }, context_.get(), reason), reason);
        gl_.GenTextures(1, &texture_);
        gl_.BindTexture(gl::TEXTURE_2D, texture_);
        gl_.TexImage2D(gl::TEXTURE_2D, 0, gl::RGBA, 8, 8, 0, gl::RGBA, gl::UNSIGNED_BYTE, nullptr);
        gl_.GenFramebuffers(1, &framebuffer_);
        gl_.BindFramebuffer(gl::FRAMEBUFFER, framebuffer_);
        gl_.FramebufferTexture2D(gl::FRAMEBUFFER, gl::COLOR_ATTACHMENT0, gl::TEXTURE_2D, texture_, 0);
        REQUIRE(gl_.CheckFramebufferStatus(gl::FRAMEBUFFER) == gl::FRAMEBUFFER_COMPLETE);
        gl_.GenBuffers(1, &buffer_);
        gl_.BindBuffer(gl::ARRAY_BUFFER, buffer_);
        const float corners[] = {-1,-1, 1,-1, -1,1, -1,1, 1,-1, 1,1};
        gl_.BufferData(gl::ARRAY_BUFFER, sizeof corners, corners, gl::STATIC_DRAW);
        gl_.EnableVertexAttribArray(0);
        gl_.VertexAttribPointer(0, 2, gl::FLOAT, 0, 0, nullptr);
        gl_.Viewport(0, 0, 8, 8);
        gl_.Disable(gl::DEPTH_TEST); gl_.Disable(gl::BLEND); gl_.Disable(gl::CULL_FACE);
        available = true;
    }
    ~GpuFixture() {
        if (program_) { gl_.Finish(); gl_.DeleteProgram(program_); }
        if (buffer_) gl_.DeleteBuffers(1, &buffer_);
        if (framebuffer_) gl_.DeleteFramebuffers(1, &framebuffer_);
        if (texture_) gl_.DeleteTextures(1, &texture_);
        context_.reset(); xplat_window_destroy(window_);
    }
    bool available = false;
    float constants[192][4]{};
    VertexIn inputs;
    VertexGlslLimits limits;
    float encode_scale = 0.125f;
    // Exact mode (bounded vertex arithmetic, M16 GPU vertex-cost note): the
    // shader compares the selected output with the CPU reference uploaded as a
    // uniform, so a pixel lane is 255 only when the GPU float equals run()'s
    // bit for bit (an equality, so -0 equals +0). NaN references are refused.
    bool exact = false;

    void check(const Program& program, Output selected, bool classify_nan = false) {
        // Reserve location zero for synthetic corners in this test only.
        limits.attributes = 7;
        if (selected == Output::Pts || selected == Output::B0 || selected == Output::B1)
            limits.auxiliary_outputs = true;
        std::string reason;
        REQUIRE_MESSAGE(build_glsl_vertex(program, limits, lowered_, reason), reason);
        struct PairScope {
            gles2::GlContext& context;
            explicit PairScope(gles2::GlContext& value) : context(value) { context.begin_shader_pair(); }
            ~PairScope() { context.end_shader_pair(); }
        } pair(*context_);
        std::string vertex = "#version 100\n" + lowered_.source;
        vertex += "attribute vec2 probe_corner;\nuniform vec4 probe_encoding;\nuniform vec4 probe_expected;\n"
                  "varying vec4 probe_result;\n"
                  "void main() {\nvec4 result_pos, result_d0, result_d1;\n"
                  "vec4 result_uv0, result_uv1, result_uv2, result_uv3;\nfloat result_fog;\n";
        if (lowered_.auxiliary_outputs) vertex += "vec4 result_pts, result_b0, result_b1;\n";
        vertex += "nv2a_vertex(result_pos, result_d0, result_d1, result_uv0, result_uv1, result_uv2, result_uv3, result_fog";
        if (lowered_.auxiliary_outputs) vertex += ", result_pts, result_b0, result_b1";
        vertex += ");\ngl_Position = vec4(probe_corner, 0.0, 1.0);\nvec4 selected = ";
        const char* value = nullptr;
        switch (selected) {
        case Output::Pos: value = "result_pos"; break;
        case Output::D0: value = "result_d0"; break;
        case Output::D1: value = "result_d1"; break;
        case Output::T0: value = "result_uv0"; break;
        case Output::T1: value = "result_uv1"; break;
        case Output::T2: value = "result_uv2"; break;
        case Output::T3: value = "result_uv3"; break;
        case Output::Fog: value = "vec4(result_fog)"; break;
        case Output::Pts: value = "result_pts"; break;
        case Output::B0: value = "result_b0"; break;
        case Output::B1: value = "result_b1"; break;
        default: FAIL("output is not observable"); return;
        }
        vertex += std::string(value) + ";\n";
        if (exact)
            vertex += "probe_result = vec4(equal(selected, probe_expected));\n}\n";
        else if (classify_nan)
            vertex += "probe_result = vec4(selected.x != selected.x ? 1.0 : 0.0, selected.y != selected.y ? 1.0 : 0.0,"
                      " selected.z != selected.z ? 1.0 : 0.0, selected.w != selected.w ? 1.0 : 0.0);\n}\n";
        else vertex += "probe_result = clamp(selected * probe_encoding.x + 0.5, 0.0, 1.0);\n}\n";
        const auto vert = shader(gl::VERTEX_SHADER, vertex.c_str());
        const char* fragment = "#version 100\nprecision highp float;\nvarying vec4 probe_result;\n"
                               "void main() { gl_FragColor = probe_result; }\n";
        const auto frag = shader(gl::FRAGMENT_SHADER, fragment);
        if (program_) { gl_.Finish(); gl_.DeleteProgram(program_); }
        program_ = gl_.CreateProgram();
        REQUIRE(program_);
        gl_.AttachShader(program_, vert); gl_.AttachShader(program_, frag);
        gl_.BindAttribLocation(program_, 0, "probe_corner");
        for (size_t i = 0; i < lowered_.inputs.size(); ++i)
            gl_.BindAttribLocation(program_, gl::GLuint(i + 1), ("nv_input_" + std::to_string(lowered_.inputs[i])).c_str());
        gl_.LinkProgram(program_);
        gl_.DeleteShader(vert); gl_.DeleteShader(frag);
        gl::GLint linked = 0; gl_.GetProgramiv(program_, gl::LINK_STATUS, &linked);
        char log[4096]{}; gl_.GetProgramInfoLog(program_, sizeof log, nullptr, log);
        REQUIRE_MESSAGE(linked, log);
        check_current(program, selected, classify_nan);
    }

    void check_current(const Program& program, Output selected, bool classify_nan = false) {
        gl_.UseProgram(program_);
        const auto special_location = gl_.GetUniformLocation(program_, "nv_special");
        const float special[] = {std::numeric_limits<float>::quiet_NaN(),
            std::numeric_limits<float>::infinity(),-std::numeric_limits<float>::infinity(),
            std::numeric_limits<float>::max()};
        if (special_location != -1) gl_.Uniform4fv(special_location,1,special);
        const auto encoding = gl_.GetUniformLocation(program_, "probe_encoding");
        const float scale[] = {encode_scale, 0, 0, 0};
        if (encoding != -1) gl_.Uniform4fv(encoding, 1, scale);
        for (size_t i = 0; i < lowered_.inputs.size(); ++i) {
            gl_.DisableVertexAttribArray(gl::GLuint(i + 1));
            gl_.VertexAttrib4fv(gl::GLuint(i + 1), inputs.v[lowered_.inputs[i]]);
        }
        for (const auto slot : lowered_.constants) {
            const auto location = gl_.GetUniformLocation(program_, ("nv_constant_" + std::to_string(slot)).c_str());
            if (location != -1) gl_.Uniform4fv(location, 1, constants[slot]);
        }
        if (lowered_.relative_constants) {
            // Relative programs read the whole array (bare name: vitaGL notes).
            const auto array = gl_.GetUniformLocation(program_, "nv_constants");
            REQUIRE(array != -1);
            gl_.Uniform4fv(array, 192, &constants[0][0]);
        }
        // CPU sees the same declaration contract as the GPU: missing inputs
        // are all zero, not the FLOATn padded (0,0,0,1) of a declared stream.
        auto in = inputs;
        for (int i = 0; i < 16; ++i)
            if (!(limits.declared_inputs & (1u << i)))
                for (float& component : in.v[i]) component = 0;
        VertexOut reference;
        const char* unsupported = nullptr;
        auto reference_program = program;
        auto reference_selected = selected;
        if (selected == Output::B0 || selected == Output::B1 || selected == Output::Pts) {
            // Facts 3/4: these output registers cannot be source operands or
            // alias r12. Swapping whole output destinations preserves every
            // mask/reset/dual-issue operation while observing B via clamped
            // D0, or raw Pts via T0. No wider CPU vertex layout is needed.
            reference_selected = selected == Output::Pts ? Output::T0 : Output::D0;
            for (auto& ins : reference_program.code) {
                if (ins.output == selected) ins.output = reference_selected;
                else if (ins.output == reference_selected) ins.output = selected;
            }
        }
        REQUIRE_MESSAGE(run(reference_program, constants, in, reference, &unsupported), (unsupported ? unsupported : "run failed"));
        const float* expected = reference.pos;
        if (reference_selected == Output::D0) expected = reference.d0;
        if (reference_selected == Output::D1) expected = reference.d1;
        if (reference_selected >= Output::T0 && reference_selected <= Output::T3)
            expected = reference.t[size_t(reference_selected) - size_t(Output::T0)];
        if (exact) {
            float expected_values[4];
            for (size_t lane = 0; lane < 4; ++lane) {
                expected_values[lane] = selected == Output::Fog ? reference.fog : expected[lane];
                REQUIRE_FALSE(std::isnan(expected_values[lane]));
            }
            const auto location = gl_.GetUniformLocation(program_, "probe_expected");
            REQUIRE(location != -1);
            gl_.Uniform4fv(location, 1, expected_values);
        }
        gl_.ClearColor(0, 0, 0, 0); gl_.Clear(gl::COLOR_BUFFER_BIT);
        gl_.DrawArrays(gl::TRIANGLES, 0, 6);
        std::array<uint8_t, 4> pixel{};
        gl_.ReadPixels(4, 4, 1, 1, gl::RGBA, gl::UNSIGNED_BYTE, pixel.data());
        REQUIRE(gl_.GetError() == 0);
        for (size_t lane = 0; lane < 4; ++lane) {
            const float value = selected == Output::Fog ? reference.fog : expected[lane];
            if (exact) {
                CAPTURE(lane); CAPTURE(value); CAPTURE(pixel[lane]);
                CHECK(pixel[lane] == 255);
                continue;
            }
            REQUIRE((classify_nan || !std::isnan(value)));
            const float encoded = classify_nan ? (std::isnan(value) ? 1.0f : 0.0f)
                                               : std::min(1.0f, std::max(0.0f, value * encode_scale + 0.5f));
            CAPTURE(lane); CAPTURE(value); CAPTURE(pixel[lane]);
            CHECK(std::abs(int(pixel[lane]) - int(std::lround(encoded * 255))) <= 2);
        }
    }
private:
    gl::GLuint shader(gl::GLenum type, const char* source) {
        // Match Programs::compile_pair's stage profile; pair mode alone does
        // not disable Vita's default fast-math for NV2A vertex arithmetic.
        context_->shader_compiler_stage(type == gl::VERTEX_SHADER, true);
        const auto id = gl_.CreateShader(type); REQUIRE(id);
        gl_.ShaderSource(id, 1, &source, nullptr); gl_.CompileShader(id);
        gl::GLint compiled = 0; gl_.GetShaderiv(id, gl::COMPILE_STATUS, &compiled);
        char log[4096]{}; gl_.GetShaderInfoLog(id, sizeof log, nullptr, log);
        REQUIRE_MESSAGE(compiled, log);
        return id;
    }
    xplat_window* window_ = nullptr;
    std::unique_ptr<gles2::GlContext> context_;
    gl::Functions gl_{};
    VertexGlsl lowered_;
    gl::GLuint buffer_ = 0, texture_ = 0, framebuffer_ = 0, program_ = 0;
};
} // namespace vertex_test
