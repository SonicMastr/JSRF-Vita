#include "gles2/gl_api.h"

#include <cstring>

namespace rhi::gl {
namespace {

// Looks one entry point up and stores it in `slot`, whose type is the member's function pointer type. A data pointer is
// converted to a function pointer through memcpy: the platform lookups return void* (SDL_GL_GetProcAddress returns a
// function pointer type, vglGetProcAddress a void*), and both have the size of a pointer on every target.
template <typename Fn>
bool load(Fn& slot, const char* name, ProcLookup lookup, void* user, std::string& err) {
    static_assert(sizeof(Fn) == sizeof(void*), "a GL entry point is one pointer");
    void* address = lookup(user, name);
    if (!address) {
        if (err.empty()) err = std::string("the OpenGL ES 2.0 context has no ") + name;
        return false;
    }
    std::memcpy(&slot, &address, sizeof slot);
    return true;
}

}  // namespace

bool load_functions(Functions& gl, ProcLookup lookup, void* user, std::string& err) {
    err.clear();
    bool ok = true;
    // Each line loads Functions::X from "glX". `ok` collects every result, so `err` names the first missing one.
#define RHI_GL_LOAD(name) ok = load(gl.name, "gl" #name, lookup, user, err) && ok
    RHI_GL_LOAD(GetError);
    RHI_GL_LOAD(Finish);
    RHI_GL_LOAD(GetString);
    RHI_GL_LOAD(Enable);
    RHI_GL_LOAD(Disable);
    RHI_GL_LOAD(Viewport);
    RHI_GL_LOAD(DepthRangef);
    RHI_GL_LOAD(ClearColor);
    RHI_GL_LOAD(ClearDepthf);
    RHI_GL_LOAD(ClearStencil);
    RHI_GL_LOAD(Clear);
    RHI_GL_LOAD(ColorMask);
    RHI_GL_LOAD(DepthMask);
    RHI_GL_LOAD(DepthFunc);
    RHI_GL_LOAD(StencilMask);
    RHI_GL_LOAD(StencilFunc);
    RHI_GL_LOAD(StencilOp);
    RHI_GL_LOAD(BlendFunc);
    RHI_GL_LOAD(BlendEquation);
    RHI_GL_LOAD(CullFace);
    RHI_GL_LOAD(FrontFace);
    RHI_GL_LOAD(GetIntegerv);
    RHI_GL_LOAD(GenTextures);
    RHI_GL_LOAD(DeleteTextures);
    RHI_GL_LOAD(BindTexture);
    RHI_GL_LOAD(ActiveTexture);
    RHI_GL_LOAD(TexParameteri);
    RHI_GL_LOAD(TexImage2D);
    RHI_GL_LOAD(CompressedTexImage2D);
    RHI_GL_LOAD(GenBuffers);
    RHI_GL_LOAD(DeleteBuffers);
    RHI_GL_LOAD(BindBuffer);
    RHI_GL_LOAD(BufferData);
    RHI_GL_LOAD(BufferSubData);
    RHI_GL_LOAD(GenFramebuffers);
    RHI_GL_LOAD(DeleteFramebuffers);
    RHI_GL_LOAD(BindFramebuffer);
    RHI_GL_LOAD(FramebufferTexture2D);
    RHI_GL_LOAD(FramebufferRenderbuffer);
    RHI_GL_LOAD(CheckFramebufferStatus);
    RHI_GL_LOAD(GenRenderbuffers);
    RHI_GL_LOAD(DeleteRenderbuffers);
    RHI_GL_LOAD(BindRenderbuffer);
    RHI_GL_LOAD(RenderbufferStorage);
    RHI_GL_LOAD(CreateShader);
    RHI_GL_LOAD(ShaderSource);
    RHI_GL_LOAD(CompileShader);
    RHI_GL_LOAD(GetShaderiv);
    RHI_GL_LOAD(GetShaderInfoLog);
    RHI_GL_LOAD(DeleteShader);
    RHI_GL_LOAD(CreateProgram);
    RHI_GL_LOAD(AttachShader);
    RHI_GL_LOAD(BindAttribLocation);
    RHI_GL_LOAD(LinkProgram);
    RHI_GL_LOAD(GetProgramiv);
    RHI_GL_LOAD(GetProgramInfoLog);
    RHI_GL_LOAD(DeleteProgram);
    RHI_GL_LOAD(UseProgram);
    RHI_GL_LOAD(GetUniformLocation);
    RHI_GL_LOAD(Uniform1i);
    RHI_GL_LOAD(Uniform4fv);
    RHI_GL_LOAD(UniformMatrix4fv);
    RHI_GL_LOAD(EnableVertexAttribArray);
    RHI_GL_LOAD(DisableVertexAttribArray);
    RHI_GL_LOAD(VertexAttribPointer);
    RHI_GL_LOAD(VertexAttrib4fv);
    RHI_GL_LOAD(DrawArrays);
    RHI_GL_LOAD(DrawElements);
    RHI_GL_LOAD(ReadPixels);
#undef RHI_GL_LOAD
    return ok;
}

bool has_extension(const char* extensions, const char* name) {
    if (!extensions || !name || !*name) return false;
    const size_t length = std::strlen(name);
    for (const char* at = std::strstr(extensions, name); at; at = std::strstr(at + 1, name)) {
        const bool starts_word = at == extensions || at[-1] == ' ';
        const bool ends_word = at[length] == ' ' || at[length] == '\0';
        if (starts_word && ends_word) return true;
    }
    return false;
}

}  // namespace rhi::gl
