#include <doctest/doctest.h>
#include "gles2/gl_context.h"
#include "gles2/programs.h"
#include <rhi/draw_types.h>
#include <rhi/vertex_payload.h>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <vector>

namespace {
using namespace rhi;
unsigned shader_calls = 0, deleted_programs = 0;
unsigned created_programs = 0;
unsigned finished = 0;
void RHI_GL_APIENTRY finish_commands() { ++finished; }
gl::GLuint RHI_GL_APIENTRY fail_shader(gl::GLenum) { ++shader_calls; return 1; }
void RHI_GL_APIENTRY shader_source(gl::GLuint, gl::GLsizei, const gl::GLchar* const*, const gl::GLint*) {}
void RHI_GL_APIENTRY object_action(gl::GLuint) {}
void RHI_GL_APIENTRY shader_status(gl::GLuint, gl::GLenum, gl::GLint* status) { *status = 0; }
void RHI_GL_APIENTRY delete_program(gl::GLuint) { ++deleted_programs; }
gl::GLint RHI_GL_APIENTRY uniform_location(gl::GLuint, const gl::GLchar*) { return 7; }
gl::GLint RHI_GL_APIENTRY missing_point_uniform(gl::GLuint, const gl::GLchar* name) {
    return std::string(name) == "world_view_proj" ? -1 : 7;
}
void RHI_GL_APIENTRY set_sampler(gl::GLint, gl::GLint) {}
gl::GLint attribute_limit = 8;
void RHI_GL_APIENTRY get_attribute_limit(gl::GLenum, gl::GLint* result) { *result = attribute_limit; }
void RHI_GL_APIENTRY successful_status(gl::GLuint, gl::GLenum, gl::GLint* status) { *status = 1; }
gl::GLuint RHI_GL_APIENTRY new_program() { return ++created_programs; }
gl::GLuint RHI_GL_APIENTRY no_shader(gl::GLenum) { ++shader_calls; return 0; }
gl::GLuint RHI_GL_APIENTRY no_program() { ++created_programs; return 0; }
gl::GLenum mock_error = 0;
gl::GLenum RHI_GL_APIENTRY get_error() { const auto error = mock_error; mock_error = 0; return error; }
gl::GLuint RHI_GL_APIENTRY oom_shader(gl::GLenum) { ++shader_calls; mock_error = gl::OUT_OF_MEMORY; return 0; }
void RHI_GL_APIENTRY attach(gl::GLuint, gl::GLuint) {}
void RHI_GL_APIENTRY attribute(gl::GLuint, gl::GLuint, const gl::GLchar*) {}
struct CacheContext : gles2::GlContext {
    std::vector<std::string> identities;
    std::vector<std::string> saved;
    bool hit = true;
    unsigned pair_begins = 0, pair_ends = 0;
    std::vector<std::pair<bool,bool>> compiler_stages;
    bool defer = false;
    unsigned warmup_completions = 0;
    std::vector<gles2::ShaderPlan> queued, pending;
    void* proc_address(const char*) override { return nullptr; }
    void swap() override {}
    void drawable_size(int& width, int& height) override { width = height = 1; }
    const char* name() const override { return "cache test"; }
    gles2::DriverTraits traits() const override { return {}; }
    uint32_t load_cached_program(const std::string& identity) override {
        identities.push_back(identity);
        return hit ? uint32_t(100 + identities.size()) : 0;
    }
    void save_cached_program(uint32_t, const std::string& identity) override { saved.push_back(identity); }
    void begin_shader_pair() override { ++pair_begins; }
    void shader_compiler_stage(bool vertex,bool strict) override { compiler_stages.emplace_back(vertex,strict); }
    void end_shader_pair() override { ++pair_ends; }
    bool defer_vertex_compilation() const override { return defer; }
    bool queue_shader_plan(const gles2::ShaderPlan& plan) override { queued.push_back(plan); return true; }
    bool next_shader_plan(gles2::ShaderPlan& plan) override {
        if (pending.empty()) return false;
        plan = pending.front(); pending.erase(pending.begin()); return true;
    }
    void shader_warmup_complete() override { ++warmup_completions; }
};
}
TEST_CASE("Programs vertex pairs: cold gameplay defers compile and startup warms the exact owned pair") {
    shader_calls = deleted_programs = created_programs = 0;
    gl::Functions gl{};
    gl.CreateShader = &fail_shader; gl.ShaderSource = &shader_source; gl.CompileShader = &object_action;
    gl.GetShaderiv = &successful_status; gl.DeleteShader = &object_action;
    gl.CreateProgram = &new_program; gl.AttachShader = &attach; gl.BindAttribLocation = &attribute;
    gl.LinkProgram = &object_action; gl.GetProgramiv = &successful_status;
    gl.DeleteProgram = &delete_program; gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action; gl.Uniform1i = &set_sampler;
    CacheContext context;
    context.defer = true;
    std::string reason;
    {
        gles2::Programs programs(gl, &context);
        REQUIRE(programs.create(reason));
        context.hit = false;
        xshader::Instruction move;
        move.mac = xshader::MacOp::Mov; move.a.type = xshader::RegType::Input;
        move.output = xshader::Output::Pos; move.output_mask = 15; move.final = true;
        auto shader = VertexProgramSnapshot::create(xshader::Program{{move}}, {}, reason);
        REQUIRE(bool(shader));
        float constants[192][4]{};
        DrawCall draw; draw.program.vertex = VertexMode::Nv2a;
        draw.vertex_data = VertexDrawData::create(shader, constants, 640,480,1,reason);
        CHECK(programs.vertex(draw, reason) == nullptr);
        CHECK(reason == "NV2A pair queued for next startup");
        CHECK(shader_calls == 0); CHECK(context.pair_begins == 0);
        CHECK(programs.vertex(draw, reason) == nullptr);
        REQUIRE(context.queued.size() == 1);
        CHECK(gles2::shader_plan_identity(context.queued.front()) == context.identities.back());
    }
    context.pending = context.queued;
    context.hit = true;
    {
        gles2::Programs programs(gl, &context);
        REQUIRE(programs.create(reason));
        CHECK(shader_calls == 2); CHECK(created_programs == 1);
        REQUIRE(context.saved.size() == 1);
        CHECK(context.saved.front() == gles2::shader_plan_identity(context.queued.front()));
        CHECK(context.compiler_stages == std::vector<std::pair<bool,bool>>{{true,true},{false,true}});
        CHECK(context.pair_begins == 1); CHECK(context.pair_ends == 1);
        CHECK(context.pending.empty());
    }
}
TEST_CASE("Programs vertex pairs: numeric updates reuse source while fragment structure and input bindings differ") {
    deleted_programs = 0; finished = 0;
    gl::Functions gl{};
    gl.DeleteProgram = &delete_program; gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action; gl.Uniform1i = &set_sampler; gl.Finish = &finish_commands;
    CacheContext context;
    context.defer = true; // cache hits remain GPU-admissible in deferred gameplay
    {
        gles2::Programs programs(gl, &context);
        std::string reason;
        REQUIRE(programs.create(reason));
        xshader::Instruction move;
        move.mac = xshader::MacOp::Mov; move.a.type = xshader::RegType::Input;
        move.output = xshader::Output::Pos; move.output_mask = 15; move.final = true;
        auto shader = VertexProgramSnapshot::create(xshader::Program{{move}}, {}, reason);
        REQUIRE(bool(shader));
        float constants[192][4]{};
        DrawCall draw; draw.program.vertex = VertexMode::Nv2a;
        draw.vertex_data = VertexDrawData::create(shader, constants, 640,480,1,reason);
        const auto* first = programs.vertex(draw, reason);
        REQUIRE_MESSAGE(first, reason);
        const auto first_id = first->pixel.id;
        CHECK(context.identities.back().find("nv2a_vertex") != std::string::npos);
        CHECK(context.identities.back().find("strict NV2A vertex") != std::string::npos);
        draw.vertex_data = VertexDrawData::create(shader, constants, 320,240,16777215,reason);
        CHECK(programs.vertex(draw,reason)->pixel.id == first_id);
        draw.program.combiners = true;
        const auto* combined = programs.vertex(draw,reason);
        REQUIRE(combined);
        CHECK(combined->pixel.id != first_id);
        move.input_index = 3;
        shader = VertexProgramSnapshot::create(xshader::Program{{move}}, {},reason);
        draw.vertex_data = VertexDrawData::create(shader,constants,640,480,1,reason);
        REQUIRE(programs.vertex(draw,reason));
        REQUIRE(context.identities.size() == 6);
        CHECK(context.identities[3] != context.identities[4]);
        CHECK(context.identities[4] != context.identities[5]);
        draw.layout.stride = 20;
        draw.layout.count = 1;
        draw.layout.attributes[0] = {AttribSlot(0),AttribType::Float4,4};
        REQUIRE(programs.vertex(draw,reason));
        REQUIRE(context.identities.size() == 7);
        CHECK(context.identities[6].find("layout stride 20") != std::string::npos);
        CHECK(context.identities[5] != context.identities[6]);
        CHECK(finished == 0); CHECK(deleted_programs == 0);
    }
    CHECK(finished == 1); CHECK(deleted_programs == 7);
}
TEST_CASE("Programs stage pairs: stage structure changes native identity but alpha reference does not") {
    gl::Functions gl{};
    gl.DeleteProgram = &delete_program; gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action; gl.Uniform1i = &set_sampler;
    CacheContext context;
    gles2::Programs programs(gl, &context);
    std::string reason;
    REQUIRE(programs.create(reason));
    xshader::Instruction move;
    move.mac = xshader::MacOp::Mov; move.a.type = xshader::RegType::Input;
    move.output = xshader::Output::Pos; move.output_mask = 15; move.final = true;
    auto shader = VertexProgramSnapshot::create(xshader::Program{{move}}, {}, reason);
    REQUIRE(bool(shader));
    float constants[192][4]{};
    DrawCall draw; draw.program.vertex = VertexMode::Nv2a;
    draw.vertex_data = VertexDrawData::create(shader, constants, 640, 480, 1, reason);
    draw.program.stages[0].color_op = StageOp::SelectArg1;
    draw.program.stages[0].color_arg1 = StageArg::Diffuse;
    const auto* first = programs.vertex(draw, reason);
    REQUIRE(first);
    const auto first_id = first->pixel.id;
    draw.pixel_uniforms.alpha_ref = 0.25f;
    CHECK(programs.vertex(draw, reason)->pixel.id == first_id);
    draw.program.stages[0].color_arg1 = StageArg::Texture;
    const auto* textured = programs.vertex(draw, reason);
    REQUIRE(textured);
    CHECK(textured->pixel.id != first_id);
    draw.program.alpha_test = CompareFunc::Greater;
    const auto* tested = programs.vertex(draw, reason);
    REQUIRE(tested);
    CHECK(tested->pixel.id != textured->pixel.id);
}

