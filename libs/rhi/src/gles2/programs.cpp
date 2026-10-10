#include "gles2/programs.h"
#include "gles2/gl_context.h"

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

void find_uniforms(const gl::Functions& gl, FixedProgram& p, ProgramKind kind) {
    for (const UniformSlot& slot : uniform_slots(p, kind)) *slot.location = gl.GetUniformLocation(p.id, slot.name);
}

}  // namespace

std::vector<UniformSlot> uniform_slots(FixedProgram& p, ProgramKind kind) {
    // The vertex program's (shaders/fixed.vert.glsl), then what both pixel programs read.
    std::vector<UniformSlot> slots = {
        {"world_view_proj", &p.world_view_proj},     {"world_view", &p.world_view},
        {"tex_matrix0", &p.tex_matrix[0]},           {"tex_matrix1", &p.tex_matrix[1]},
        {"light_direction", &p.light_direction},     {"light_diffuse", &p.light_diffuse},
        {"light_ambient", &p.light_ambient},         {"material_diffuse", &p.material_diffuse},
        {"material_emissive", &p.material_emissive}, {"ambient", &p.ambient},
        {"vertex_key0", &p.vertex_key0},             {"vertex_key1", &p.vertex_key1},
        {"stage_texture0", &p.stage_texture[0]},     {"stage_texture1", &p.stage_texture[1]},
        {"lod_bias", &p.lod_bias},                   {"alpha_test", &p.alpha_test},
    };
    if (kind == ProgramKind::Stages) {
        // shaders/stages.frag.glsl: two stages.
        slots.insert(slots.end(), {{"stage_color0", &p.stage_color[0]},
                                   {"stage_alpha0", &p.stage_alpha[0]},
                                   {"stage_color1", &p.stage_color[1]},
                                   {"stage_alpha1", &p.stage_alpha[1]}});
        return slots;
    }
    // shaders/combiners.frag.glsl: four stage textures and the combiner uniforms.
    slots.insert(slots.end(), {{"stage_texture2", &p.stage_texture[2]},
                               {"stage_texture3", &p.stage_texture[3]},
                               {"rgb_inputs", &p.rgb_inputs},
                               {"alpha_inputs", &p.alpha_inputs},
                               {"rgb_outputs", &p.rgb_outputs},
                               {"alpha_outputs", &p.alpha_outputs},
                               {"stage_c0", &p.stage_c0},
                               {"stage_c1", &p.stage_c1},
                               {"final_c0", &p.final_c0},
                               {"final_c1", &p.final_c1},
                               {"fog_color", &p.fog_color},
                               {"bump", &p.bump},
                               {"final_abcd", &p.final_abcd},
                               {"final_efg", &p.final_efg},
                               {"combiner_settings", &p.combiner_settings},
                               {"combiner_extras", &p.combiner_extras},
                               {"texture_modes", &p.texture_modes}});
    return slots;
}

std::string missing_uniform(FixedProgram& program, ProgramKind kind) {
    for (const UniformSlot& slot : uniform_slots(program, kind))
        if (*slot.location == -1) return slot.name;
    return "";
}

Programs::~Programs() {
    if (stages_.id) gl_.DeleteProgram(stages_.id);
    if (combiners_.id) gl_.DeleteProgram(combiners_.id);
    if (present_.id) gl_.DeleteProgram(present_.id);
}

bool Programs::create(std::string& err) {
    using namespace generated;
    if (!link_fixed("the stage pixel program (stages.frag.glsl)", kStagesFrag, ProgramKind::Stages, stages_, err))
        return false;
    if (!link_fixed("the combiner pixel program (combiners.frag.glsl)", kCombinersFrag, ProgramKind::Combiners,
                    combiners_, err))
        return false;

    const char* const corner[1] = {"in_corner"};
    present_.id = create_program("the present program", {kVersion, kPresentVert}, {kVersion, kPresentFrag}, corner, 1, err);
    if (!present_.id) return false;
    present_.back_buffer = gl_.GetUniformLocation(present_.id, "back_buffer");
    if (present_.back_buffer == -1) {
        err = "uniform back_buffer of the present program is not found (location -1)";
        return false;
    }
    return true;
}

gl::GLuint Programs::create_program(const char* name, std::vector<const char*> vertex_parts,
                                    std::vector<const char*> fragment_parts, const char* const* attributes,
                                    gl::GLuint attribute_count, std::string& err) {
    // Source identity includes the exact concatenated text and attribute bindings, separated by explicit lengths.
    // The device cache additionally keys its verified driver build (M15-D6).
    std::string identity = "JSRF GLES2 program v1\nbindings\n";
    for (gl::GLuint i = 0; i < attribute_count; ++i)
        identity += std::to_string(i) + " " + attributes[i] + "\n";
    std::string vertex_source, fragment_source;
    for (const char* part : vertex_parts) vertex_source += part;
    for (const char* part : fragment_parts) fragment_source += part;
    identity += "vertex " + std::to_string(vertex_source.size()) + "\n" + vertex_source;
    identity += "fragment " + std::to_string(fragment_source.size()) + "\n" + fragment_source;
    if (context_) {
        if (const gl::GLuint cached = context_->load_cached_program(identity)) return cached;
    }
    const std::string vertex_name = std::string(name) + " vertex shader";
    const std::string fragment_name = std::string(name) + " fragment shader";
    const gl::GLuint vertex = compile(gl_, gl::VERTEX_SHADER, vertex_name.c_str(), vertex_parts, err);
    if (!vertex) return 0;
    const gl::GLuint fragment = compile(gl_, gl::FRAGMENT_SHADER, fragment_name.c_str(), fragment_parts, err);
    if (!fragment) { gl_.DeleteShader(vertex); return 0; }
    const gl::GLuint program = link(gl_, name, vertex, fragment, attributes, attribute_count, err);
    if (program && context_) context_->save_cached_program(program, identity);
    return program;
}

// Each fixed program compiles its own copy of the vertex program rather than sharing one shader object: vitaGL
// translates a shader for the program it is linked into (its default VGL_MODE_POSTPONED, vitaGL.h), so a shared object
// is not something to rely on there.
bool Programs::link_fixed(const char* fragment_name, const char* fragment_source, ProgramKind kind, FixedProgram& out,
                          std::string& err) {
    using namespace generated;
    out.id = create_program(fragment_name, {kVersion, kCommon, kFixedVert},
                            {kVersion, kCommon, kAlphaTest, fragment_source}, kAttributeNames, kAttributeCount, err);
    if (!out.id) return false;
    find_uniforms(gl_, out, kind);
    // A uniform the driver cannot find would be set nowhere, silently (glUniform* ignores -1): fail here, naming it.
    const std::string missing = missing_uniform(out, kind);
    if (!missing.empty()) {
        err = "uniform " + missing + " of " + fragment_name + " is not found (location -1)";
        return false;
    }
    // Stage n's sampler reads texture unit n, for good: set once here.
    gl_.UseProgram(out.id);
    for (int stage = 0; stage < 4; ++stage) {
        if (out.stage_texture[stage] != -1) gl_.Uniform1i(out.stage_texture[stage], stage);
    }
    gl_.UseProgram(0);
    return true;
}

}  // namespace rhi::gles2
