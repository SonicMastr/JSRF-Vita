#pragma once
#include <doctest/doctest.h>
#include <xplat/xplat.h>
#include <xshader/combiner.h>
#include <array>
#include <cmath>
#include <cstring>
#include "gles2/combiner_source.h"
#include "gles2/stage_source.h"
#include "gles2/gl_context.h"
#include "gles2/gl_api.h"
#include "rhi_test_helpers.h"
#include "../xplat/headless.h"

namespace combiner_test {
using namespace rhi;
namespace cmb = xshader::combiner;

struct PixelInputs {
    float diffuse[4] = {0.27f, 0.61f, 0.83f, 0.5f};
    float specular[4] = {0.19f, 0.31f, 0.47f, 0.3f};
    float uv[4][4] = {{0.25f, 0.75f, 0.3f, 1}, {0.4f, 0.2f, 0.7f, 1},
                      {0.6f, 0.4f, 0.1f, 1}, {0.8f, 0.6f, 0.9f, 1}};
    std::array<std::array<uint8_t, 4>, 4> texels{{{{32, 96, 160, 224}}, {{192, 128, 64, 32}},
                                               {{64, 192, 96, 128}}, {{128, 64, 192, 96}}}};
    uint32_t texture_size = 1;
    std::array<std::array<uint8_t, 16>, 4> patterns{}; // 2x2 tightly packed RGBA, when texture_size is two.
};

inline cmb::Vec4 vector(const float* values) { return {values[0], values[1], values[2], values[3]}; }
inline cmb::Config cpu_config(const DrawCall& draw) {
    cmb::Config cfg;
    const auto& values = draw.combiner;
    cfg.stage_count = values.stage_count;
    cfg.mux_msb = (values.flags & kCombinerMuxMsb) != 0;
    cfg.unique_c0 = (values.flags & kCombinerUniqueC0) != 0;
    cfg.unique_c1 = (values.flags & kCombinerUniqueC1) != 0;
    cfg.specular_enable = (values.flags & kCombinerSpecular) != 0;
    cfg.input_texture = values.flags & 0x00FF0000;
    for (int i = 0; i < 8; ++i) {
        cfg.rgb_inputs[i] = values.rgb_inputs[i]; cfg.rgb_outputs[i] = values.rgb_outputs[i];
        cfg.alpha_inputs[i] = values.alpha_inputs[i]; cfg.alpha_outputs[i] = values.alpha_outputs[i];
        cfg.c0[i] = vector(values.c0[i]); cfg.c1[i] = vector(values.c1[i]);
    }
    cfg.final_abcd = values.final_abcd; cfg.final_efg = values.final_efg;
    cfg.final_c0 = vector(values.final_c0); cfg.final_c1 = vector(values.final_c1);
    cfg.fog_color = vector(values.fog_color);
    std::memcpy(cfg.bump, values.bump, sizeof cfg.bump);
    for (int i = 0; i < 4; ++i) cfg.texture_modes |= values.texture_modes[i] << (i * 5);
    return cfg;
}

inline cmb::Vec4 reference(const DrawCall& draw, const PixelInputs& values) {
    const auto cfg = cpu_config(draw);
    cmb::Inputs in;
    in.v0 = vector(values.diffuse); in.v1 = vector(values.specular);
    cmb::stage_values(cfg, values.uv, [&](int stage, float u, float v) {
        if ((draw.program.combiner_textures & (1u << stage)) == 0) return cmb::Vec4{1, 1, 1, 1};
        const uint8_t* texel = values.texels[size_t(stage)].data();
        if (values.texture_size == 2) {
            const int x = std::min(1, std::max(0, int(std::floor(u * 2))));
            const int y = std::min(1, std::max(0, int(std::floor(v * 2))));
            texel = values.patterns[size_t(stage)].data() + 4 * (y * 2 + x);
        }
        return cmb::Vec4{texel[0] / 255.0f, texel[1] / 255.0f, texel[2] / 255.0f, texel[3] / 255.0f};
    }, in.t);
    return cmb::run(cfg, in);
}

// A real ES2 context, RGBA8 render target and constant-input triangle. Every
// generated fragment is compiled by the driver and its center pixel read back.
// This checks arithmetic/rendered behavior, not emitted-text snapshots.
class GpuFixture {
public:
    GpuFixture() {
        uint32_t window_flags = XPLAT_WINDOW_HIDDEN;
#if !defined(__vita__)
        window_flags |= XPLAT_WINDOW_OPENGL_ES;
#endif
        window_ = xplat_window_create_ex("combiner source test", 16, 16, window_flags);
        if (skip_without_video(window_)) return;
        REQUIRE_MESSAGE(window_, xplat_last_error());
        std::string err;
        context_ = gles2::create_context(window_, {}, err);
        if (!context_ && rhi_test::gles2_unavailable(err)) { MESSAGE(err); return; }
        REQUIRE_MESSAGE(context_, err);
        REQUIRE_MESSAGE(gl::load_functions(gl_, [](void* user, const char* name) {
            return static_cast<gles2::GlContext*>(user)->proc_address(name);
        }, context_.get(), err), err);
        gl_.GenTextures(5, textures_.data());
        for (int i = 0; i < 5; ++i) {
            gl_.BindTexture(gl::TEXTURE_2D, textures_[size_t(i)]);
            gl_.TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MIN_FILTER, gl::NEAREST);
            gl_.TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MAG_FILTER, gl::NEAREST);
            gl_.TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_S, gl::CLAMP_TO_EDGE);
            gl_.TexParameteri(gl::TEXTURE_2D, gl::TEXTURE_WRAP_T, gl::CLAMP_TO_EDGE);
        }
        gl_.BindTexture(gl::TEXTURE_2D, textures_[0]);
        gl_.TexImage2D(gl::TEXTURE_2D, 0, gl::RGBA, 8, 8, 0, gl::RGBA, gl::UNSIGNED_BYTE, nullptr);
        gl_.GenFramebuffers(1, &framebuffer_);
        gl_.BindFramebuffer(gl::FRAMEBUFFER, framebuffer_);
        gl_.FramebufferTexture2D(gl::FRAMEBUFFER, gl::COLOR_ATTACHMENT0, gl::TEXTURE_2D, textures_[0], 0);
        REQUIRE(gl_.CheckFramebufferStatus(gl::FRAMEBUFFER) == gl::FRAMEBUFFER_COMPLETE);
        gl_.GenBuffers(1, &vertices_);
        gl_.BindBuffer(gl::ARRAY_BUFFER, vertices_);
        // Keep the synthetic constant inputs inside clip bounds. The Vita
        // driver clips oversized triangles before interpolation (M15 notes).
        const float triangles[] = {-1, -1, 1, -1, -1, 1, -1, 1, 1, -1, 1, 1};
        gl_.BufferData(gl::ARRAY_BUFFER, sizeof triangles, triangles, gl::STATIC_DRAW);
        gl_.EnableVertexAttribArray(0);
        gl_.VertexAttribPointer(0, 2, gl::FLOAT, 0, 0, nullptr);
        gl_.Viewport(0, 0, 8, 8);
        gl_.Disable(gl::DEPTH_TEST); gl_.Disable(gl::BLEND); gl_.Disable(gl::CULL_FACE);
        available = true;
    }
    ~GpuFixture() {
        if (program_) gl_.DeleteProgram(program_);
        if (vertices_) gl_.DeleteBuffers(1, &vertices_);
        if (framebuffer_) gl_.DeleteFramebuffers(1, &framebuffer_);
        if (textures_[0]) gl_.DeleteTextures(5, textures_.data());
        context_.reset(); xplat_window_destroy(window_);
    }
    bool available = false;

    // `direct_reads` builds the source with non-dependent reads (spec M16-D2b): every LOD-free bit, since the fixture's
    // lod_bias is 0, and the unit-q bit of each stage whose coordinates have w = 1 in `inputs`, which is when the
    // backend's producer (unwritten_texture_w) would set it.
    void compile(const DrawCall& draw, bool stage_program = false, bool direct_reads = false,
                 const PixelInputs& inputs = {}) {
        struct PairScope {
            gles2::GlContext& context;
            explicit PairScope(gles2::GlContext& value) : context(value) { context.begin_shader_pair(); }
            ~PairScope() { context.end_shader_pair(); }
        } pair(*context_);
        std::string fragment, reason;
        auto stage_key = gles2::make_stage_key(draw.program);
        auto combiner_key = gles2::make_combiner_key(draw);
        if (direct_reads) {
            uint8_t unit_q = 0;
            for (unsigned stage = 0; stage < 4; ++stage)
                if (inputs.uv[stage][3] == 1.0f) unit_q = uint8_t(unit_q | (1u << stage));
            gles2::set_direct_reads(stage_key, 15);
            gles2::set_direct_reads(combiner_key, 15, unit_q);
        }
        const bool built = stage_program ? gles2::build_stage_source(stage_key, fragment, reason) :
                                           gles2::build_combiner_source(combiner_key, fragment, reason);
        REQUIRE_MESSAGE(built, reason);
        const char* vertex_source = R"GLSL(#version 100
#ifdef GL_ES
precision highp float;
#endif
attribute vec2 corner;
uniform vec4 test_diffuse, test_specular;
uniform vec4 test_uv0, test_uv1, test_uv2, test_uv3;
// vitaGL translates one varying declaration into one semantic macro.
// Comma-separated names become macro arguments (M16 device profile note).
varying vec4 frag_diffuse;
varying vec4 frag_specular;
varying vec4 frag_uv0;
varying vec4 frag_uv1;
varying vec4 frag_uv2;
varying vec4 frag_uv3;
void main() {
  gl_Position = vec4(corner, 0.0, 1.0);
  frag_diffuse = test_diffuse; frag_specular = test_specular;
  frag_uv0 = test_uv0; frag_uv1 = test_uv1; frag_uv2 = test_uv2; frag_uv3 = test_uv3;
}
)GLSL";
        const auto vertex = shader(gl::VERTEX_SHADER, vertex_source);
        const auto pixel = shader(gl::FRAGMENT_SHADER, fragment.c_str());
        if (program_) gl_.DeleteProgram(program_);
        program_ = gl_.CreateProgram();
        gl_.AttachShader(program_, vertex); gl_.AttachShader(program_, pixel);
        gl_.BindAttribLocation(program_, 0, "corner"); gl_.LinkProgram(program_);
        gl_.DeleteShader(vertex); gl_.DeleteShader(pixel);
        gl::GLint linked = 0;
        gl_.GetProgramiv(program_, gl::LINK_STATUS, &linked);
        char log[4096]{}; gl_.GetProgramInfoLog(program_, sizeof log, nullptr, log);
        REQUIRE_MESSAGE(linked, log);
    }

    std::array<uint8_t, 4> render(const DrawCall& draw, const PixelInputs& values) {
        gl_.UseProgram(program_);
        uniform("test_diffuse", 1, values.diffuse); uniform("test_specular", 1, values.specular);
        uniform("test_uv0", 1, values.uv[0]); uniform("test_uv1", 1, values.uv[1]);
        uniform("test_uv2", 1, values.uv[2]); uniform("test_uv3", 1, values.uv[3]);
        const auto& cfg = draw.combiner;
        // Individually named uniforms avoid optimized array extents and
        // Vita's bare-name-only lookup (driver note §2).
        for (int i = 0; i < 8; ++i) {
            uniform("stage_c0_" + std::to_string(i), 1, cfg.c0[i]);
            uniform("stage_c1_" + std::to_string(i), 1, cfg.c1[i]);
        }
        uniform("final_c0", 1, cfg.final_c0); uniform("final_c1", 1, cfg.final_c1);
        uniform("fog_color", 1, cfg.fog_color);
        const float zero[4]{}; uniform("lod_bias", 1, zero);
        const float alpha[4] = {float(draw.program.alpha_test), draw.pixel_uniforms.alpha_ref, 0, 0};
        uniform("alpha_test", 1, alpha);
        for (int i = 0; i < 4; ++i) {
            uniform("bump_" + std::to_string(i), 1, cfg.bump[i]);
            gl_.ActiveTexture(gl::TEXTURE0 + uint32_t(i));
            gl_.BindTexture(gl::TEXTURE_2D, textures_[size_t(i + 1)]);
            const uint8_t* bytes = values.texture_size == 2 ? values.patterns[size_t(i)].data()
                                                          : values.texels[size_t(i)].data();
            gl_.TexImage2D(gl::TEXTURE_2D, 0, gl::RGBA, gl::GLsizei(values.texture_size),
                           gl::GLsizei(values.texture_size), 0, gl::RGBA, gl::UNSIGNED_BYTE, bytes);
            gl_.Uniform1i(gl_.GetUniformLocation(program_, ("stage_texture" + std::to_string(i)).c_str()), i);
        }
        gl_.ClearColor(0, 0, 0, 0); gl_.Clear(gl::COLOR_BUFFER_BIT);
        gl_.DrawArrays(gl::TRIANGLES, 0, 6);
        std::array<uint8_t, 4> pixel{};
        gl_.ReadPixels(4, 4, 1, 1, gl::RGBA, gl::UNSIGNED_BYTE, pixel.data());
        REQUIRE(gl_.GetError() == 0); // GL_NO_ERROR
        return pixel;
    }
    // Both settings of JSRF_GLES2_NONDEPENDENT_READS must draw what the CPU reference computes.
    void check(const DrawCall& draw, const PixelInputs& inputs = {}) {
        for (const bool direct_reads : {false, true}) {
            CAPTURE(direct_reads);
            compile(draw, false, direct_reads, inputs);
            check_current(draw, inputs);
        }
    }
    void check_current(const DrawCall& draw, const PixelInputs& inputs) {
        const auto expected = reference(draw, inputs);
        const float color[4] = {expected.r, expected.g, expected.b, expected.a};
        const auto actual = render(draw, inputs);
        for (size_t i = 0; i < 4; ++i) {
            CAPTURE(i); CAPTURE(actual[i]); CAPTURE(color[i]);
            CHECK(std::abs(int(actual[i]) - int(std::lround(color[i] * 255))) <= 2);
        }
    }
private:
    gl::GLuint shader(gl::GLenum type, const char* source) {
        const auto id = gl_.CreateShader(type);
        gl_.ShaderSource(id, 1, &source, nullptr); gl_.CompileShader(id);
        gl::GLint compiled = 0; gl_.GetShaderiv(id, gl::COMPILE_STATUS, &compiled);
        char log[4096]{}; gl_.GetShaderInfoLog(id, sizeof log, nullptr, log);
        REQUIRE_MESSAGE(compiled, log);
        return id;
    }
    void uniform(const std::string& name, gl::GLsizei count, const float* values) {
        gl_.Uniform4fv(gl_.GetUniformLocation(program_, name.c_str()), count, values);
    }
    xplat_window* window_ = nullptr;
    std::unique_ptr<gles2::GlContext> context_;
    gl::Functions gl_{};
    std::array<gl::GLuint, 5> textures_{};
    gl::GLuint framebuffer_ = 0, vertices_ = 0, program_ = 0;
};
} // namespace combiner_test