TEST_CASE("Programs startup plans: fixed stage warmup preserves the fixed compiler profile") {
    shader_calls = created_programs = 0;
    gl::Functions gl{};
    gl.CreateShader = &fail_shader; gl.ShaderSource = &shader_source; gl.CompileShader = &object_action;
    gl.GetShaderiv = &successful_status; gl.DeleteShader = &object_action;
    gl.CreateProgram = &new_program; gl.AttachShader = &attach; gl.BindAttribLocation = &attribute;
    gl.LinkProgram = &object_action; gl.GetProgramiv = &successful_status;
    gl.DeleteProgram = &delete_program; gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action; gl.Uniform1i = &set_sampler;
    CacheContext context;
    context.defer = true;
    std::string reason;
    {
        gles2::Programs programs(gl, &context);
        REQUIRE(programs.create(reason));
        context.hit = false;
        DrawCall draw; draw.program.vertex = VertexMode::FixedFunction;
        draw.program.stages[0].color_op = StageOp::SelectArg1;
        draw.program.stages[0].color_arg1 = StageArg::Diffuse;
        CHECK(programs.stages(draw, reason).id == programs.stages().id);
        CHECK(reason == "stage pair queued for next startup");
        CHECK(shader_calls == 0); CHECK(context.pair_begins == 0);
        draw.pixel_uniforms.alpha_ref = 0.75f;
        CHECK(programs.stages(draw, reason).id == programs.stages().id);
        REQUIRE(context.queued.size() == 1);
        CHECK_FALSE(context.queued.front().strict_vertex);
        CHECK(gles2::shader_plan_identity(context.queued.front()) == context.identities.back());
    }
    const auto plan = context.queued.front();
    context.pending = context.queued; context.hit = true;
    gles2::Programs programs(gl, &context);
    REQUIRE(programs.create(reason));
    CHECK(shader_calls == 2);
    REQUIRE(context.saved.size() == 1);
    CHECK(context.saved.front() == gles2::shader_plan_identity(plan));
    CHECK(context.compiler_stages == std::vector<std::pair<bool,bool>>{{true,false},{false,false}});
    CHECK(context.warmup_completions == 2); // Before any guest draw on each renderer startup.
}

