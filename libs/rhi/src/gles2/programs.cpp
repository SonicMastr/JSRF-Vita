#include "gles2/programs.h"
#include "gles2/gl_context.h"
#include "gles2/shader_identity_log.h"

#include <vector>
#include <rhi/vertex_payload.h>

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
    if (!shader) { err = std::string("cannot allocate ") + name; return 0; }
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
    if (!program) {
        err = std::string("cannot allocate ") + name;
        gl.DeleteShader(vertex);
        gl.DeleteShader(fragment);
        return 0;
    }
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
bool same_layout(const VertexLayout& left, const VertexLayout& right) {
    if (left.stride != right.stride || left.count != right.count) return false;
    for (size_t i = 0; i < left.count; ++i) {
        const auto& a = left.attributes[i]; const auto& b = right.attributes[i];
        if (a.slot != b.slot || a.type != b.type || a.offset != b.offset) return false;
    }
    return true;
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
    // No variant is evicted during rendering. Complete submitted references
    // before the final release (Vita glFinish, driver notes section 2).
    if ((variant_count_ || vertex_variant_count_ || point_programs_[0].id || point_programs_[1].id) && gl_.Finish)
        gl_.Finish();
    for (size_t i = 0; i < vertex_variant_count_; ++i)
        if (vertex_variants_[i].program.pixel.id) delete_program(vertex_variants_[i].program.pixel.id);
    for (size_t i = 0; i < variant_count_; ++i)
        if (variants_[i].program.id) delete_program(variants_[i].program.id);
    for (auto& program : point_programs_)
        if (program.id) delete_program(program.id);
    if (stages_.id) delete_program(stages_.id);
    if (combiners_.id) delete_program(combiners_.id);
    if (present_.id) delete_program(present_.id);
}

const FixedProgram& Programs::combiner(const DrawCall& draw, std::string& reason, uint8_t lod_free) {
    CombinerKey key = make_combiner_key(draw);
    // The fixed vertex program's coordinates may have any w (a texture matrix gives w = 0, facts §8), so only the
    // LOD-bias argument may go here; the divide stays (M16-D2b).
    if (nondependent_reads_) set_direct_reads(key, lod_free, 0);
    reason.clear();
    // Eight keys make a plain full comparison cheaper and easier to audit
    // than hash buckets; there is no collision aliasing (M16-D2).
    for (size_t i = 0; i < variant_count_; ++i) {
        if (!variants_[i].stages && variants_[i].key == key) {
            reason = variants_[i].reason;
            return variants_[i].program.id ? variants_[i].program : combiners_;
        }
    }
    if (variant_count_ == variants_.size()) {
        reason = "combiner variant budget reached";
        return combiners_;
    }
    auto& variant = variants_[variant_count_++];
    variant.key = key;
    std::string fragment;
    if (build_combiner_source(key, fragment, variant.reason)) {
        using namespace generated;
        auto& program = variant.program;
        if (gl_.GetError) {
            const auto prior = gl_.GetError();
            if (prior) {
                record_admission_error(prior);
                variant.reason = "GL error before combiner admission";
                reason = variant.reason;
                return combiners_;
            }
        }
        program.id = create_program("the direct combiner program", {kVersion, kCommon, kFixedVert},
                                    {fragment.c_str()}, kAttributeNames, kAttributeCount, variant.reason);
        // GL_OUT_OF_MEMORY from a rejected allocation belongs to this
        // admission and permits fallback. Preserve every other error, and
        // every error on apparent success, for the frame's failure report.
        if (gl_.GetError) {
            for (int i = 0; i < 16; ++i) {
                const auto error = gl_.GetError();
                if (!error) break;
                if ((program.id || error != gl::OUT_OF_MEMORY) && !admission_error_) record_admission_error(error);
            }
        }
        if (program.id) {
            program.specialized = true;
            // Optimized-away uniforms are expected. -1 alone means absent,
            // including on Vita, whose present locations can be negative.
            find_uniforms(gl_, program, ProgramKind::Combiners);
            for (size_t i = 0; i < 8; ++i) {
                program.direct_c0[i] = gl_.GetUniformLocation(program.id, ("stage_c0_" + std::to_string(i)).c_str());
                program.direct_c1[i] = gl_.GetUniformLocation(program.id, ("stage_c1_" + std::to_string(i)).c_str());
            }
            for (size_t i = 0; i < 4; ++i)
                program.direct_bump[i] = gl_.GetUniformLocation(program.id, ("bump_" + std::to_string(i)).c_str());
            use_program(program.id);
            for (int i = 0; i < 4; ++i)
                if (program.stage_texture[i] != -1) gl_.Uniform1i(program.stage_texture[i], i);
        }
    }
    reason = variant.reason;
    return variant.program.id ? variant.program : combiners_;
}

