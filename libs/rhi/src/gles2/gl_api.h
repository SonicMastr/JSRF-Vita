#pragma once
// The part of OpenGL ES 2.0 the GLES2 backend uses, as a table of entry points loaded at run time (spec M13 §3, M15).
//
// No system GL header is included: desktop GL headers and vitaGL.h each declare the same names their own way, and an
// ES 2.0 context's functions must be fetched from the context anyway (SDL_GL_GetProcAddress on a desktop,
// vglGetProcAddress on the Vita; gl_context.h). The constants are the values of the Khronos OpenGL ES 2.0 headers
// (GLES2/gl2.h, and GLES2/gl2ext.h for the extension values marked below).
#include <cstddef>
#include <cstdint>
#include <string>

// GL entry points use the system's calling convention: __stdcall on 32-bit Windows (Khronos' APIENTRY, KHR_APIENTRY in
// khrplatform.h), the default elsewhere. A pointer declared with the wrong one corrupts the stack on x86.
#if defined(_WIN32) && !defined(_WIN64)
#define RHI_GL_APIENTRY __stdcall
#else
#define RHI_GL_APIENTRY
#endif

namespace rhi::gl {

using GLenum = uint32_t;
using GLuint = uint32_t;
using GLint = int32_t;
using GLsizei = int32_t;
using GLfloat = float;
using GLboolean = uint8_t;
using GLbitfield = uint32_t;
using GLchar = char;
using GLubyte = uint8_t;
using GLsizeiptr = ptrdiff_t;
using GLintptr = ptrdiff_t;

// GLES2/gl2.h.
constexpr GLenum OUT_OF_MEMORY = 0x0505;
constexpr GLenum MAX_VERTEX_ATTRIBS = 0x8869;
constexpr GLbitfield DEPTH_BUFFER_BIT = 0x00000100;
constexpr GLbitfield STENCIL_BUFFER_BIT = 0x00000400;
constexpr GLbitfield COLOR_BUFFER_BIT = 0x00004000;
constexpr GLenum POINTS = 0x0000;
constexpr GLenum LINES = 0x0001;
constexpr GLenum LINE_STRIP = 0x0003;
constexpr GLenum TRIANGLES = 0x0004;
constexpr GLenum TRIANGLE_STRIP = 0x0005;
constexpr GLenum ZERO = 0;
constexpr GLenum ONE = 1;
constexpr GLenum SRC_COLOR = 0x0300;
constexpr GLenum ONE_MINUS_SRC_COLOR = 0x0301;
constexpr GLenum SRC_ALPHA = 0x0302;
constexpr GLenum ONE_MINUS_SRC_ALPHA = 0x0303;
constexpr GLenum DST_ALPHA = 0x0304;
constexpr GLenum ONE_MINUS_DST_ALPHA = 0x0305;
constexpr GLenum DST_COLOR = 0x0306;
constexpr GLenum ONE_MINUS_DST_COLOR = 0x0307;
constexpr GLenum SRC_ALPHA_SATURATE = 0x0308;
constexpr GLenum FUNC_ADD = 0x8006;
constexpr GLenum FUNC_SUBTRACT = 0x800A;
constexpr GLenum FUNC_REVERSE_SUBTRACT = 0x800B;
constexpr GLenum MIN_EXT = 0x8007;   // GLES2/gl2ext.h, EXT_blend_minmax
constexpr GLenum MAX_EXT = 0x8008;
constexpr GLenum ARRAY_BUFFER = 0x8892;
constexpr GLenum ELEMENT_ARRAY_BUFFER = 0x8893;
constexpr GLenum STREAM_DRAW = 0x88E0;
constexpr GLenum STATIC_DRAW = 0x88E4;
constexpr GLenum FRONT = 0x0404;
constexpr GLenum BACK = 0x0405;
constexpr GLenum CULL_FACE = 0x0B44;
constexpr GLenum DEPTH_TEST = 0x0B71;
constexpr GLenum STENCIL_TEST = 0x0B90;
constexpr GLenum BLEND = 0x0BE2;
constexpr GLenum DITHER = 0x0BD0;
constexpr GLenum SCISSOR_TEST = 0x0C11;
constexpr GLenum CW = 0x0900;
constexpr GLenum CCW = 0x0901;
constexpr GLenum NEVER = 0x0200;
constexpr GLenum LESS = 0x0201;
constexpr GLenum EQUAL = 0x0202;
constexpr GLenum LEQUAL = 0x0203;
constexpr GLenum GREATER = 0x0204;
constexpr GLenum NOTEQUAL = 0x0205;
constexpr GLenum GEQUAL = 0x0206;
constexpr GLenum ALWAYS = 0x0207;
constexpr GLenum KEEP = 0x1E00;
constexpr GLenum REPLACE = 0x1E01;
constexpr GLenum INCR = 0x1E02;
constexpr GLenum DECR = 0x1E03;
constexpr GLenum INVERT = 0x150A;
constexpr GLenum INCR_WRAP = 0x8507;
constexpr GLenum DECR_WRAP = 0x8508;
constexpr GLenum VENDOR = 0x1F00;
constexpr GLenum RENDERER = 0x1F01;
constexpr GLenum VERSION = 0x1F02;
constexpr GLenum EXTENSIONS = 0x1F03;
constexpr GLenum TEXTURE_2D = 0x0DE1;
constexpr GLenum TEXTURE_MAG_FILTER = 0x2800;
constexpr GLenum TEXTURE_MIN_FILTER = 0x2801;
constexpr GLenum TEXTURE_WRAP_S = 0x2802;
constexpr GLenum TEXTURE_WRAP_T = 0x2803;
constexpr GLenum NEAREST = 0x2600;
constexpr GLenum LINEAR = 0x2601;
constexpr GLenum NEAREST_MIPMAP_NEAREST = 0x2700;
constexpr GLenum LINEAR_MIPMAP_NEAREST = 0x2701;
constexpr GLenum NEAREST_MIPMAP_LINEAR = 0x2702;
constexpr GLenum LINEAR_MIPMAP_LINEAR = 0x2703;
constexpr GLenum REPEAT = 0x2901;
constexpr GLenum CLAMP_TO_EDGE = 0x812F;
constexpr GLenum MIRRORED_REPEAT = 0x8370;
constexpr GLenum TEXTURE0 = 0x84C0;
constexpr GLenum UNSIGNED_BYTE = 0x1401;
constexpr GLenum UNSIGNED_SHORT = 0x1403;
constexpr GLenum FLOAT = 0x1406;
constexpr GLenum RGBA = 0x1908;
constexpr GLenum MAX_FRAGMENT_UNIFORM_VECTORS = 0x8DFD;
constexpr GLenum FRAGMENT_SHADER = 0x8B30;
constexpr GLenum VERTEX_SHADER = 0x8B31;
constexpr GLenum COMPILE_STATUS = 0x8B81;
constexpr GLenum LINK_STATUS = 0x8B82;
constexpr GLenum INFO_LOG_LENGTH = 0x8B84;
constexpr GLenum FRAMEBUFFER = 0x8D40;
constexpr GLenum RENDERBUFFER = 0x8D41;
constexpr GLenum COLOR_ATTACHMENT0 = 0x8CE0;
constexpr GLenum DEPTH_ATTACHMENT = 0x8D00;
constexpr GLenum STENCIL_ATTACHMENT = 0x8D20;
constexpr GLenum FRAMEBUFFER_COMPLETE = 0x8CD5;
constexpr GLenum DEPTH24_STENCIL8_OES = 0x88F0;              // GLES2/gl2ext.h, OES_packed_depth_stencil
constexpr GLenum COMPRESSED_RGBA_S3TC_DXT1_EXT = 0x83F1;     // GLES2/gl2ext.h, EXT_texture_compression_s3tc
constexpr GLenum COMPRESSED_RGBA_S3TC_DXT3_EXT = 0x83F2;

// The entry points, loaded once per context (load_functions). Each member has the name of the GL function without its
// "gl" prefix.
struct Functions {
    GLenum(RHI_GL_APIENTRY* GetError)();
    const GLubyte*(RHI_GL_APIENTRY* GetString)(GLenum name);
    void(RHI_GL_APIENTRY* Enable)(GLenum cap);
    void(RHI_GL_APIENTRY* Disable)(GLenum cap);
    void(RHI_GL_APIENTRY* Viewport)(GLint x, GLint y, GLsizei width, GLsizei height);
    void(RHI_GL_APIENTRY* DepthRangef)(GLfloat near_value, GLfloat far_value);
    void(RHI_GL_APIENTRY* ClearColor)(GLfloat r, GLfloat g, GLfloat b, GLfloat a);
    void(RHI_GL_APIENTRY* ClearDepthf)(GLfloat depth);
    void(RHI_GL_APIENTRY* ClearStencil)(GLint s);
    void(RHI_GL_APIENTRY* Clear)(GLbitfield mask);
    void(RHI_GL_APIENTRY* ColorMask)(GLboolean r, GLboolean g, GLboolean b, GLboolean a);
    void(RHI_GL_APIENTRY* DepthMask)(GLboolean flag);
    void(RHI_GL_APIENTRY* DepthFunc)(GLenum func);
    void(RHI_GL_APIENTRY* StencilMask)(GLuint mask);
    void(RHI_GL_APIENTRY* StencilFunc)(GLenum func, GLint ref, GLuint mask);
    void(RHI_GL_APIENTRY* StencilOp)(GLenum fail, GLenum zfail, GLenum zpass);
    void(RHI_GL_APIENTRY* BlendFunc)(GLenum sfactor, GLenum dfactor);
    void(RHI_GL_APIENTRY* BlendEquation)(GLenum mode);
    void(RHI_GL_APIENTRY* CullFace)(GLenum mode);
    void(RHI_GL_APIENTRY* FrontFace)(GLenum mode);
    void(RHI_GL_APIENTRY* GetIntegerv)(GLenum name, GLint* data);
    void(RHI_GL_APIENTRY* GenTextures)(GLsizei n, GLuint* textures);
    void(RHI_GL_APIENTRY* DeleteTextures)(GLsizei n, const GLuint* textures);
    void(RHI_GL_APIENTRY* BindTexture)(GLenum target, GLuint texture);
    void(RHI_GL_APIENTRY* ActiveTexture)(GLenum texture);
    void(RHI_GL_APIENTRY* TexParameteri)(GLenum target, GLenum pname, GLint param);
    void(RHI_GL_APIENTRY* TexImage2D)(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height,
                                      GLint border, GLenum format, GLenum type, const void* pixels);
    void(RHI_GL_APIENTRY* CompressedTexImage2D)(GLenum target, GLint level, GLenum internalformat, GLsizei width,
                                                GLsizei height, GLint border, GLsizei image_size, const void* data);
    void(RHI_GL_APIENTRY* GenBuffers)(GLsizei n, GLuint* buffers);
    void(RHI_GL_APIENTRY* DeleteBuffers)(GLsizei n, const GLuint* buffers);
    void(RHI_GL_APIENTRY* BindBuffer)(GLenum target, GLuint buffer);
    void(RHI_GL_APIENTRY* BufferData)(GLenum target, GLsizeiptr size, const void* data, GLenum usage);
    void(RHI_GL_APIENTRY* BufferSubData)(GLenum target, GLintptr offset, GLsizeiptr size, const void* data);
    void(RHI_GL_APIENTRY* GenFramebuffers)(GLsizei n, GLuint* framebuffers);
    void(RHI_GL_APIENTRY* DeleteFramebuffers)(GLsizei n, const GLuint* framebuffers);
    void(RHI_GL_APIENTRY* BindFramebuffer)(GLenum target, GLuint framebuffer);
    void(RHI_GL_APIENTRY* FramebufferTexture2D)(GLenum target, GLenum attachment, GLenum textarget, GLuint texture,
                                                GLint level);
    void(RHI_GL_APIENTRY* FramebufferRenderbuffer)(GLenum target, GLenum attachment, GLenum renderbuffertarget,
                                                   GLuint renderbuffer);
    GLenum(RHI_GL_APIENTRY* CheckFramebufferStatus)(GLenum target);
    void(RHI_GL_APIENTRY* GenRenderbuffers)(GLsizei n, GLuint* renderbuffers);
    void(RHI_GL_APIENTRY* DeleteRenderbuffers)(GLsizei n, const GLuint* renderbuffers);
    void(RHI_GL_APIENTRY* BindRenderbuffer)(GLenum target, GLuint renderbuffer);
    void(RHI_GL_APIENTRY* RenderbufferStorage)(GLenum target, GLenum internalformat, GLsizei width, GLsizei height);
    GLuint(RHI_GL_APIENTRY* CreateShader)(GLenum type);
    void(RHI_GL_APIENTRY* ShaderSource)(GLuint shader, GLsizei count, const GLchar* const* strings,
                                        const GLint* lengths);
    void(RHI_GL_APIENTRY* CompileShader)(GLuint shader);
    void(RHI_GL_APIENTRY* GetShaderiv)(GLuint shader, GLenum pname, GLint* params);
    void(RHI_GL_APIENTRY* GetShaderInfoLog)(GLuint shader, GLsizei size, GLsizei* length, GLchar* log);
    void(RHI_GL_APIENTRY* DeleteShader)(GLuint shader);
    GLuint(RHI_GL_APIENTRY* CreateProgram)();
    void(RHI_GL_APIENTRY* AttachShader)(GLuint program, GLuint shader);
    void(RHI_GL_APIENTRY* BindAttribLocation)(GLuint program, GLuint index, const GLchar* name);
    void(RHI_GL_APIENTRY* LinkProgram)(GLuint program);
    void(RHI_GL_APIENTRY* GetProgramiv)(GLuint program, GLenum pname, GLint* params);
    void(RHI_GL_APIENTRY* GetProgramInfoLog)(GLuint program, GLsizei size, GLsizei* length, GLchar* log);
    void(RHI_GL_APIENTRY* DeleteProgram)(GLuint program);
    void(RHI_GL_APIENTRY* UseProgram)(GLuint program);
    GLint(RHI_GL_APIENTRY* GetUniformLocation)(GLuint program, const GLchar* name);
    void(RHI_GL_APIENTRY* Uniform1i)(GLint location, GLint value);
    void(RHI_GL_APIENTRY* Uniform4fv)(GLint location, GLsizei count, const GLfloat* value);
    void(RHI_GL_APIENTRY* UniformMatrix4fv)(GLint location, GLsizei count, GLboolean transpose, const GLfloat* value);
    void(RHI_GL_APIENTRY* EnableVertexAttribArray)(GLuint index);
    void(RHI_GL_APIENTRY* DisableVertexAttribArray)(GLuint index);
    void(RHI_GL_APIENTRY* VertexAttribPointer)(GLuint index, GLint size, GLenum type, GLboolean normalized,
                                               GLsizei stride, const void* pointer);
    void(RHI_GL_APIENTRY* VertexAttrib4fv)(GLuint index, const GLfloat* values);
    void(RHI_GL_APIENTRY* DrawArrays)(GLenum mode, GLint first, GLsizei count);
    void(RHI_GL_APIENTRY* DrawElements)(GLenum mode, GLsizei count, GLenum type, const void* indices);
    void(RHI_GL_APIENTRY* ReadPixels)(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type,
                                      void* pixels);
    void(RHI_GL_APIENTRY* Finish)();
};

// Looks up a GL entry point by its full name ("glClear"); nullptr when the context has none.
using ProcLookup = void* (*)(void* user, const char* name);

// Fills `gl` through `lookup`. False, with the first missing name in `err`, when an entry point is missing.
bool load_functions(Functions& gl, ProcLookup lookup, void* user, std::string& err);

// Whether the space-separated GL_EXTENSIONS string `extensions` lists `name` as a whole word.
bool has_extension(const char* extensions, const char* name);

}  // namespace rhi::gl
