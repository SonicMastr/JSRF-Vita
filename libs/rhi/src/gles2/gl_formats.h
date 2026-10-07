#pragma once
// rhi values as OpenGL ES 2.0 values (spec M13 §3, M15). Pure functions, so tests check them without a GPU.
#include <cstdint>

#include "gles2/gl_api.h"
#include "rhi/rhi.h"

namespace rhi::gles2 {

gl::GLenum gl_compare(CompareFunc func);
// GL's blend factors mean for the alpha channel what D3D's do (a colour factor there reads that colour's alpha), so,
// unlike Direct3D 12 (sdlgpu/gpu_formats.h), no alpha variant is needed.
gl::GLenum gl_blend_factor(BlendFactor factor);
// Min and Max are EXT_blend_minmax's values. Desktop drivers list the extension; vitaGL implements the two equations
// without listing it (gl_driver.h).
gl::GLenum gl_blend_op(BlendOp op);
gl::GLenum gl_stencil_op(StencilOp op);
gl::GLenum gl_primitive(Prim prim);
// The winding that is front-facing. The backend renders with y negated (shaders/fixed.vert.glsl), which mirrors every
// triangle, so D3D's clockwise is GL's counter-clockwise.
gl::GLenum gl_front_face(FrontFace face);
// The face glCullFace removes; only called when the mode is not None.
gl::GLenum gl_cull_face(CullMode mode);

struct AttributeFormat {
    gl::GLint components;
    gl::GLenum type;
    bool normalized;
};
AttributeFormat gl_attribute(AttribType type);

// The minification filter. GLES2 has no GL_TEXTURE_MAX_LEVEL, so a texture whose levels do not reach 1x1 is incomplete
// under a mipmap filter (it would sample black): it samples level 0 only, as a sampler without mipmaps does.
gl::GLenum gl_min_filter(const Sampler& sampler, bool whole_mip_chain);
gl::GLenum gl_mag_filter(const Sampler& sampler);
gl::GLenum gl_wrap(AddressMode mode);
// Whether the texture has every level down to 1x1.
bool whole_mip_chain(const TextureDesc& desc);
// The S3TC format of a compressed texture (EXT_texture_compression_s3tc: BC1 is DXT1 with its 1-bit alpha, BC2 is
// DXT3), or 0 for RGBA8, which is uploaded as GL_RGBA bytes.
gl::GLenum gl_compressed_format(TextureFormat format);

// Where the 640x480 back buffer goes on a width x height display: the largest 4:3 rectangle, centred. Pixels from the
// bottom-left corner, as glViewport takes them.
struct PresentRect {
    int x, y, width, height;
};
PresentRect present_rect(int width, int height);

}  // namespace rhi::gles2