const FixedProgram& Programs::stages(const DrawCall& draw, std::string& reason) {
    return stages(draw,draw.program.alpha_test,reason);
}

const FixedProgram& Programs::stages(const DrawCall& draw, CompareFunc comparison, std::string& reason,
                                     uint8_t lod_free) {
    reason.clear();
    auto key = make_stage_key(draw.program);
    key.values.back() = uint8_t(comparison);
    if (nondependent_reads_) set_direct_reads(key, lod_free);
    for (size_t i = 0; i < variant_count_; ++i) {
        const auto& variant = variants_[i];
        if (variant.stages && variant.stage_key == key) {
            reason = variant.reason;
            return variant.program.id ? variant.program : stages_;
        }
    }
    // M16-D2a's census has five fixed keys but eleven native/fallback keys.
    // Let fallback draws reuse an existing fixed entry; admitting their cold
    // keys first would crowd out both fixed materials and the two combiners.
    if (draw.program.vertex != VertexMode::FixedFunction) {
        reason = "stage admission reserved for fixed-function draws"; return stages_;
    }
    if (variant_count_ == variants_.size()) {
        reason = "stage variant budget reached"; return stages_;
    }
    auto& variant = variants_[variant_count_++];
    variant.stages = true; variant.stage_key = key;
    std::string fragment;
    if (build_stage_source(key, fragment, variant.reason)) {
        auto& program = variant.program;
        if (gl_.GetError) {
            const auto prior = gl_.GetError();
            if (prior) {
                record_admission_error(prior);
                variant.reason = "GL error before stage admission";
                reason = variant.reason; return stages_;
            }
        }
        using namespace generated;
        program.id = create_program("the direct stage program", {kVersion, kCommon, kFixedVert},
            {fragment.c_str()}, kAttributeNames, kAttributeCount, variant.reason, false, true);
        // Match combiner admission: only a rejected allocation's OOM is
        // handled locally. Every unexpected error still fails the frame.
        if (gl_.GetError) {
            for (int i = 0; i < 16; ++i) {
                const auto error = gl_.GetError();
                if (!error) break;
                if ((program.id || error != gl::OUT_OF_MEMORY) && !admission_error_) record_admission_error(error);
            }
        }
        if (program.id) {
            // Optimized-away selectors/textures are expected; only -1 is
            // absent on vitaGL. specialized remains the combiner-only flag.
            find_uniforms(gl_, program, ProgramKind::Stages);
            use_program(program.id);
            for (int i = 0; i < 2; ++i)
                if (program.stage_texture[i] != -1) gl_.Uniform1i(program.stage_texture[i], i);
        }
    }
    reason = variant.reason;
    return variant.program.id ? variant.program : stages_;
}