TEST_CASE("Programs stage pairs: certified comparison has its own key and cold fallback keeps original uniforms") {
    gl::Functions gl{};
    gl.DeleteProgram = &delete_program; gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action; gl.Uniform1i = &set_sampler;
    CacheContext context;
    gles2::Programs programs(gl,&context);
    std::string reason;
    REQUIRE(programs.create(reason));
    DrawCall draw; draw.program.vertex = VertexMode::FixedFunction;
    draw.program.alpha_test = CompareFunc::Greater; draw.pixel_uniforms.alpha_ref = 0.5f;
    const auto tested = programs.stages(draw,reason).id;
    const auto opaque = programs.stages(draw,CompareFunc::Always,reason).id;
    CHECK(opaque != tested); CHECK(draw.program.alpha_test == CompareFunc::Greater);
    CHECK(draw.pixel_uniforms.alpha_ref == 0.5f);
    CHECK(programs.stages(draw,reason).id == tested);
    CHECK(programs.stages(draw,CompareFunc::Always,reason).id == opaque);
    context.hit = false; context.defer = true;
    draw.program.stages[0].color_op = StageOp::SelectArg1;
    CHECK(programs.stages(draw,CompareFunc::Always,reason).id == programs.stages().id);
    CHECK(reason == "stage pair queued for next startup");
    CHECK(draw.program.alpha_test == CompareFunc::Greater);
    REQUIRE(context.queued.size() == 1);
    CHECK(context.queued[0].fragment.find("discard") == std::string::npos);
}

TEST_CASE("Programs stage pairs: stages and combiners share eight stable admissions and generic saturation") {
    gl::Functions gl{};
    gl.DeleteProgram = &delete_program; gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action; gl.Uniform1i = &set_sampler;
    CacheContext context;
    gles2::Programs programs(gl, &context);
    std::string reason;
    REQUIRE(programs.create(reason));
    DrawCall draw; draw.program.vertex = VertexMode::FixedFunction;
    draw.program.alpha_test = CompareFunc::Never;
    draw.program.stages[0].color_op = StageOp::SelectArg1;
    draw.program.stages[0].color_arg1 = StageArg::Diffuse;
    const auto first = programs.stages(draw, reason).id;
    REQUIRE(first != programs.stages().id);
    for (int comparison = 1; comparison <= 4; ++comparison) {
        draw.program.alpha_test = CompareFunc(comparison);
        CHECK(programs.stages(draw, reason).id != programs.stages().id);
    }
    draw.program.combiners = true;
    for (int comparison : {0, 5, 6}) {
        draw.program.alpha_test = CompareFunc(comparison);
        const auto id = programs.combiner(draw, reason).id;
        CHECK(id != programs.combiners().id);
        CHECK(id != first); // A zero combiner key must not alias a stage entry.
    }
    const auto attempts = context.identities.size();
    draw.program.combiners = false;
    draw.program.alpha_test = CompareFunc::Always;
    CHECK(programs.stages(draw, reason).id == programs.stages().id);
    CHECK(reason == "stage variant budget reached");
    draw.program.alpha_test = CompareFunc::Never;
    CHECK(programs.stages(draw, reason).id == first);
    CHECK(reason.empty());
    CHECK(context.identities.size() == attempts);
}

TEST_CASE("Programs stage pairs: failed allocations stay remembered and unexpected errors stay visible") {
    gl::Functions gl{};
    gl.DeleteProgram = &delete_program; gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action; gl.Uniform1i = &set_sampler;
    gl.CreateShader = &oom_shader; gl.GetError = &get_error;
    CacheContext context;
    gles2::Programs programs(gl, &context);
    std::string reason;
    REQUIRE(programs.create(reason));
    context.hit = false; shader_calls = 0; mock_error = 0;
    DrawCall draw; draw.program.vertex = VertexMode::FixedFunction;
    CHECK(programs.stages(draw, reason).id == programs.stages().id);
    CHECK(reason.find("allocate") != std::string::npos);
    CHECK(programs.admission_error() == 0);
    CHECK(shader_calls == 1);
    CHECK(programs.stages(draw, reason).id == programs.stages().id);
    CHECK(shader_calls == 1);
    draw.program.alpha_test = CompareFunc::Greater;
    mock_error = 0x0500; // GL_INVALID_ENUM, already pending before admission.
    CHECK(programs.stages(draw, reason).id == programs.stages().id);
    CHECK(programs.admission_error() == 0x0500);
    CHECK(reason == "GL error before stage admission");
    CHECK(shader_calls == 1);
}

TEST_CASE("Programs stage pairs: fallback-only stage keys cannot crowd out fixed draws and combiners") {
    gl::Functions gl{};
    gl.DeleteProgram = &delete_program; gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action; gl.Uniform1i = &set_sampler;
    CacheContext context;
    gles2::Programs programs(gl, &context);
    std::string reason;
    REQUIRE(programs.create(reason));
    DrawCall draw; draw.program.vertex = VertexMode::PreTransformed;
    for (int comparison = 0; comparison < 8; ++comparison) {
        draw.program.alpha_test = CompareFunc(comparison);
        CHECK(programs.stages(draw, reason).id == programs.stages().id);
    }
    CHECK(context.identities.size() == 3); // No cold admission/source creation.
    draw.program.vertex = VertexMode::FixedFunction;
    draw.program.alpha_test = CompareFunc::Always;
    const auto first = programs.stages(draw, reason).id;
    CHECK(first != programs.stages().id);
    for (int comparison = 0; comparison < 4; ++comparison) {
        draw.program.alpha_test = CompareFunc(comparison);
        CHECK(programs.stages(draw, reason).id != programs.stages().id);
    }
    draw.program.combiners = true;
    for (int comparison : {0, 7}) {
        draw.program.alpha_test = CompareFunc(comparison);
        CHECK(programs.combiner(draw, reason).id != programs.combiners().id);
    }
    draw.program.combiners = false; draw.program.vertex = VertexMode::PreTransformed;
    CHECK(programs.stages(draw, reason).id == first); // Same fixed entry is safe to reuse.
    CHECK(context.identities.size() == 10);
}

