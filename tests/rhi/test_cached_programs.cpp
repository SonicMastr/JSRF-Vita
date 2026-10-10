#include <doctest/doctest.h>
#include "gles2/gl_context.h"
#include "gles2/programs.h"

namespace {
using namespace rhi;
unsigned shader_calls = 0, deleted_programs = 0;
unsigned created_programs = 0;
gl::GLuint RHI_GL_APIENTRY fail_shader(gl::GLenum) { ++shader_calls; return 1; }
void RHI_GL_APIENTRY shader_source(gl::GLuint, gl::GLsizei, const gl::GLchar* const*, const gl::GLint*) {}
void RHI_GL_APIENTRY object_action(gl::GLuint) {}
void RHI_GL_APIENTRY shader_status(gl::GLuint, gl::GLenum, gl::GLint* status) { *status = 0; }
void RHI_GL_APIENTRY delete_program(gl::GLuint) { ++deleted_programs; }
gl::GLint RHI_GL_APIENTRY uniform_location(gl::GLuint, const gl::GLchar*) { return 7; }
void RHI_GL_APIENTRY set_sampler(gl::GLint, gl::GLint) {}
void RHI_GL_APIENTRY successful_status(gl::GLuint, gl::GLenum, gl::GLint* status) { *status = 1; }
gl::GLuint RHI_GL_APIENTRY new_program() { return ++created_programs; }
void RHI_GL_APIENTRY attach(gl::GLuint, gl::GLuint) {}
void RHI_GL_APIENTRY attribute(gl::GLuint, gl::GLuint, const gl::GLchar*) {}
struct CacheContext : gles2::GlContext {
    std::vector<std::string> identities;
    std::vector<std::string> saved;
    bool hit = true;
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
};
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
    }
    CHECK(deleted_programs == 3);
}