bool Programs::create(std::string& err) {
    invalidate_program_binding();
    using namespace generated;
    if (context_) {
        // The native host creates the renderer before guest threads/watchdog.
        // Never compile these pairs while the game holds its scheduling token.
        for (size_t attempt = 0; attempt < kMaxDeferredShaderPlans; ++attempt) {
            ShaderPlan plan;
            // Claim one at a time: a crash must not consume unattempted pairs.
            if (!context_->next_shader_plan(plan)) break;
            std::string failure;
            const auto program = compile_plan(plan, "the startup shader pair", failure);
            if (program) delete_program(program);
            if (gl_.GetError) {
                for (int i = 0; i < 16; ++i) {
                    const auto error = gl_.GetError();
                    if (!error) break;
                    if (error != gl::OUT_OF_MEMORY) {
                        err = "GL error during shader warmup: " + std::to_string(error);
                        return false;
                    }
                    failure = "shader warmup allocation rejected";
                }
            }
            context_->shader_plan_result(program != 0 && failure.empty(), failure);
        }
        context_->shader_warmup_complete();
    }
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

const NativeVertexProgram* Programs::vertex(const DrawCall& draw, std::string& reason, uint8_t lod_free,
                                           const uint8_t* frame_arena) {
    reason.clear();
    if (draw.program.vertex != VertexMode::Nv2a || !draw.vertex_data || draw.layout.count > 8) {
        reason = "GPU vertex pair requires an owned NV2A draw"; return nullptr;
    }
    const auto& snapshot = draw.vertex_data->shader_snapshot();
    CombinerKey fragment_key = draw.program.combiners ? make_combiner_key(draw) : CombinerKey{};
    StageProgramKey stage_key = draw.program.combiners ? StageProgramKey{} : make_stage_key(draw.program);
    if (nondependent_reads_) {
        // Part of both keys, so the pair lookups below never hand a draw a program its bias or w needs (M16-D2b).
        if (draw.program.combiners) set_direct_reads(fragment_key, lod_free, unwritten_texture_w(snapshot->program()));
        else set_direct_reads(stage_key, lod_free);
    }
    // The draw's bounded lowering when its bindings qualified, else the strict
    // one (VertexDrawData::lowering); both have the same bindings, so the strict
    // pair renders a bounded draw exactly (M16-D3a) when the bounded pair is unavailable.
    // A deferred draw is decided here, from the bytes it draws: the arena range holds exactly its vertices.
    const auto& selected = frame_arena && draw.layout.stride ?
        draw.vertex_data->resolve_lowering(frame_arena + draw.vertices.offset,
                                           draw.vertices.size / draw.layout.stride, draw.layout) :
        draw.vertex_data->lowering();
    if (selected.arithmetic == xshader::VertexArithmetic::Bounded) {
        if (const auto* program = vertex_pair(draw, selected, fragment_key, stage_key, reason)) return program;
        if (bounded_fallbacks_++ == 0) bounded_fallback_reason_ = reason;
    }
    return vertex_pair(draw, draw.vertex_data->shader().lowered(), fragment_key, stage_key, reason);
}

namespace {

// Everything one NV2A vertex pair is compiled from, besides the program's own bindings: the vertex source and its
// tail, the layout comment, the fragment source and the attribute names. It owns every string, so the parts handed to
// create_program (or to make_shader_plan) stay valid for as long as it lives. `lowered` points into the caller's
// lowering or into `point_lowering`, which is why it is not copyable.
struct VertexPairSource {
    VertexPairSource() = default;
    VertexPairSource(const VertexPairSource&) = delete;
    VertexPairSource& operator=(const VertexPairSource&) = delete;

    xshader::VertexGlsl point_lowering;
    const xshader::VertexGlsl* lowered = nullptr;
    std::string vertex_tail;
    std::string layout_identity;
    std::string direct_fragment;
    std::string direct_reason;      // why the pair links the generic interpreter ("" when it is direct)
    std::vector<std::string> attribute_names;
    bool combiners = false;
    bool direct = false;
    bool direct_stage = false;

    std::vector<const char*> vertex_parts() const {
        using namespace generated;
        return {kVersion, kCommon, lowered->source.c_str(), layout_identity.c_str(), vertex_tail.c_str()};
    }
    std::vector<const char*> fragment_parts() const {
        using namespace generated;
        if (direct || direct_stage) return {direct_fragment.c_str()};
        return {kVersion, kCommon, kAlphaTest, combiners ? kCombinersFrag : kStagesFrag};
    }
    std::vector<const char*> attribute_pointers() const {
        std::vector<const char*> pointers;
        for (const auto& name : attribute_names) pointers.push_back(name.c_str());
        return pointers;
    }
};

// Builds the sources of the pair that `original` (the lowering to compile: the draw's bounded or its strict one) makes
// for `draw`. False with `failure` set when a point draw's second lowering cannot be built. This is the whole assembly
// of a pair, shared by the pair's compile (Programs::vertex_pair) and by the identity log's strict twin
// (Programs::log_strict_twin_identity), which must name exactly the pair the fallback would compile.
bool build_vertex_pair_source(const DrawCall& draw, const xshader::VertexGlsl& original,
                              const CombinerKey& fragment_key, const StageProgramKey& stage_key,
                              VertexPairSource& out, std::string& failure) {
    const bool points = draw.prim == Prim::PointList;
    if (points) {
        // Lower only on the first pair admission. Subsequent point draws use
        // the same bounded cache as triangles; no per-draw source generation.
        xshader::VertexGlslLimits limits;
        // glsl_vertex.cpp emits undeclared inputs as zero. Preserve the
        // original bindings so point lowering cannot shift physical locations.
        limits.declared_inputs = 0;
        for (const auto input : original.inputs)
            limits.declared_inputs |= uint16_t(1u << input);
        limits.relative_constants = original.relative_constants;
        limits.constants = original.relative_constants ? 192 : original.constants.size();
        limits.auxiliary_outputs = true;
        limits.arithmetic = original.arithmetic;
        if (!xshader::build_glsl_vertex(draw.vertex_data->shader().program(), limits, out.point_lowering, failure))
            return false;
        if (out.point_lowering.inputs != original.inputs || out.point_lowering.constants != original.constants ||
            out.point_lowering.relative_constants != original.relative_constants) {
            failure = "point vertex bindings differ from original lowering";
            return false;
        }
    }
    out.lowered = points ? &out.point_lowering : &original;
    // The NV2A tail produces window coordinates. Convert them once to the
    // bound target's D3D clip space, then to GL's top-row-first convention
    // (M3b facts sections 2/4; fixed.vert.glsl).
    const char* tail = R"(
uniform vec4 nv_target;
uniform vec4 nv_texture_scale01;
uniform vec4 nv_texture_scale23;
float nv_window_w(float value) {
    if (value != value) return value;
    bool positive = value > 0.0 || (value == 0.0 && 1.0 / value > 0.0);
    return positive ? min(max(value, 5.42101086242752217e-20), 18446744073709551616.0)
                    : min(max(value, -18446744073709551616.0), -5.42101086242752217e-20);
}
void main() {
    vec4 result_pos, result_d0, result_d1, result_uv0, result_uv1, result_uv2, result_uv3;
    float result_fog;
    nv2a_vertex(result_pos, result_d0, result_d1, result_uv0, result_uv1, result_uv2, result_uv3, result_fog);
    float window_w = nv_window_w(result_pos.w);
    vec2 snapped = sign(result_pos.xy) * floor(abs(result_pos.xy * 16.0)) / 16.0;
    float clip_x = (2.0 * snapped.x / nv_target.x - 1.0) * window_w;
    float clip_y = (1.0 - 2.0 * snapped.y / nv_target.y) * window_w;
    float clip_z = (result_pos.z / nv_target.z) * window_w;
    gl_Position = vec4(clip_x, -clip_y, 2.0 * clip_z - window_w, window_w);
    gl_PointSize = 1.0;
    frag_diffuse = result_d0; frag_specular = result_d1;
    frag_uv0 = result_uv0; frag_uv1 = result_uv1; frag_uv2 = result_uv2; frag_uv3 = result_uv3;
    frag_uv0.xy *= nv_texture_scale01.xy; frag_uv1.xy *= nv_texture_scale01.zw;
    frag_uv2.xy *= nv_texture_scale23.xy; frag_uv3.xy *= nv_texture_scale23.zw;
}
)";
    out.vertex_tail = tail;
    if (points) {
        // Keep the qualified window/clip conversion byte-for-byte. Extend
        // only the call signature and PSIZE output of this point entry.
        const std::string declaration = "float result_fog;";
        out.vertex_tail.replace(out.vertex_tail.find(declaration), declaration.size(),
            declaration + "\n    vec4 result_pts, result_b0, result_b1;");
        const std::string end = "result_uv3, result_fog);";
        out.vertex_tail.replace(out.vertex_tail.find(end), end.size(),
            "result_uv3, result_fog, result_pts, result_b0, result_b1);");
        const std::string size = "gl_PointSize = 1.0;";
        out.vertex_tail.replace(out.vertex_tail.find(size), size.size(), "gl_PointSize = max(1.0, result_pts.x);");
    }
    for (const auto input : out.lowered->inputs) out.attribute_names.push_back("nv_input_" + std::to_string(input));
    // vitaGL retains patched programs for each physical layout. Keep a
    // single immutable layout per pair so the 32-pair bound also limits
    // these patches (M15 driver notes, custom_shaders.o). This source comment
    // includes the layout in persistent binary identity without a uniform.
    out.layout_identity = "// NV2A layout stride " + std::to_string(draw.layout.stride) + "\n";
    for (size_t i = 0; i < draw.layout.count; ++i) {
        const auto& attribute = draw.layout.attributes[i];
        out.layout_identity += "// attribute " + std::to_string(unsigned(attribute.slot)) + " type " +
            std::to_string(unsigned(attribute.type)) + " offset " + std::to_string(attribute.offset) + "\n";
    }
    out.combiners = draw.program.combiners;
    out.direct = draw.program.combiners && build_combiner_source(fragment_key, out.direct_fragment, out.direct_reason);
    out.direct_stage = !draw.program.combiners &&
        build_stage_source(stage_key, out.direct_fragment, out.direct_reason);
    return true;
}

// The record create_program hands the program cache, the identity log and the deferred-compile queue: the exact
// concatenated sources and the attribute bindings.
ShaderPlan make_shader_plan(const std::vector<const char*>& vertex_parts, const std::vector<const char*>& fragment_parts,
                            const char* const* attributes, gl::GLuint attribute_count, bool strict_vertex) {
    ShaderPlan plan;
    plan.strict_vertex = strict_vertex;
    for (gl::GLuint i = 0; i < attribute_count; ++i)
        plan.attributes.emplace_back(attributes[i]);
    for (const char* part : vertex_parts) plan.vertex += part;
    for (const char* part : fragment_parts) plan.fragment += part;
    return plan;
}

}  // namespace