TEST_CASE("Programs cache: a hit loads all three programs without invoking the shader compiler") {
    shader_calls = deleted_programs = 0;
    rhi::gl::Functions gl{};
    gl.CreateShader = &fail_shader;
    gl.ShaderSource = &shader_source;
    gl.CompileShader = &object_action;
    gl.GetShaderiv = &shader_status;
    gl.DeleteShader = &object_action;
    gl.DeleteProgram = &delete_program;
    gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action;
    gl.Uniform1i = &set_sampler;
    CacheContext context;
    {
        rhi::gles2::Programs programs(gl, &context);
        std::string err;
        REQUIRE(programs.create(err));
        CHECK(shader_calls == 0);
        REQUIRE(context.identities.size() == 3);
        CHECK(context.identities[0] != context.identities[1]);
        CHECK(context.identities[1] != context.identities[2]);
        CHECK(context.identities[0].find("#version 100") != std::string::npos);
        CHECK(context.identities[0].find("in_position") != std::string::npos);
        CHECK(context.identities[2].find("in_corner") != std::string::npos);
        CHECK(programs.stages().id == 101);
        CHECK(programs.combiners().id == 102);
        CHECK(programs.present().id == 103);
        CHECK(context.pair_begins == 0);
    }
    CHECK(deleted_programs == 3);
}

TEST_CASE("Programs cache: a rejected entry compiles source and saves all linked programs") {
    shader_calls = deleted_programs = created_programs = 0;
    rhi::gl::Functions gl{};
    gl.CreateShader = &fail_shader;  // Counts calls; the successful status below lets each compile finish.
    gl.ShaderSource = &shader_source;
    gl.CompileShader = &object_action;
    gl.GetShaderiv = &successful_status;
    gl.DeleteShader = &object_action;
    gl.CreateProgram = &new_program;
    gl.AttachShader = &attach;
    gl.BindAttribLocation = &attribute;
    gl.LinkProgram = &object_action;
    gl.GetProgramiv = &successful_status;
    gl.DeleteProgram = &delete_program;
    gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action;
    gl.Uniform1i = &set_sampler;
    CacheContext context;
    context.hit = false;
    {
        rhi::gles2::Programs programs(gl, &context);
        std::string err;
        REQUIRE(programs.create(err));
        CHECK(shader_calls == 6);
        CHECK(created_programs == 3);
        CHECK(context.saved == context.identities);
        CHECK(context.saved.size() == 3);
        CHECK(context.pair_begins == 3);
        CHECK(context.pair_ends == 3);
        REQUIRE(context.compiler_stages.size() == 6);
        CHECK(context.compiler_stages[0] == std::make_pair(true,false));
        CHECK(context.compiler_stages[1] == std::make_pair(false,false));
    }
    CHECK(deleted_programs == 3);
}

TEST_CASE("Programs vertex pairs: rejected compile is remembered and strict profile restores the pair") {
    shader_calls = deleted_programs = 0;
    gl::Functions gl{};
    gl.CreateShader = &fail_shader; gl.ShaderSource = &shader_source; gl.CompileShader = &object_action;
    gl.GetShaderiv = &shader_status; gl.DeleteShader = &object_action;
    gl.DeleteProgram = &delete_program; gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action; gl.Uniform1i = &set_sampler;
    CacheContext context;
    gles2::Programs programs(gl,&context);
    std::string reason;
    REQUIRE(programs.create(reason));
    context.hit = false;
    xshader::Instruction move;
    move.mac = xshader::MacOp::Mov; move.a.type = xshader::RegType::Input;
    move.output = xshader::Output::Pos; move.output_mask = 15; move.final = true;
    auto shader = VertexProgramSnapshot::create(xshader::Program{{move}},{},reason);
    REQUIRE(bool(shader));
    float constants[192][4]{};
    DrawCall draw; draw.program.vertex = VertexMode::Nv2a;
    draw.vertex_data = VertexDrawData::create(shader,constants,640,480,1,reason);
    CHECK(programs.vertex(draw,reason) == nullptr);
    CHECK(reason.find("compile") != std::string::npos);
    CHECK(programs.vertex(draw,reason) == nullptr);
    CHECK(shader_calls == 1); CHECK(context.pair_begins == 1); CHECK(context.pair_ends == 1);
    REQUIRE(context.compiler_stages.size() == 1);
    CHECK(context.compiler_stages[0] == std::make_pair(true,true));
}

TEST_CASE("Programs vertex pairs: bounded ownership keeps admitted handles alive and remembers saturation") {
    deleted_programs = finished = 0;
    gl::Functions gl{};
    gl.DeleteProgram = &delete_program; gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action; gl.Uniform1i = &set_sampler; gl.Finish = &finish_commands;
    CacheContext context;
    {
        gles2::Programs programs(gl,&context);
        std::string reason; REQUIRE(programs.create(reason));
        float constants[192][4]{};
        DrawCall draw; draw.program.vertex = VertexMode::Nv2a;
        gl::GLuint first = 0;
        for (size_t i = 0; i <= gles2::kMaxVertexVariants; ++i) {
            xshader::Instruction move;
            move.mac = xshader::MacOp::Mov; move.a.type = xshader::RegType::Input;
            move.input_index = uint8_t(i % 16); move.a.negate = i >= 16;
            move.output = xshader::Output::Pos; move.output_mask = i == 32 ? 14 : 15; move.final = true;
            auto shader = VertexProgramSnapshot::create(xshader::Program{{move}},{},reason);
            REQUIRE(bool(shader));
            draw.vertex_data = VertexDrawData::create(shader,constants,640,480,1,reason);
            const auto* admitted = programs.vertex(draw,reason);
            if (i < gles2::kMaxVertexVariants) {
                REQUIRE_MESSAGE(admitted,reason);
                if (i == 0) first = admitted->pixel.id;
            } else {
                CHECK(admitted == nullptr); CHECK(reason == "vertex pair budget reached");
            }
        }
        CHECK(first == 104); CHECK(deleted_programs == 0); CHECK(finished == 0);
        CHECK(context.identities.size() == 3 + gles2::kMaxVertexVariants);
    }
    CHECK(deleted_programs == 3 + gles2::kMaxVertexVariants); CHECK(finished == 1);
}

