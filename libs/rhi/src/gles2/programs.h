#pragma once
// The GLES2 backend's GPU programs (spec M13 §3, M15): the fixed vertex program linked with each pixel program (the
// stage program and the combiner program), and the present program that shows the back buffer. The GLSL ES 1.00
// sources are shaders/*.glsl, embedded at build time (libs/rhi/cmake/embed_glsl.cmake) and compiled when the backend
// starts. On the Vita, vitaGL compiles them through its GLSL-to-Cg translator and vitaShaRK (gles2/context_vita.cpp).
#include <string>
#include <vector>
#include <array>
#include <functional>
#include <memory>
#include <rhi/vertex_payload.h>

#include "gles2/gl_api.h"
#include "gles2/program_binding_cache.h"
#include "gles2/draw_uniforms.h"
#include "gles2/combiner_source.h"
#include "gles2/direct_reads.h"
#include "gles2/stage_source.h"
#include "gles2/shader_plan.h"

namespace rhi::gles2 {
class GlContext;

// Attribute locations: one per rhi::AttribSlot, location = the slot's value (draw_types.h), as in the HLSL program.
constexpr gl::GLuint kAttributeCount = 8;
// Stage and combiner keys share eight retained admissions (M16-D2/D2a).
// Saturation uses the interpreter; there is no rendering-time eviction.
constexpr size_t kMaxCombinerVariants = 8;
// Generated vertex/fragment pairs are retained until shutdown, including
// failed admissions. A fixed bound prevents unbounded Vita USSE allocation.
constexpr size_t kMaxVertexVariants = 32;
// Pairs of bounded lowerings (M16-D3a) have their own bound beside the strict
// 32 (fast-route213 admits 24 on the PC, the attract demo 28), so they never take
// a slot a strict pair would need. A bounded draw that finds no admitted bounded
// pair uses its strict pair, which is exact for the same bindings.
constexpr size_t kMaxBoundedVertexVariants = 32;

// A linked fixed program and its uniform locations. A location is -1 when the program has no such uniform: the stage
// program reads no combiner uniform. -1 is the only "none": vitaGL's locations are negated pointers (glGetUniformLocation
// in libvitaGL.a's custom_shaders.o ends with `negs r0, r2`), so a location it finds may be any other negative number.
struct FixedProgram {
    // Render-thread-only shadow state; persists with this linked program, not the current GL binding.
    mutable DrawUniformCache uniforms;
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
    bool specialized = false;
    // The fragment is a generic interpreter (stages.frag.glsl or combiners.frag.glsl): about 260 USSE cycles a pixel
    // for stages.frag on the Vita against 10-80 for a direct program (M16-D2b). The backend counts its draws.
    bool generic = false;
    std::array<gl::GLint, 8> direct_c0{{-1,-1,-1,-1,-1,-1,-1,-1}};
    std::array<gl::GLint, 8> direct_c1{{-1,-1,-1,-1,-1,-1,-1,-1}};
    std::array<gl::GLint, 4> direct_bump{{-1,-1,-1,-1}};
};

// The two fixed programs: the fixed vertex program with shaders/stages.frag.glsl, or with shaders/combiners.frag.glsl.
enum class ProgramKind { Stages, Combiners };

// A uniform a fixed program reads, by the name it is looked up with, and where its location goes.
struct UniformSlot {
    const char* name;
    gl::GLint* location;
};
// Every uniform a program of `kind` reads, pointing into `program`. An array is named bare ("rgb_inputs", never
// "rgb_inputs[0]"): GLES 2.0 §2.10.4 accepts both for its first element, but vitaGL's glGetUniformLocation hands the
// name to sceGxmProgramFindParameterByName, which knows an array only by its bare name (custom_shaders.o).
std::vector<UniformSlot> uniform_slots(FixedProgram& program, ProgramKind kind);
// The name of the first uniform a program of `kind` reads whose location is -1, or "" when it has them all.
std::string missing_uniform(FixedProgram& program, ProgramKind kind);

struct PresentProgram {
    gl::GLuint id = 0;
    gl::GLint back_buffer = -1;   // the sampler
};

struct NativeVertexProgram {
    FixedProgram pixel;
    gl::GLint target = -1;
    gl::GLint arithmetic_special = -1;
    mutable bool arithmetic_initialized = false;
    gl::GLint texture_scale[2] = {-1,-1};
    gl::GLint relative_constants = -1;
    std::vector<gl::GLint> constants;
    // Why the pair links the generic interpreter instead of a direct fragment ("" when it is direct). The backend
    // logs it once per pair (generic_reported) and counts the pair's draws.
    std::string generic_fragment;
    mutable bool generic_reported = false;

};

class Programs {
public:
    // `nondependent_reads`: emit the direct programs' non-dependent reads (M16-D2b, direct_reads.h). The default is
    // the build's JSRF_GLES2_NONDEPENDENT_READS; off, every program source is what it was before the option.
    explicit Programs(const gl::Functions& gl, GlContext* context = nullptr,
                      bool nondependent_reads = kNondependentReadsDefault)
        : gl_(gl), context_(context), nondependent_reads_(nondependent_reads) {}
    bool nondependent_reads() const { return nondependent_reads_; }
    // GpuOptions::shader_identity_dir: write each pair's cache identity there (shader_identity_log.h); "" = off.
    // `log` receives the one line written when a file cannot be written; no identity is written after that.
    void log_identities_to(std::string folder, std::function<void(const std::string&)> log) {
        identity_dir_ = std::move(folder);
        identity_log_ = std::move(log);
    }
    ~Programs();
    // Renderer and admission code share one current-program owner. Uniform
    // caches remain attached to each linked program and are not changed here.
    void use_program(gl::GLuint program) {
        program_binding_.bind(gl_, context_ ? static_cast<const void*>(context_) : this, program);
    }
    void invalidate_program_binding() { program_binding_.invalidate(); }
    Programs(const Programs&) = delete;
    Programs& operator=(const Programs&) = delete;