// Writes `identity` to the identity log, if it is on. The first failure is reported once, then the log stays quiet.
void Programs::log_identity(const std::string& identity) {
    if (identity_dir_.empty() || identity_log_failed_) return;
    std::string log_err;
    if (!record_shader_identity(identity_dir_, identity, log_err)) {
        identity_log_failed_ = true;
        if (identity_log_) identity_log_("shader identities: " + log_err + "; no more are written");
    }
}

// A pair built from a bounded lowering is chosen by the draw's data, so the same program can need its strict pair
// (another constant row, a NaN or large vertex lane: Programs::vertex falls back to it, and so does any later draw of
// the program that does not qualify). The offline seed is built from the identity log, and a strict NV2A compile takes
// minutes on the device (README), so the log gets the strict pair as soon as the bounded one is admitted, without
// compiling it. It is built from the same draw and keys, as the fallback builds it.
void Programs::log_strict_twin_identity(const DrawCall& draw, const CombinerKey& fragment_key,
                                        const StageProgramKey& stage_key) {
    if (identity_dir_.empty() || identity_log_failed_) return;
    VertexPairSource source;
    std::string failure;
    if (!build_vertex_pair_source(draw, draw.vertex_data->shader().lowered(), fragment_key, stage_key, source,
                                  failure))
        return;   // the fallback cannot build this pair either, so the device never compiles it
    const std::vector<const char*> attributes = source.attribute_pointers();
    const ShaderPlan plan = make_shader_plan(source.vertex_parts(), source.fragment_parts(), attributes.data(),
                                             gl::GLuint(attributes.size()), true);
    const auto identity = shader_plan_identity(plan);
    if (!identity.empty()) log_identity(identity);
}