TEST_CASE("Programs vertex pairs: bounded pairs have their own budget and fall back to the strict pair") {
    gl::Functions gl{};
    gl.DeleteProgram = &delete_program; gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action; gl.Uniform1i = &set_sampler; gl.Finish = &finish_commands;
    CacheContext context;
    gles2::Programs programs(gl,&context);
    std::string reason; REQUIRE(programs.create(reason));
    const size_t startup = context.identities.size();
    float constants[192][4]{};
    DrawCall draw; draw.program.vertex = VertexMode::Nv2a;
    // Shader i: oPos = v[i % 16] * c[i / 16], a product, so the bounded source differs from the strict one.
    const auto make_shader = [&](size_t i) {
        xshader::Instruction mul;
        mul.mac = xshader::MacOp::Mul; mul.a.type = xshader::RegType::Input; mul.input_index = uint8_t(i % 16);
        mul.b.type = xshader::RegType::Constant; mul.constant_index = int(i / 16);
        mul.output = xshader::Output::Pos; mul.output_mask = 15; mul.final = true;
        xshader::VertexGlslLimits limits; limits.arithmetic = xshader::VertexArithmetic::Bounded;
        auto shader = VertexProgramSnapshot::create(xshader::Program{{mul}},limits,reason);
        REQUIRE_MESSAGE(bool(shader),reason);
        return shader;
    };
    const auto admit = [&](size_t i, bool bounded_bindings) {
        draw.vertex_data = VertexDrawData::create(make_shader(i),constants,640,480,1,reason,bounded_bindings);
        REQUIRE(bool(draw.vertex_data));
        CHECK((draw.vertex_data->lowering().arithmetic == xshader::VertexArithmetic::Bounded) == bounded_bindings);
        return programs.vertex(draw,reason);
    };
    const auto last_is_bounded = [&] { return context.identities.back().find("nv_mulf") != std::string::npos; };
    size_t shader = 0;
    for (; shader < gles2::kMaxBoundedVertexVariants; ++shader) {
        REQUIRE_MESSAGE(admit(shader,true),reason);
        CHECK(last_is_bounded());
    }
    CHECK(programs.bounded_fallbacks() == 0);
    // The bounded budget is full: the next bounded draw gets its strict pair, exact for the same bindings.
    REQUIRE_MESSAGE(admit(shader++,true),reason);
    CHECK_FALSE(last_is_bounded());
    CHECK(programs.bounded_fallbacks() == 1);
    CHECK(programs.bounded_fallback_reason() == "bounded vertex pair budget reached");
    // The strict budget is still the whole 32: one strict pair is used, 31 more fit, then it saturates as before.
    for (size_t strict = 1; strict < gles2::kMaxVertexVariants; ++strict)
        REQUIRE_MESSAGE(admit(shader++,false),reason);
    CHECK(admit(shader++,false) == nullptr); CHECK(reason == "vertex pair budget reached");
    // An admitted bounded pair stays usable after both budgets fill.
    REQUIRE(admit(0,true)); CHECK(programs.bounded_fallbacks() == 1);
    CHECK(context.identities.size() == startup + gles2::kMaxBoundedVertexVariants + gles2::kMaxVertexVariants);
}

TEST_CASE("Programs vertex pairs: the identity log holds the strict pair of every bounded pair") {
    // Which lowering a draw takes depends on its data (any bound constant, any float lane it reads), so a program that
    // always qualified in the PC run can need its strict pair on the device. The offline seed is built from this log,
    // so a bounded pair's entry comes with its strict twin (README, "Preparing the Vita's shader cache offline").
    gl::Functions gl{};
    gl.DeleteProgram = &delete_program; gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action; gl.Uniform1i = &set_sampler; gl.Finish = &finish_commands;
    std::string reason;
    float constants[192][4]{};
    xshader::Instruction mul;
    mul.mac = xshader::MacOp::Mul; mul.a.type = xshader::RegType::Input; mul.input_index = 0;
    mul.b.type = xshader::RegType::Constant; mul.constant_index = 0;
    mul.output = xshader::Output::Pos; mul.output_mask = 15; mul.final = true;
    xshader::VertexGlslLimits limits; limits.arithmetic = xshader::VertexArithmetic::Bounded;
    auto shader = VertexProgramSnapshot::create(xshader::Program{{mul}},limits,reason);
    REQUIRE_MESSAGE(bool(shader),reason);

    // The NV2A pair identity a run admits for one draw (the last one its cache context was asked about).
    const auto identity_of = [&](bool bounded_bindings, bool points, bool combiners, const std::string& log_folder) {
        CacheContext context;
        gles2::Programs programs(gl,&context);
        if (!log_folder.empty()) programs.log_identities_to(log_folder,[](const std::string&) {});
        std::string why; REQUIRE(programs.create(why));
        DrawCall draw; draw.program.vertex = VertexMode::Nv2a;
        draw.program.combiners = combiners;
        draw.prim = points ? Prim::PointList : Prim::TriangleList;
        draw.layout.stride = 16; draw.layout.count = 1;
        draw.layout.attributes[0] = {AttribSlot::Position,AttribType::Float4,0};
        draw.vertex_data = VertexDrawData::create(shader,constants,640,480,1,why,bounded_bindings);
        REQUIRE(bool(draw.vertex_data));
        CHECK((draw.vertex_data->lowering().arithmetic == xshader::VertexArithmetic::Bounded) == bounded_bindings);
        REQUIRE_MESSAGE(programs.vertex(draw,why),why);
        return context.identities.back();
    };
    const auto logged = [](const std::filesystem::path& folder) {
        std::vector<std::string> identities;
        for (const auto& entry : std::filesystem::directory_iterator(folder)) {
            std::ifstream file(entry.path(),std::ios::binary);
            identities.emplace_back(std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>());
        }
        return identities;
    };
    const auto has = [](const std::vector<std::string>& identities, const std::string& identity) {
        return std::find(identities.begin(),identities.end(),identity) != identities.end();
    };

    for (const bool points : {false,true}) {
        for (const bool combiners : {false,true}) {
            CAPTURE(points); CAPTURE(combiners);
            const auto folder = std::filesystem::temp_directory_path() / "jsrf_gles2_bounded_identity_log_test";
            std::filesystem::remove_all(folder);
            std::filesystem::create_directories(folder);
            const std::string bounded = identity_of(true,points,combiners,folder.string());
            // What an ordinary run, with no bounded pair, admits for the same draw: the pair the log must also hold.
            const std::string strict = identity_of(false,points,combiners,"");
            REQUIRE(bounded != strict);
            CHECK(bounded.find("nv_mulf") != std::string::npos);
            CHECK(strict.find("nv_mulf") == std::string::npos);
            const auto identities = logged(folder);
            CHECK(has(identities,bounded));
            CHECK(has(identities,strict));
            std::filesystem::remove_all(folder);
        }
    }

    // A strict draw logs its own pair only: there is no twin of a pair that is already the strict one.
    const auto folder = std::filesystem::temp_directory_path() / "jsrf_gles2_strict_identity_log_test";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    const size_t startup = [&] {
        CacheContext context; gles2::Programs programs(gl,&context);
        std::string why; REQUIRE(programs.create(why));
        return context.identities.size();
    }();
    const std::string strict = identity_of(false,false,false,folder.string());
    CHECK(logged(folder).size() == startup + 1);
    CHECK(has(logged(folder),strict));
    std::filesystem::remove_all(folder);
}

