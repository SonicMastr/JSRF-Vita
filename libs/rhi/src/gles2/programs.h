#pragma once
// The GLES2 backend's GPU programs (spec M13 §3, M15): the fixed vertex program linked with each pixel program (the
// stage program and the combiner program), and the present program that shows the back buffer. The GLSL ES 1.00
// sources are shaders/*.glsl, embedded at build time (libs/rhi/cmake/embed_glsl.cmake) and compiled when the backend
// starts. On the Vita, vitaGL compiles them through its GLSL-to-Cg translator and vitaShaRK (gles2/context_vita.cpp).
#include <string>

#include "gles2/gl_api.h"

namespace rhi::gles2 {

// Attribute locations: one per rhi::AttribSlot, location = the slot's value (draw_types.h), as in the HLSL program.
constexpr gl::GLuint kAttributeCount = 8;

// A linked fixed program and its uniform locations. A location is -1 when the program has no such uniform: the linker
// drops what a program never reads, and the stage program reads no combiner uniform.
struct FixedProgram {
    gl::GLuint id = 0;
    // The vertex program's (shaders/fixed.vert.glsl).
    gl::GLint world_view_proj = -1, world_view = -1, tex_matrix[2] = {-1, -1};
    gl::GLint light_direction = -1, light_diffuse = -1, light_ambient = -1;
    gl::GLint material_diffuse = -1, material_emissive = -1, ambient = -1;
    gl::GLint vertex_key0 = -1, vertex_key1 = -1;
    // Both pixel programs'.
    gl::GLint stage_texture[4] = {-1, -1, -1, -1};
    gl::GLint lod_bias = -1, alpha_test = -1;
    // The stage program's (shaders/stages.frag.glsl).
    gl::GLint stage_color[2] = {-1, -1}, stage_alpha[2] = {-1, -1};
    // The combiner program's (shaders/combiners.frag.glsl).
    gl::GLint rgb_inputs = -1, alpha_inputs = -1, rgb_outputs = -1, alpha_outputs = -1;
    gl::GLint stage_c0 = -1, stage_c1 = -1, final_c0 = -1, final_c1 = -1, fog_color = -1, bump = -1;
    gl::GLint final_abcd = -1, final_efg = -1, combiner_settings = -1, combiner_extras = -1, texture_modes = -1;
};

struct PresentProgram {
    gl::GLuint id = 0;
    gl::GLint back_buffer = -1;   // the sampler
};

class Programs {
public:
    explicit Programs(const gl::Functions& gl) : gl_(gl) {}
    ~Programs();
    Programs(const Programs&) = delete;
    Programs& operator=(const Programs&) = delete;

    // Compiles and links the three programs. False with the compiler's or linker's log in `err` on failure.
    bool create(std::string& err);
    const FixedProgram& stages() const { return stages_; }
    const FixedProgram& combiners() const { return combiners_; }
    const PresentProgram& present() const { return present_; }

private:
    bool link_fixed(const char* fragment_name, const char* fragment_source, FixedProgram& out, std::string& err);

    const gl::Functions& gl_;
    FixedProgram stages_;
    FixedProgram combiners_;
    PresentProgram present_;
};

}  // namespace rhi::gles2