const NativeVertexProgram* Programs::vertex_pair(const DrawCall& draw, const xshader::VertexGlsl& original,
                                                 const CombinerKey& fragment_key, const StageProgramKey& stage_key,
                                                 std::string& reason) {
    reason.clear();
    const bool points = draw.prim == Prim::PointList;
    const auto& snapshot = draw.vertex_data->shader_snapshot();
    const auto matches_draw = [&](const VertexVariant& variant) {
        return same_layout(variant.layout,draw.layout) && variant.combiners == draw.program.combiners &&
            variant.points == points && variant.fragment_key == fragment_key && variant.stage_key == stage_key &&
            variant.arithmetic == original.arithmetic;
    };
    // xd3d8 retains immutable snapshots per shader (M16-D3). First match
    // their owned identities, avoiding repeated long GLSL comparisons on
    // ordinary draws. Shared ownership prevents allocator-address reuse.
    for (size_t i = 0; i < vertex_variant_count_; ++i) {
        const auto& variant = vertex_variants_[i];
        if (variant.snapshot == snapshot && matches_draw(variant)) {
            reason = variant.reason;
            return variant.program.pixel.id ? &variant.program : nullptr;
        }
    }
    // Distinct snapshots can lower to identical source. Preserve exact
    // deduplication and all declaration/pixel/point keys without hashing.
    for (size_t i = 0; i < vertex_variant_count_; ++i) {
        const auto& variant = vertex_variants_[i];
        if (matches_draw(variant) && variant.source == original.source) {
            reason = variant.reason;
            return variant.program.pixel.id ? &variant.program : nullptr;
        }
    }
    const bool bounded = original.arithmetic == xshader::VertexArithmetic::Bounded;
    if (bounded ? bounded_variant_count_ == kMaxBoundedVertexVariants :
                  vertex_variant_count_ - bounded_variant_count_ == kMaxVertexVariants) {
        reason = bounded ? "bounded vertex pair budget reached" : "vertex pair budget reached"; return nullptr;
    }
    if (bounded) {
        ++bounded_variant_count_;
        log_strict_twin_identity(draw, fragment_key, stage_key);
    }
    auto& variant = vertex_variants_[vertex_variant_count_++];
    variant.snapshot = snapshot;
    variant.source = original.source; variant.combiners = draw.program.combiners;
    variant.points = points;
    variant.arithmetic = original.arithmetic;
    variant.layout = draw.layout;
    variant.fragment_key = fragment_key;
    variant.stage_key = stage_key;
    VertexPairSource source;
    if (!build_vertex_pair_source(draw, original, fragment_key, stage_key, source, variant.reason)) {
        reason = variant.reason; return nullptr;
    }
    const bool direct = source.direct;
    const bool direct_stage = source.direct_stage;
    const auto& lowered = *source.lowered;
    const std::string& direct_reason = source.direct_reason;
    std::vector<const char*> attributes = source.attribute_pointers();
    if (gl_.GetError) {
        const auto prior = gl_.GetError();
        if (prior) { record_admission_error(prior); variant.reason = "GL error before vertex admission"; }
    }
    auto& program = variant.program;
    auto& pixel = program.pixel;
    if (variant.reason.empty())
        pixel.id = create_program("the NV2A vertex pair", source.vertex_parts(), source.fragment_parts(),
            attributes.data(), gl::GLuint(attributes.size()), variant.reason, true);
    if (gl_.GetError) {
        for (int i = 0; i < 16; ++i) {
            const auto error = gl_.GetError();
            if (!error) break;
            if ((pixel.id || error != gl::OUT_OF_MEMORY) && !admission_error_) record_admission_error(error);
        }
    }
    if (!pixel.id) { reason = variant.reason; return nullptr; }
    const auto kind = draw.program.combiners ? ProgramKind::Combiners : ProgramKind::Stages;
    find_uniforms(gl_, pixel, kind);
    pixel.specialized = direct;
    pixel.generic = !direct && !direct_stage;
    if (pixel.generic) program.generic_fragment = direct_reason;
    if (direct) {
        for (size_t i = 0; i < 8; ++i) {
            pixel.direct_c0[i] = gl_.GetUniformLocation(pixel.id, ("stage_c0_" + std::to_string(i)).c_str());
            pixel.direct_c1[i] = gl_.GetUniformLocation(pixel.id, ("stage_c1_" + std::to_string(i)).c_str());
        }
        for (size_t i = 0; i < 4; ++i)
            pixel.direct_bump[i] = gl_.GetUniformLocation(pixel.id, ("bump_" + std::to_string(i)).c_str());
    }
    program.target = gl_.GetUniformLocation(pixel.id, "nv_target");
    program.arithmetic_special = gl_.GetUniformLocation(pixel.id, "nv_special");
    program.texture_scale[0] = gl_.GetUniformLocation(pixel.id,"nv_texture_scale01");
    program.texture_scale[1] = gl_.GetUniformLocation(pixel.id,"nv_texture_scale23");
    if (lowered.relative_constants)
        program.relative_constants = gl_.GetUniformLocation(pixel.id,"nv_constants"); // Vita requires the bare array name
    else for (const auto constant : lowered.constants)
        program.constants.push_back(gl_.GetUniformLocation(pixel.id, ("nv_constant_" + std::to_string(constant)).c_str()));
    if (program.target == -1) {
        // This tail always uses target dimensions. Missing constants may
        // legitimately be optimized away; the target may not.
        delete_program(pixel.id); pixel.id = 0;
        reason = variant.reason = "NV2A target uniform is missing"; return nullptr;
    }
    use_program(pixel.id);
    for (int i = 0; i < 4; ++i)
        if (pixel.stage_texture[i] != -1) gl_.Uniform1i(pixel.stage_texture[i], i);
    return &program;
}