TEST_CASE("Programs vertex pairs: a deferred draw gets its pair from its own arena bytes") {
    gl::Functions gl{};
    gl.DeleteProgram = &delete_program; gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action; gl.Uniform1i = &set_sampler; gl.Finish = &finish_commands;
    CacheContext context;
    gles2::Programs programs(gl,&context);
    std::string reason; REQUIRE(programs.create(reason));
    float constants[192][4]{};
    xshader::Instruction mul;
    mul.mac = xshader::MacOp::Mul; mul.a.type = xshader::RegType::Input; mul.input_index = 0;
    mul.b.type = xshader::RegType::Constant; mul.constant_index = 0;
    mul.output = xshader::Output::Pos; mul.output_mask = 15; mul.final = true;
    xshader::VertexGlslLimits limits; limits.arithmetic = xshader::VertexArithmetic::Bounded;
    auto shader = VertexProgramSnapshot::create(xshader::Program{{mul}},limits,reason);
    REQUIRE_MESSAGE(bool(shader),reason);
    DrawCall draw; draw.program.vertex = VertexMode::Nv2a;
    draw.layout.stride = 16; draw.layout.count = 1;
    draw.layout.attributes[0] = {AttribSlot::Position,AttribType::Float4,0};
    draw.vertex_data = VertexDrawData::create_deferred(shader,constants,640,480,1,reason);
    REQUIRE(bool(draw.vertex_data));
    // A frame arena with 16 bytes of padding in front of the draw's three vertices.
    std::vector<uint8_t> arena(16 + 3 * 16, 0xFF);
    float vertices[3][4] = {{1,2,3,4},{5,6,7,8},{9,10,11,12}};
    std::memcpy(arena.data() + 16, vertices, sizeof vertices);
    draw.vertices = {16, 3 * 16};
    const auto last_is_bounded = [&] { return context.identities.back().find("nv_mulf") != std::string::npos; };
    // No arena given: the strict pair, which renders any draw exactly.
    REQUIRE_MESSAGE(programs.vertex(draw,reason),reason);
    CHECK_FALSE(last_is_bounded());
    CHECK(&draw.vertex_data->lowering() == &draw.vertex_data->shader().lowered());
    // With its arena: the bytes are bounded, so the bounded pair.
    draw.vertex_data = VertexDrawData::create_deferred(shader,constants,640,480,1,reason);
    REQUIRE_MESSAGE(programs.vertex(draw,reason,0,arena.data()),reason);
    CHECK(last_is_bounded());
    CHECK(&draw.vertex_data->lowering() == draw.vertex_data->shader().bounded_lowering());
    // A NaN in a vertex the draw uses (the arena range ends at the third vertex; the byte after it is not read).
    const float nan = std::numeric_limits<float>::quiet_NaN();
    std::memcpy(arena.data() + 16 + 2 * 16 + 4, &nan, 4);
    draw.vertex_data = VertexDrawData::create_deferred(shader,constants,640,480,1,reason);
    REQUIRE_MESSAGE(programs.vertex(draw,reason,0,arena.data()),reason);
    CHECK(&draw.vertex_data->lowering() == &draw.vertex_data->shader().lowered());
    // The draw's range is what is read: shorten it to two vertices and the NaN is outside it.
    draw.vertices = {16, 2 * 16};
    draw.vertex_data = VertexDrawData::create_deferred(shader,constants,640,480,1,reason);
    REQUIRE_MESSAGE(programs.vertex(draw,reason,0,arena.data()),reason);
    CHECK(&draw.vertex_data->lowering() == draw.vertex_data->shader().bounded_lowering());
}

TEST_CASE("Programs vertex pairs: point outputs have separate identities and retained cache hits") {
    gl::Functions gl{};
    gl.DeleteProgram = &delete_program; gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action; gl.Uniform1i = &set_sampler;
    CacheContext context;
    gles2::Programs programs(gl,&context);
    std::string reason; REQUIRE(programs.create(reason));
    xshader::Instruction move;
    move.mac = xshader::MacOp::Mov; move.a.type = xshader::RegType::Input;
    move.output = xshader::Output::Pos; move.output_mask = 15; move.final = true;
    auto shader = VertexProgramSnapshot::create(xshader::Program{{move}}, {}, reason);
    float constants[192][4]{};
    DrawCall draw; draw.program.vertex = VertexMode::Nv2a;
    draw.vertex_data = VertexDrawData::create(shader,constants,640,480,1,reason);
    const auto* triangle = programs.vertex(draw,reason);
    REQUIRE_MESSAGE(triangle,reason);
    draw.prim = Prim::PointList;
    const auto* point = programs.vertex(draw,reason);
    REQUIRE_MESSAGE(point,reason);
    CHECK(point != triangle);
    REQUIRE(context.identities.size() == 5);
    CHECK(context.identities[3] != context.identities[4]);
    CHECK(context.identities[4].find("gl_PointSize = max(1.0, result_pts.x)") != std::string::npos);
    CHECK(programs.vertex(draw,reason) == point);
    draw.prim = Prim::TriangleList;
    CHECK(programs.vertex(draw,reason) == triangle);
    CHECK(context.identities.size() == 5);
}

TEST_CASE("Programs vertex pairs: point lowering preserves declared inputs and undeclared zero") {
    shader_calls = 0;
    gl::Functions gl{};
    gl.DeleteProgram = &delete_program; gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action; gl.Uniform1i = &set_sampler;
    CacheContext context;
    gles2::Programs programs(gl,&context);
    std::string reason;
    REQUIRE(programs.create(reason));

    xshader::Instruction color;
    color.mac = xshader::MacOp::Mov; color.a.type = xshader::RegType::Input;
    color.input_index = 0; color.output = xshader::Output::D0; color.output_mask = 15;
    auto position = color;
    position.input_index = 3; position.output = xshader::Output::Pos; position.final = true;
    xshader::VertexGlslLimits limits;
    limits.declared_inputs = uint16_t(1u << 3);
    auto shader = VertexProgramSnapshot::create(xshader::Program{{color,position}},limits,reason);
    REQUIRE_MESSAGE(bool(shader),reason);
    REQUIRE(shader->lowered().inputs == std::vector<uint8_t>{3});

    float constants[192][4]{};
    DrawCall draw; draw.program.vertex = VertexMode::Nv2a; draw.prim = Prim::PointList;
    draw.vertex_data = VertexDrawData::create(shader,constants,640,480,1,reason);
    REQUIRE_MESSAGE(bool(draw.vertex_data),reason);
    draw.layout.stride = 16; draw.layout.count = 1;
    draw.layout.attributes[0] = {AttribSlot(0),AttribType::Float4,0};
    context.hit = false; context.defer = true;
    CHECK(programs.vertex(draw,reason) == nullptr);
    CHECK(reason == "NV2A pair queued for next startup");
    REQUIRE(context.queued.size() == 1);
    const auto& plan = context.queued.front();
    // glsl_vertex.cpp's undeclared-input rule must survive the point entry:
    // introducing v0 would shift the physical position binding for v3.
    CHECK(plan.attributes == std::vector<std::string>{"nv_input_3"});
    CHECK(plan.vertex.find("nv_input_0") == std::string::npos);
    CHECK(plan.vertex.find("vec4 nv_a = vec4(0.0).xyzw;") != std::string::npos);
    CHECK(plan.strict_vertex);
    CHECK(gles2::shader_plan_identity(plan) == context.identities.back());
    CHECK(programs.vertex(draw,reason) == nullptr);
    CHECK(context.queued.size() == 1);
    CHECK(shader_calls == 0);
}