    // Compiles and links the three programs and finds their uniforms. False with the compiler's or linker's log, or the
    // name of a uniform the driver cannot find, in `err` on failure.
    bool create(std::string& err);
    const FixedProgram& stages() const { return stages_; }
    const FixedProgram& stages(const DrawCall& draw, std::string& reason);
    // An opaque certificate changes only the fragment comparison key. A
    // rejected/cold admission returns the generic program with original uniforms.
    // `lod_free`: lod_free_stages() of the draw, which the backend knows from its textures. It is used only with
    // nondependent_reads, and is part of the program key: a draw whose bias matters never gets a program without it.
    const FixedProgram& stages(const DrawCall& draw, CompareFunc comparison, std::string& reason, uint8_t lod_free = 0);
    const FixedProgram& combiners() const { return combiners_; }
    // Renderer-owned, stable until destruction. Failed admissions are also
    // bounded/remembered; fallback renders with current generic uniforms.
    const FixedProgram& combiner(const DrawCall& draw, std::string& reason, uint8_t lod_free = 0);
    // Two lazy point entries retain the ordinary vertex semantics plus PSIZE.
    const FixedProgram* points(bool combiners, std::string& reason);
    // nullptr supplies a remembered failure reason; the GPU-only caller fails
    // the frame. Numeric constants are uniforms, never per-draw admission input.
    // With nondependent_reads the pair's combiner key also takes unwritten_texture_w() of the draw's vertex program.
    // A draw whose lowering() is bounded falls back to the strict pair when its
    // bounded pair cannot be admitted (budget, compile); bounded_fallbacks() counts those draws.
    // `frame_arena`: the arena that holds draw.vertices. A draw made with VertexDrawData::create_deferred has its
    // bounded-or-strict decision made here, from its own vertex bytes in that arena (resolve_lowering); without an
    // arena such a draw takes the strict pair. Draws created with a verdict ignore it.
    const NativeVertexProgram* vertex(const DrawCall& draw, std::string& reason, uint8_t lod_free = 0,
                                      const uint8_t* frame_arena = nullptr);
    uint64_t bounded_fallbacks() const { return bounded_fallbacks_; }
    // The first bounded admission failure, for one log line.
    const std::string& bounded_fallback_reason() const { return bounded_fallback_reason_; }
    // A pre-existing error, or an unexpected admission error, must still fail
    // the frame. Handled allocation rejection alone allows generic fallback.
    gl::GLenum admission_error() const { return admission_error_; }
    const PresentProgram& present() const { return present_; }

private:
    gl::GLuint create_program(const char* name, std::vector<const char*> vertex_parts,
                              std::vector<const char*> fragment_parts, const char* const* attributes,
                              gl::GLuint attribute_count, std::string& err, bool strict_vertex = false,
                              bool defer_stage = false);
    gl::GLuint compile_plan(const ShaderPlan& plan, const char* name, std::string& err);
    void log_identity(const std::string& identity);
    void log_strict_twin_identity(const DrawCall& draw, const CombinerKey& fragment_key,
                                  const StageProgramKey& stage_key);
    const NativeVertexProgram* vertex_pair(const DrawCall& draw, const xshader::VertexGlsl& original,
                                           const CombinerKey& fragment_key, const StageProgramKey& stage_key,
                                           std::string& reason);
    bool link_fixed(const char* fragment_name, const char* fragment_source, ProgramKind kind, FixedProgram& out,
                    std::string& err);

    void delete_program(gl::GLuint program) {
        invalidate_program_binding();
        gl_.DeleteProgram(program);
    }
    void record_admission_error(gl::GLenum error) {
        invalidate_program_binding();
        admission_error_ = error;
    }
    ProgramBindingCache program_binding_;
    const gl::Functions& gl_;
    GlContext* context_ = nullptr;
    bool nondependent_reads_ = kNondependentReadsDefault;
    std::string identity_dir_;
    std::function<void(const std::string&)> identity_log_;
    bool identity_log_failed_ = false;   // the first failure is reported once, then the log stays quiet
    FixedProgram stages_;
    FixedProgram combiners_;
    std::array<FixedProgram, 2> point_programs_;
    PresentProgram present_;
    struct Variant {
        bool stages = false;
        CombinerKey key;
        StageProgramKey stage_key;
        FixedProgram program;
        std::string reason;
    };
    std::array<Variant, kMaxCombinerVariants> variants_;
    size_t variant_count_ = 0;
    struct VertexVariant {
        std::shared_ptr<const VertexProgramSnapshot> snapshot;
        std::string source;
        VertexLayout layout;
        bool combiners = false;
        bool points = false;
        xshader::VertexArithmetic arithmetic = xshader::VertexArithmetic::Strict;
        CombinerKey fragment_key;
        StageProgramKey stage_key;
        NativeVertexProgram program;
        std::string reason;
    };
    std::array<VertexVariant, kMaxVertexVariants + kMaxBoundedVertexVariants> vertex_variants_;
    size_t vertex_variant_count_ = 0;   // strict and bounded pairs together
    size_t bounded_variant_count_ = 0;
    uint64_t bounded_fallbacks_ = 0;
    std::string bounded_fallback_reason_;
    gl::GLenum admission_error_ = 0;
};

}  // namespace rhi::gles2