const FixedProgram* Programs::points(bool combiners, std::string& reason) {
    reason.clear();
    auto& program = point_programs_[combiners ? 1 : 0];
    if (program.id) return &program;
    gl::GLint attributes = 0;
    gl_.GetIntegerv(gl::MAX_VERTEX_ATTRIBS, &attributes);
    if (attributes <= gl::GLint(kAttributeCount)) {
        reason = "point vertex entry requires nine attribute locations"; return nullptr;
    }
    std::vector<const char*> names(kAttributeNames, kAttributeNames + kAttributeCount);
    names.push_back("in_point_size");
    using namespace generated;
    // Preserve the ordinary fixed source/cache identity. Only the lazy point
    // pair adds PSIZE; existing game startup programs remain warm.
    std::string vertex = "attribute float in_point_size;\n";
    vertex += kFixedVert;
    const std::string size = "gl_PointSize = 1.0;";
    vertex.replace(vertex.find(size), size.size(), "gl_PointSize = max(1.0, in_point_size);");
    program.id = create_program("the point vertex pair",
        {kVersion, kCommon, vertex.c_str()},
        {kVersion, kCommon, kAlphaTest, combiners ? kCombinersFrag : kStagesFrag},
        names.data(), gl::GLuint(names.size()), reason);
    if (!program.id) return nullptr;
    program.generic = true;
    const auto kind = combiners ? ProgramKind::Combiners : ProgramKind::Stages;
    find_uniforms(gl_, program, kind);
    const auto missing = missing_uniform(program, kind);
    if (!missing.empty()) {
        reason = "uniform " + missing + " of the point vertex pair is not found (location -1)";
        delete_program(program.id);
        program = {};
        return nullptr;
    }
    use_program(program.id);
    for (int i = 0; i < 4; ++i)
        if (program.stage_texture[i] != -1) gl_.Uniform1i(program.stage_texture[i], i);
    return &program;
}