TEST_CASE("Programs vertex pairs: snapshot identity is owned and equal sources still share handles") {
    gl::Functions gl{};
    gl.DeleteProgram = &delete_program; gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action; gl.Uniform1i = &set_sampler;
    CacheContext context;
    std::weak_ptr<const VertexProgramSnapshot> retained;
    {
        gles2::Programs programs(gl,&context);
        std::string reason; REQUIRE(programs.create(reason));
        xshader::Instruction move;
        move.mac = xshader::MacOp::Mov; move.a.type = xshader::RegType::Input;
        move.output = xshader::Output::Pos; move.output_mask = 15; move.final = true;
        auto shader = VertexProgramSnapshot::create(xshader::Program{{move}}, {}, reason);
        auto equal = VertexProgramSnapshot::create(xshader::Program{{move}}, {}, reason);
        REQUIRE(bool(shader)); REQUIRE(bool(equal)); REQUIRE(bool(shader != equal));
        retained = shader;
        float constants[192][4]{};
        DrawCall draw; draw.program.vertex = VertexMode::Nv2a;
        draw.vertex_data = VertexDrawData::create(shader,constants,640,480,1,reason);
        const auto* first = programs.vertex(draw,reason); REQUIRE(first);
        draw.vertex_data.reset(); shader.reset();
        // A stored pointer must own its snapshot so allocator address reuse
        // cannot turn a different program into a cache hit (M16-D3).
        CHECK_FALSE(retained.expired());
        draw.vertex_data = VertexDrawData::create(equal,constants,640,480,1,reason);
        CHECK(programs.vertex(draw,reason) == first);
        CHECK(context.identities.size() == 4);
        draw.layout.stride = 16; draw.layout.count = 1;
        draw.layout.attributes[0] = {AttribSlot::Position,AttribType::Float4,0};
        const auto* changed = programs.vertex(draw,reason); REQUIRE(changed);
        CHECK(changed != first);
        CHECK(context.identities.size() == 5);
        draw.layout = {};
        CHECK(programs.vertex(draw,reason) == first);
    }
    CHECK(retained.expired());
}

TEST_CASE("Programs point entries: require ninth driver location and retain bounded point handles") {
    gl::Functions gl{};
    gl.DeleteProgram = &delete_program; gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action; gl.Uniform1i = &set_sampler; gl.GetIntegerv = &get_attribute_limit;
    gl.Finish = &finish_commands; finished = 0;
    CacheContext context;
    {
        gles2::Programs programs(gl,&context);
        std::string reason; REQUIRE(programs.create(reason));
        attribute_limit = 8;
        CHECK(programs.points(false,reason) == nullptr);
        CHECK(reason == "point vertex entry requires nine attribute locations");
        CHECK(context.identities.size() == 3);
        attribute_limit = 16;
        const auto* point = programs.points(false,reason);
        REQUIRE(point);
        CHECK(programs.points(false,reason) == point);
        CHECK(context.identities.size() == 4);
        CHECK(context.identities.back().find("8 in_point_size") != std::string::npos);
        CHECK(context.identities.back().find("gl_PointSize = max(1.0, in_point_size)") != std::string::npos);
    }
    CHECK(finished == 1);
}

TEST_CASE("Programs point entries: missing required uniforms reject the cached handle") {
    gl::Functions gl{};
    gl.DeleteProgram = &delete_program; gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action; gl.Uniform1i = &set_sampler; gl.GetIntegerv = &get_attribute_limit;
    CacheContext context;
    gles2::Programs programs(gl,&context);
    std::string reason; REQUIRE(programs.create(reason));
    attribute_limit = 16;
    gl.GetUniformLocation = &missing_point_uniform;
    const auto deleted = deleted_programs;
    CHECK(programs.points(false,reason) == nullptr);
    CHECK(reason == "uniform world_view_proj of the point vertex pair is not found (location -1)");
    CHECK(deleted_programs == deleted + 1);
    gl.GetUniformLocation = &uniform_location;
    REQUIRE(programs.points(false,reason));
    CHECK(reason.empty());
}

TEST_CASE("Programs variants: constants reuse programs and structural changes have exact identities") {
    shader_calls = deleted_programs = created_programs = 0;
    gl::Functions gl{};
    gl.DeleteProgram = &delete_program;
    gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action;
    gl.Uniform1i = &set_sampler;
    CacheContext context;
    {
        gles2::Programs programs(gl, &context);
        std::string reason;
        REQUIRE(programs.create(reason));
        DrawCall draw;
        draw.program.combiners = true;
        const auto first = programs.combiner(draw, reason).id;
        REQUIRE(reason.empty());
        CHECK(first != programs.combiners().id);
        draw.combiner.c0[0][0] = 0.75f;
        draw.pixel_uniforms.alpha_ref = 0.5f;
        CHECK(programs.combiner(draw, reason).id == first);
        CHECK(context.identities.size() == 4);
        draw.combiner.flags ^= kCombinerSpecular;
        CHECK(programs.combiner(draw, reason).id != first);
        REQUIRE(context.identities.size() == 5);
        CHECK(context.identities[3] != context.identities[4]);
    }
    CHECK(deleted_programs == 5);
}

