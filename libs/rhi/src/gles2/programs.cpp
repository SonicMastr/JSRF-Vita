#include "gles2/programs.h"

#include <vector>

#include "gles2_shaders.h"   // generated in the build tree by libs/rhi/cmake/embed_glsl.cmake

namespace rhi::gles2 {
namespace {

// Every program starts with this line: GLSL ES 1.00 (the OpenGL ES 2.0 shading language). vitaGL's translator accepts
// and skips it.
const char kVersion[] = "#version 100\n";

// The attribute names of shaders/fixed.vert.glsl, in AttribSlot order: each is bound to its slot's location.
const char* const kAttributeNames[kAttributeCount] = {"in_position", "in_normal", "in_diffuse", "in_specular",
                                                      "in_uv0",      "in_uv1",    "in_uv2",     "in_uv3"};

std::string info_log(const gl::Functions& gl, gl::GLuint object, bool is_program) {
    gl::GLint length = 0;
    if (is_program) {
        gl.GetProgramiv(object, gl::INFO_LOG_LENGTH, &length);
    } else {
        gl.GetShaderiv(object, gl::INFO_LOG_LENGTH, &length);
    }
    if (length <= 1) return "(no log)";
    std::vector<gl::GLchar> text(size_t(length), '\0');
    if (is_program) {
        gl.GetProgramInfoLog(object, length, nullptr, text.data());
    } else {
        gl.GetShaderInfoLog(object, length, nullptr, text.data());
    }
    return std::string(text.data());
}

// Compiles the concatenation of `parts`. 0 with the compiler's log in `err` on failure.
gl::GLuint compile(const gl::Functions& gl, gl::GLenum type, const char* name, std::vector<const char*> parts,
                   std::string& err) {
    const gl::GLuint shader = gl.CreateShader(type);
    gl.ShaderSource(shader, gl::GLsizei(parts.size()), parts.data(), nullptr);
    gl.CompileShader(shader);
    gl::GLint compiled = 0;
    gl.GetShaderiv(shader, gl::COMPILE_STATUS, &compiled);
    if (!compiled) {
        err = std::string("cannot compile ") + name + ": " + info_log(gl, shader, false);
        gl.DeleteShader(shader);
        return 0;
    }
    return shader;
}

// Links a program from two compiled shaders, binding `attributes` to locations 0, 1, ... first. The shaders are
// flagged for deletion at once: GL frees them with the program. 0 with the linker's log in `err` on failure.
gl::GLuint link(const gl::Functions& gl, const char* name, gl::GLuint vertex, gl::GLuint fragment,
                const char* const* attributes, gl::GLuint attribute_count, std::string& err) {
    const gl::GLuint program = gl.CreateProgram();
    gl.AttachShader(program, vertex);
    gl.AttachShader(program, fragment);
    for (gl::GLuint location = 0; location < attribute_count; ++location)
        gl.BindAttribLocation(program, location, attributes[location]);
    gl.LinkProgram(program);
    gl.DeleteShader(vertex);
    gl.DeleteShader(fragment);
    gl::GLint linked = 0;
    gl.GetProgramiv(program, gl::LINK_STATUS, &linked);
    if (!linked) {
        err = std::string("cannot link ") + name + ": " + info_log(gl, program, true);
        gl.DeleteProgram(program);
        return 0;
    }
    return program;
}

void find_uniforms(const gl::Functions& gl, FixedProgram& p) {
    const auto at = [&](const char* name) { return gl.GetUniformLocation(p.id, name); };
    p.world_view_proj = at("world_view_proj");
    p.world_view = at("world_view");
    p.tex_matrix[0] = at("tex_matrix0");
    p.tex_matrix[1] = at("tex_matrix1");
    p.light_direction = at("light_direction");
    p.light_diffuse = at("light_diffuse");
    p.light_ambient = at("light_ambient");
    p.material_diffuse = at("material_diffuse");
    p.material_emissive = at("material_emissive");
    p.ambient = at("ambient");
    p.vertex_key0 = at("vertex_key0");
    p.vertex_key1 = at("vertex_key1");
    p.stage_texture[0] = at("stage_texture0");
    p.stage_texture[1] = at("stage_texture1");
    p.stage_texture[2] = at("stage_texture2");
    p.stage_texture[3] = at("stage_texture3");
    p.lod_bias = at("lod_bias");
    p.alpha_test = at("alpha_test");
    p.stage_color[0] = at("stage_color0");
    p.stage_color[1] = at("stage_color1");
    p.stage_alpha[0] = at("stage_alpha0");
    p.stage_alpha[1] = at("stage_alpha1");
    // An array's location is its first element's; GLES2 accepts the name with or without "[0]".
    p.rgb_inputs = at("rgb_inputs[0]");
    p.alpha_inputs = at("alpha_inputs[0]");
    p.rgb_outputs = at("rgb_outputs[0]");
    p.alpha_outputs = at("alpha_outputs[0]");
    p.stage_c0 = at("stage_c0[0]");
    p.stage_c1 = at("stage_c1[0]");
    p.final_c0 = at("final_c0");
    p.final_c1 = at("final_c1");
    p.fog_color = at("fog_color");
    p.bump = at("bump[0]");
    p.final_abcd = at("final_abcd");
    p.final_efg = at("final_efg");
    p.combiner_settings = at("combiner_settings");
    p.combiner_extras = at("combiner_extras");
    p.texture_modes = at("texture_modes");
}

}  // namespace

Programs::~Programs() {
    if (stages_.id) gl_.DeleteProgram(stages_.id);
    if (combiners_.id) gl_.DeleteProgram(combiners_.id);
    if (present_.id) gl_.DeleteProgram(present_.id);
}

bool Programs::create(std::string& err) {
    using namespace generated;
    if (!link_fixed("the stage pixel program (stages.frag.glsl)", kStagesFrag, stages_, err)) return false;
    if (!link_fixed("the combiner pixel program (combiners.frag.glsl)", kCombinersFrag, combiners_, err)) return false;

    const gl::GLuint vertex = compile(gl_, gl::VERTEX_SHADER, "present.vert.glsl", {kVersion, kPresentVert}, err);
    if (!vertex) return false;
    const gl::GLuint fragment = compile(gl_, gl::FRAGMENT_SHADER, "present.frag.glsl", {kVersion, kPresentFrag}, err);
    if (!fragment) {
        gl_.DeleteShader(vertex);
        return false;
    }
    const char* const corner[1] = {"in_corner"};
    present_.id = link(gl_, "the present program", vertex, fragment, corner, 1, err);
    if (!present_.id) return false;
    present_.back_buffer = gl_.GetUniformLocation(present_.id, "back_buffer");
    return true;
}

// Each fixed program compiles its own copy of the vertex program rather than sharing one shader object: vitaGL
// translates a shader for the program it is linked into (its default VGL_MODE_POSTPONED, vitaGL.h), so a shared object
// is not something to rely on there.
bool Programs::link_fixed(const char* fragment_name, const char* fragment_source, FixedProgram& out,
                          std::string& err) {
    using namespace generated;
    const gl::GLuint vertex =
        compile(gl_, gl::VERTEX_SHADER, "the fixed vertex program (fixed.vert.glsl)", {kVersion, kCommon, kFixedVert}, err);
    if (!vertex) return false;
    const gl::GLuint fragment =
        compile(gl_, gl::FRAGMENT_SHADER, fragment_name, {kVersion, kCommon, kAlphaTest, fragment_source}, err);
    if (!fragment) {
        gl_.DeleteShader(vertex);
        return false;
    }
    out.id = link(gl_, fragment_name, vertex, fragment, kAttributeNames, kAttributeCount, err);
    if (!out.id) return false;
    find_uniforms(gl_, out);
    // Stage n's sampler reads texture unit n, for good: set once here.
    gl_.UseProgram(out.id);
    for (int stage = 0; stage < 4; ++stage) {
        if (out.stage_texture[stage] >= 0) gl_.Uniform1i(out.stage_texture[stage], stage);
    }
    gl_.UseProgram(0);
    return true;
}

}  // namespace rhi::gles2