gl::GLuint Programs::create_program(const char* name, std::vector<const char*> vertex_parts,
                                    std::vector<const char*> fragment_parts, const char* const* attributes,
                                    gl::GLuint attribute_count, std::string& err, bool strict_vertex, bool defer_stage) {
    // Source identity includes the exact concatenated text and attribute bindings, separated by explicit lengths.
    // The device cache additionally keys its verified driver build (M15-D6).
    // Binary-load/compiler hooks may use public GL outside this owner.
    // This also leaves the shadow invalid on a rejected cold admission.
    invalidate_program_binding();
    const ShaderPlan plan = make_shader_plan(vertex_parts, fragment_parts, attributes, attribute_count, strict_vertex);
    const auto identity = shader_plan_identity(plan);
    if (identity.empty()) { err = "shader pair exceeds source/binding limits"; return 0; }
    // Before the cache: a hit, a deferred pair and a compiled one are all pairs the offline seed must hold.
    log_identity(identity);
    if (context_) {
        if (const gl::GLuint cached = context_->load_cached_program(identity)) return cached;
        if ((strict_vertex || defer_stage) && context_->defer_vertex_compilation()) {
            const auto type = strict_vertex ? "NV2A" : "stage";
            err = std::string(type) + (context_->queue_shader_plan(plan) ? " pair queued for next startup" :
                                        " startup plan unavailable or previously attempted");
            return 0;
        }
    }
    return compile_plan(plan, name, err);
}