TEST_CASE("Programs variants: bounded admission preserves submitted programs and falls back on saturation") {
    shader_calls = deleted_programs = created_programs = 0;
    finished = 0;
    gl::Functions gl{};
    gl.DeleteProgram = &delete_program;
    gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action;
    gl.Uniform1i = &set_sampler;
    gl.Finish = &finish_commands;
    CacheContext context;
    {
        gles2::Programs programs(gl, &context);
        std::string reason;
        REQUIRE(programs.create(reason));
        DrawCall draw;
        draw.program.combiners = true;
        const auto first = programs.combiner(draw, reason).id;
        for (unsigned i = 1; i < gles2::kMaxCombinerVariants; ++i) {
            draw.combiner.flags = i;
            CHECK(programs.combiner(draw, reason).id != programs.combiners().id);
            CHECK(reason.empty());
        }
        draw.combiner.flags = 0;
        CHECK(programs.combiner(draw, reason).id == first);
        draw.combiner.flags = 128;
        CHECK(programs.combiner(draw, reason).id == programs.combiners().id);
        CHECK_FALSE(reason.empty());
        CHECK(context.identities.size() == 3 + gles2::kMaxCombinerVariants);
        CHECK(deleted_programs == 0); // Nothing submitted can be evicted mid-frame.
        CHECK(finished == 0); // Admission adds no synchronous wait to a draw.
    }
    CHECK(finished == 1);
    CHECK(deleted_programs == 3 + gles2::kMaxCombinerVariants);
}

TEST_CASE("Programs variants: rejected compilation is remembered and unsupported structure never links") {
    shader_calls = deleted_programs = created_programs = 0;
    gl::Functions gl{};
    gl.CreateShader = &fail_shader;
    gl.ShaderSource = &shader_source;
    gl.CompileShader = &object_action;
    gl.GetShaderiv = &shader_status;
    gl.DeleteShader = &object_action;
    gl.DeleteProgram = &delete_program;
    gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action;
    gl.Uniform1i = &set_sampler;
    CacheContext context;
    gles2::Programs programs(gl, &context);
    std::string reason;
    REQUIRE(programs.create(reason));
    context.hit = false;
    DrawCall draw;
    draw.program.combiners = true;
    CHECK(programs.combiner(draw, reason).id == programs.combiners().id);
    CHECK_FALSE(reason.empty());
    CHECK(shader_calls == 1);
    CHECK(context.pair_begins == 1);
    CHECK(context.pair_ends == 1);
    CHECK(programs.combiner(draw, reason).id == programs.combiners().id);
    CHECK(shader_calls == 1);
    draw.combiner.texture_modes[0] = 31;
    CHECK(programs.combiner(draw, reason).id == programs.combiners().id);
    CHECK(reason.find("texture mode") != std::string::npos);
    CHECK(shader_calls == 1);
}

TEST_CASE("Programs variants: handle allocation failure falls back without using zero handles") {
    shader_calls = deleted_programs = created_programs = 0;
    gl::Functions gl{};
    gl.DeleteProgram = &delete_program;
    gl.DeleteShader = &object_action;
    gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action;
    gl.Uniform1i = &set_sampler;
    CacheContext context;
    gles2::Programs programs(gl, &context);
    std::string reason;
    REQUIRE(programs.create(reason));
    context.hit = false;
    // Deliberately leave ShaderSource/CompileShader null: a zero allocation
    // must return before any entry point tries to use the invalid handle.
    gl.CreateShader = &no_shader;
    DrawCall draw;
    CHECK(programs.combiner(draw, reason).id == programs.combiners().id);
    CHECK(reason.find("allocate") != std::string::npos);
    CHECK(shader_calls == 1);
    gl.CreateShader = &fail_shader;
    gl.ShaderSource = &shader_source;
    gl.CompileShader = &object_action;
    gl.GetShaderiv = &successful_status;
    gl.CreateProgram = &no_program;
    draw.combiner.flags = kCombinerSpecular;
    CHECK(programs.combiner(draw, reason).id == programs.combiners().id);
    CHECK(reason.find("allocate") != std::string::npos);
    CHECK(created_programs == 1);
    CHECK(deleted_programs == 0);
    CHECK(context.pair_begins == 2);
    CHECK(context.pair_ends == 2);
}

TEST_CASE("Programs variants: failed links release the new object and restore compilation mode") {
    shader_calls = deleted_programs = created_programs = 0;
    gl::Functions gl{};
    gl.CreateShader = &fail_shader;
    gl.ShaderSource = &shader_source;
    gl.CompileShader = &object_action;
    gl.GetShaderiv = &successful_status;
    gl.DeleteShader = &object_action;
    gl.CreateProgram = &new_program;
    gl.AttachShader = &attach;
    gl.BindAttribLocation = &attribute;
    gl.LinkProgram = &object_action;
    gl.GetProgramiv = &shader_status;
    gl.DeleteProgram = &delete_program;
    gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action;
    gl.Uniform1i = &set_sampler;
    CacheContext context;
    {
        gles2::Programs programs(gl, &context);
        std::string reason;
        REQUIRE(programs.create(reason));
        context.hit = false;
        DrawCall draw;
        CHECK(programs.combiner(draw, reason).id == programs.combiners().id);
        CHECK(reason.find("link") != std::string::npos);
        CHECK(created_programs == 1);
        CHECK(deleted_programs == 1);
        CHECK(context.pair_begins == 1);
        CHECK(context.pair_ends == 1);
        CHECK(programs.combiner(draw, reason).id == programs.combiners().id);
        CHECK(created_programs == 1);
        CHECK(context.saved.empty());
    }
    CHECK(deleted_programs == 4);
}

TEST_CASE("Programs variants: allocation errors are isolated and previous GL errors stay fatal") {
    shader_calls = deleted_programs = created_programs = 0;
    mock_error = 0;
    gl::Functions gl{};
    gl.CreateShader = &oom_shader;
    gl.GetError = &get_error;
    gl.DeleteProgram = &delete_program;
    gl.GetUniformLocation = &uniform_location;
    gl.UseProgram = &object_action;
    gl.Uniform1i = &set_sampler;
    CacheContext context;
    gles2::Programs programs(gl, &context);
    std::string reason;
    REQUIRE(programs.create(reason));
    context.hit = false;
    DrawCall draw;
    CHECK(programs.combiner(draw, reason).id == programs.combiners().id);
    CHECK_FALSE(reason.empty());
    CHECK(get_error() == 0); // The handled GL_OUT_OF_MEMORY must not poison the frame check.
    mock_error = 0x0501; // GL_INVALID_VALUE from earlier frame work is a different failure.
    draw.combiner.flags = kCombinerSpecular;
    CHECK(programs.combiner(draw, reason).id == programs.combiners().id);
    CHECK(shader_calls == 1); // Do not allocate after observing a prior failure.
    CHECK(programs.admission_error() == 0x0501);
}
