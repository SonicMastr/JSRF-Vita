// Runs the real public renderer and Programs against a recording GL boundary.
// No GL driver or shader execution is involved; this tests emitted calls, not pixels.
#include "gles2/gl_api.h"
#include "gles2/gl_context.h"
#include "gles2/programs.h"
#include "probe_report.h"
#include <rhi/rhi.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef JSRF_GLES2_STATE_CACHE
#define JSRF_GLES2_STATE_CACHE 0
#endif

namespace {
namespace gl = rhi::gl;
using namespace rhi;
using namespace rhi::gles2;
std::vector<std::string> setters, binds, events;
std::vector<std::vector<std::string>> draw_setters;
std::vector<unsigned> draw_programs;
gl::GLuint next_id = 100, current_program = 0;
gl::GLenum pending_error = 0;
bool fail_compile = false;
bool fail_allocate_shader = false;
std::vector<std::array<uint32_t,4>> vector_uploads;
std::map<gl::GLuint, std::string> shader_sources, program_sources;
void require(bool value, const std::string& message) {
    if (!value) throw std::runtime_error(message);
}
void emit(const char* name, std::initializer_list<unsigned> args) {
    std::string text = name;
    for (unsigned arg : args) text += ":" + std::to_string(arg);
    setters.push_back(text);
}
template<class Fn> struct Noop;
template<class R, class... Args> struct Noop<R(RHI_GL_APIENTRY*)(Args...)> {
    static R RHI_GL_APIENTRY call(Args...) { return R(); }
};
template<class Fn> void* address(Fn fn) {
    void* value = nullptr;
    static_assert(sizeof fn == sizeof value, "GL entry size");
    std::memcpy(&value, &fn, sizeof value);
    return value;
}
gl::Functions functions() {
    gl::Functions f{};
    // All required entries exist; unused platform calls have the exact ABI.
#include "noop_entries.h"
    f.GetError = []() { const auto error = pending_error; pending_error = 0; return error; };
    f.GetString = [](gl::GLenum) { return reinterpret_cast<const gl::GLubyte*>(
        "GL_EXT_texture_compression_s3tc GL_OES_packed_depth_stencil GL_EXT_blend_minmax"); };
    f.GetIntegerv = [](gl::GLenum, gl::GLint* out) { *out = 1024; };
    f.Enable = [](gl::GLenum cap) { if (cap != gl::SCISSOR_TEST && cap != gl::DITHER) emit("enable", {cap}); };
    f.Disable = [](gl::GLenum cap) { if (cap != gl::SCISSOR_TEST && cap != gl::DITHER) emit("disable", {cap}); };
    f.BlendFunc = [](gl::GLenum a, gl::GLenum b) { emit("blend", {a,b}); };
    f.BlendEquation = [](gl::GLenum a) { emit("equation", {a}); };
    f.ColorMask = [](gl::GLboolean a, gl::GLboolean b, gl::GLboolean c, gl::GLboolean d) { emit("color", {a,b,c,d}); };
    f.DepthFunc = [](gl::GLenum a) { emit("depthfunc", {a}); };
    f.DepthMask = [](gl::GLboolean a) { emit("depthmask", {a}); };
    f.StencilFunc = [](gl::GLenum a, gl::GLint b, gl::GLuint c) { emit("stencilfunc", {a,unsigned(b),c}); };
    f.StencilOp = [](gl::GLenum a, gl::GLenum b, gl::GLenum c) { emit("stencilop", {a,b,c}); };
    f.StencilMask = [](gl::GLuint a) { emit("stencilmask", {a}); };
    f.CullFace = [](gl::GLenum a) { emit("cull", {a}); };
    f.FrontFace = [](gl::GLenum a) { emit("front", {a}); };
    f.GenTextures = f.GenBuffers = f.GenFramebuffers = f.GenRenderbuffers = [](gl::GLsizei n, gl::GLuint* out) {
        for (int i = 0; i < n; ++i) out[i] = next_id++;
    };
    f.CheckFramebufferStatus = [](gl::GLenum) { return gl::FRAMEBUFFER_COMPLETE; };
    f.CreateShader = [](gl::GLenum) {
        if (fail_allocate_shader) { pending_error = gl::OUT_OF_MEMORY; return gl::GLuint(0); }
        return next_id++;
    };
    f.ShaderSource = [](gl::GLuint id, gl::GLsizei n, const char* const* parts, const gl::GLint*) {
        for (int i = 0; i < n; ++i) shader_sources[id] += parts[i];
    };
    f.GetShaderiv = [](gl::GLuint, gl::GLenum name, gl::GLint* out) { *out = name == gl::COMPILE_STATUS && !fail_compile ? 1 : 0; };
    f.CreateProgram = []() { return next_id++; };
    f.AttachShader = [](gl::GLuint program, gl::GLuint shader) { program_sources[program] += shader_sources[shader]; };
    f.GetProgramiv = [](gl::GLuint, gl::GLenum name, gl::GLint* out) { *out = name == gl::LINK_STATUS ? 1 : 0; };
    f.UseProgram = [](gl::GLuint program) { current_program = program; binds.push_back(std::to_string(program)); };
    f.DeleteProgram = [](gl::GLuint program) { events.push_back("delete:" + std::to_string(program)); };
    f.GetUniformLocation = [](gl::GLuint program, const char* name) {
        return program_sources[program].find(name) == std::string::npos ? gl::GLint(-1) : gl::GLint(-17);
    };
    f.Uniform1i = [](gl::GLint location, gl::GLint unit) {
        require(location == -17 && current_program != 0, "sampler has no current owner");
        events.push_back("sampler:" + std::to_string(current_program) + ":" + std::to_string(unit));
    };
    f.Uniform4fv = [](gl::GLint, gl::GLsizei, const float* values) {
        std::array<uint32_t,4> bits{}; std::memcpy(bits.data(), values, sizeof bits);
        vector_uploads.push_back(bits);
    };
    f.DrawArrays = [](gl::GLenum, gl::GLint, gl::GLsizei count) {
        if (count == 3) { draw_setters.push_back(setters); draw_programs.push_back(current_program); setters.clear(); }
        events.push_back("draw:" + std::to_string(count));
    };
    f.ReadPixels = [](gl::GLint, gl::GLint, gl::GLsizei w, gl::GLsizei h, gl::GLenum, gl::GLenum, void* out) {
        std::memset(out, 0, size_t(w)*size_t(h)*4); events.push_back("readback");
    };
    return f;
}
// The upload completion the next backend's context offers (gl_context.h); none by default, as on a desktop.
const UploadCompletion* next_completion = nullptr;
class RecordingContext : public GlContext {
public:
    gl::Functions api = functions();
    bool mutate_on_load = false;
    const UploadCompletion* completion = next_completion;
    const UploadCompletion* upload_completion() override { return completion; }
    void* proc_address(const char* name) override {
#include "lookup_entries.h"
        return nullptr;
    }
    void swap() override { events.push_back("swap"); }
    void drawable_size(int& width, int& height) override { width = 640; height = 480; }
    const char* name() const override { return "recording-gl"; }
    DriverTraits traits() const override { return kDesktopDriver; }
    uint32_t load_cached_program(const std::string&) override {
        if (mutate_on_load) api.UseProgram(10000); // Binary/compiler hook is outside Programs' shadow.
        return 0;
    }
};
void reset_log() {
    setters.clear(); binds.clear(); events.clear(); draw_setters.clear(); draw_programs.clear(); vector_uploads.clear();
}
PipelineState masked_pipeline() {
    PipelineState p;
    p.blend_enable = p.depth_enable = p.stencil.enable = true;
    p.color_write_mask = 3; p.depth_write = false; p.stencil.write_mask = 15; p.cull = CullMode::Back;
    return p;
}
const std::vector<std::string> expected_pipeline = {
    "enable:3042", "blend:1:0", "equation:32774", "color:1:1:0:0",
    "enable:2929", "depthfunc:515", "depthmask:0", "enable:2960",
    "stencilfunc:519:0:255", "stencilop:7680:7680:7680", "stencilmask:15",
    "enable:2884", "cull:1029", "front:2305"
};
DrawCall packet(FrameList& frame, const PipelineState& pipeline) {
    const float vertices[9] = {-1,-1,0, 1,-1,0, 0,1,0};
    DrawCall draw;
    draw.vertices = frame.append(vertices, sizeof vertices);
    draw.layout.stride = 12; draw.layout.count = 1;
    draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float3, 0};
    draw.count = 3; draw.pipeline = pipeline;
    draw.viewport = {0,0,640,480,0,1};
    return draw;
}
void tail_is_pipeline(const std::vector<std::string>& calls) {
    require(calls.size() >= expected_pipeline.size(), "missing original pipeline calls");
    require(std::equal(expected_pipeline.rbegin(), expected_pipeline.rend(), calls.rbegin()), "pipeline call order/arguments changed");
}
void renderer_sequence() {
    std::string error;
    GpuOptions options; options.probe_frames = {2};
    auto backend = create_gles2_backend(nullptr, options, error);
    require(bool(backend), "actual backend initialization: " + error);
    reset_log();
    FrameList frame;
    frame.begin_frame(1);
    const ClearOp all{true,{0,0,0,1},true,1,true,0};
    frame.begin_pass(Target::Backbuffer, all);
    const auto draw = packet(frame, masked_pipeline());
    frame.draw(draw);
    auto new_alpha = draw; new_alpha.pixel_uniforms.alpha_ref = 0.5f;
    frame.draw(new_alpha);
    frame.clear(all); frame.draw(draw);
    frame.end_pass(); frame.begin_pass(Target::Backbuffer, {}); frame.draw(draw); frame.end_pass(); frame.present();
    require(backend->execute(frame, error), "actual renderer execute: " + error);
    require(draw_setters.size() == 4, "draws skipped");
    tail_is_pipeline(draw_setters[0]); tail_is_pipeline(draw_setters[2]); tail_is_pipeline(draw_setters[3]);
    require(draw_setters[1] == (JSRF_GLES2_STATE_CACHE ? std::vector<std::string>{} : expected_pipeline),
        "equal second draw did not obey cache control");
    require(binds.size() == (JSRF_GLES2_STATE_CACHE ? 4u : 5u), "renderer program bind/reset sequence");
    require(draw_programs[0] == draw_programs[3] && draw_programs[0] != 0, "ordinary program owner changed");
    // Pipeline/program equality must never suppress a changed alpha uniform.
    const std::array<uint32_t,4> alpha_bits{{0x40E00000,0x3F000000,0,0}}; // Always=7, alpha_ref=0.5.
    require(std::find(vector_uploads.begin(), vector_uploads.end(), alpha_bits) != vector_uploads.end(), "changed alpha uniform lost");
    reset_log(); frame.reset(); frame.begin_frame(2); frame.begin_pass(Target::Backbuffer, {});
    frame.draw(packet(frame, masked_pipeline())); frame.end_pass(); frame.present();
    require(backend->execute(frame, error), "frame after present: " + error);
    tail_is_pipeline(draw_setters[0]);
    require(binds.size() == 2 && events.back() == "swap", "probe/present binding reset");
    require(std::find(events.begin(), events.end(), "readback") != events.end(), "probe path absent");
    reset_log(); pending_error = 0x0502; // GL_INVALID_OPERATION (GLES2 error enumeration).
    require(!backend->execute(frame, error) && error.find("GL error") != std::string::npos, "GL error was swallowed");
    reset_log();
    require(backend->execute(frame, error), "error recovery frame: " + error);
    tail_is_pipeline(draw_setters[0]); require(binds.size() == 2, "error recovery suppressed first bind");
}
// A completion whose wait always fails, as a vitaGL readback that reports a GL error would.
struct RefusingCompletion : UploadCompletion {
    bool wait(uint32_t, std::string& err) const override {
        events.push_back("upload wait");
        err = "readback refused";
        return false;
    }
    void* allocate_source(size_t) const override { return nullptr; }
    void free_source(void*) const override {}
};
void upload_failure_fails_frame() {
    std::string error;
    RefusingCompletion completion;
    next_completion = &completion;
    auto backend = create_gles2_backend(nullptr, GpuOptions{}, error);
    next_completion = nullptr;
    require(bool(backend), "backend with direct uploads: " + error);
    reset_log();
    FrameList frame;
    frame.begin_frame(1);
    frame.create_texture(5, TextureDesc{TextureFormat::BC1, 4, 4, 1});
    const uint8_t block[8] = {};
    frame.update_texture(5, 0, block, sizeof block);
    frame.begin_pass(Target::Backbuffer, {}); frame.end_pass(); frame.present();
    require(!backend->execute(frame, error) && error == "texture 5 mip 0: readback refused",
        "a failed direct upload did not fail its frame with its message: " + error);
    require(std::count(events.begin(), events.end(), "upload wait") == 1, "the failed upload was not waited for once");
    // The first failure stays: a later frame's upload reports it again without touching GL.
    reset_log();
    frame.reset(); frame.begin_frame(2);
    frame.update_texture(5, 0, block, sizeof block);
    frame.begin_pass(Target::Backbuffer, {}); frame.end_pass(); frame.present();
    require(!backend->execute(frame, error) && error == "texture 5 mip 0: readback refused", "upload error not kept");
    require(std::count(events.begin(), events.end(), "upload wait") == 0, "a kept upload error waited again");
}
void program_lifecycle() {
    RecordingContext context;
    std::string error;
    {
        Programs programs(context.api, &context);
        require(programs.create(error), "actual Programs creation: " + error);
        const auto generic = programs.stages().id;
        reset_log();
        programs.use_program(generic); programs.use_program(generic);
        require(binds.size() == (JSRF_GLES2_STATE_CACHE ? 1u : 2u), "actual Programs repeat binding");
        DrawCall draw;
        draw.program.vertex = VertexMode::FixedFunction;
        for (auto& stage : draw.program.stages) {
            stage.color_op = StageOp::Modulate; stage.alpha_op = StageOp::SelectArg1;
        }
        const auto first = programs.stages(draw, error).id;
        require(first && first != generic && error.empty() && current_program == first, "lazy sampler owner");
        const auto admitted = binds.size();
        programs.use_program(first);
        require(binds.size() == admitted + (JSRF_GLES2_STATE_CACHE ? 0u : 1u), "admission did not share program shadow");
        programs.use_program(generic); programs.use_program(first);
        require(current_program == first, "A-B-A binding order");
        context.mutate_on_load = true; fail_compile = true;
        draw.program.alpha_test = CompareFunc::Greater;
        require(programs.stages(draw, error).id == generic && !error.empty(), "compiler rejection did not retain generic fallback");
        require(current_program == 10000, "compiler hook fixture did not exercise external binding");
        const auto rejected = binds.size(); programs.use_program(first);
        require(binds.size() == rejected + 1 && current_program == first, "failed compiler hook left stale binding");
        context.mutate_on_load = false; fail_compile = false;
        fail_allocate_shader = true; draw.program.alpha_test = CompareFunc::NotEqual;
        require(programs.stages(draw, error).id == generic && !error.empty() && programs.admission_error() == 0,
            "handled allocation OOM changed generic fallback/error policy");
        const auto rejected_oom = binds.size(); programs.use_program(first);
        require(binds.size() == rejected_oom + 1, "OOM rejection retained stale binding");
        fail_allocate_shader = false;
        // A pre-existing admission error bypasses the compiler hook. It must
        // still invalidate a binding and remain visible to the frame failure.
        context.api.UseProgram(10000); pending_error = 0x0502;
        draw.program.alpha_test = CompareFunc::Less;
        require(programs.stages(draw, error).id == generic && programs.admission_error() == 0x0502, "admission error lost");
        const auto prior_error = binds.size(); programs.use_program(first);
        require(binds.size() == prior_error + 1 && current_program == first, "prior admission error retained stale binding");
        reset_log();
    }
    require(!events.empty() && events.front().find("delete:") == 0, "program lifetime deletion was skipped");
    // The new Programs owner cannot reuse the old owner's binding admission.
    Programs replacement(context.api, &context);
    reset_log(); replacement.use_program(7); replacement.use_program(7);
    require(binds.size() == (JSRF_GLES2_STATE_CACHE ? 1u : 2u), "new Programs owner inherited stale admission");
}
} // namespace

namespace rhi::gles2 {
std::unique_ptr<GlContext> create_context(xplat_window*, const GpuOptions&, std::string&) {
    return std::make_unique<RecordingContext>();
}
}
namespace rhi::detail {
// Keep artifact I/O outside this call-sequence fixture. ReadPixels still runs above.
bool take_due_probes(std::vector<uint64_t>& pending, uint64_t frame) {
    const auto end = std::upper_bound(pending.begin(), pending.end(), frame);
    const bool due = end != pending.begin(); pending.erase(pending.begin(), end); return due;
}
void report_probe(uint64_t, const uint8_t*, uint32_t, uint32_t, const float[4],
    const std::string&, const std::function<void(const std::string&)>&) {}
}
int main() {
    try { renderer_sequence(); upload_failure_fails_frame(); program_lifecycle(); }
    catch (const std::exception& error) { std::cerr << "FAIL " << error.what() << '\n'; return 1; }
    std::cout << "PASS actual renderer and Programs GL sequences, clears/pass/probe/present/error/upload/compiler/delete/owners; cache=" << JSRF_GLES2_STATE_CACHE << '\n';
}