gl::GLuint Programs::compile_plan(const ShaderPlan& plan, const char* name, std::string& err) {
    const auto identity = shader_plan_identity(plan);
    if (identity.empty()) { err = "shader warmup plan exceeds source/binding limits"; return 0; }
    struct ShaderPairScope {
        GlContext* context;
        explicit ShaderPairScope(GlContext* value) : context(value) { if (context) context->begin_shader_pair(); }
        ~ShaderPairScope() { if (context) context->end_shader_pair(); }
    } shader_pair(context_);
    const std::string vertex_name = std::string(name) + " vertex shader";
    const std::string fragment_name = std::string(name) + " fragment shader";
    if (context_) context_->shader_compiler_stage(true, plan.strict_vertex);
    const gl::GLuint vertex = compile(gl_, gl::VERTEX_SHADER, vertex_name.c_str(), {plan.vertex.c_str()}, err);
    if (!vertex) return 0;
    if (context_) context_->shader_compiler_stage(false, plan.strict_vertex);
    const gl::GLuint fragment = compile(gl_, gl::FRAGMENT_SHADER, fragment_name.c_str(), {plan.fragment.c_str()}, err);
    if (!fragment) { gl_.DeleteShader(vertex); return 0; }
    std::vector<const char*> attributes;
    for (const auto& attribute : plan.attributes) attributes.push_back(attribute.c_str());
    const gl::GLuint program = link(gl_, name, vertex, fragment, attributes.data(), gl::GLuint(attributes.size()), err);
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
    out.generic = true;
    find_uniforms(gl_, out, kind);
    // A uniform the driver cannot find would be set nowhere, silently (glUniform* ignores -1): fail here, naming it.
    const std::string missing = missing_uniform(out, kind);
    if (!missing.empty()) {
        err = "uniform " + missing + " of " + fragment_name + " is not found (location -1)";
        return false;
    }
    // Stage n's sampler reads texture unit n, for good: set once here.
    use_program(out.id);
    for (int stage = 0; stage < 4; ++stage) {
        if (out.stage_texture[stage] != -1) gl_.Uniform1i(out.stage_texture[stage], stage);
    }
    use_program(0);
    return true;
}

}  // namespace rhi::gles2
