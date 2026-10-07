// rhi values as OpenGL ES 2.0 values (spec M13 §3, M15; libs/rhi/src/gles2/gl_formats.h). Pure functions: no GPU.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include "gles2/gl_api.h"
#include "gles2/gl_formats.h"

using namespace rhi::gles2;
namespace gl = rhi::gl;

TEST_CASE("rhi states map to the GL ES 2.0 enums the game's states need") {
    CHECK(gl_compare(rhi::CompareFunc::LessEqual) == gl::LEQUAL);
    CHECK(gl_compare(rhi::CompareFunc::Never) == gl::NEVER);
    CHECK(gl_compare(rhi::CompareFunc::Always) == gl::ALWAYS);
    CHECK(gl_blend_factor(rhi::BlendFactor::DstColor) == gl::DST_COLOR);
    CHECK(gl_blend_factor(rhi::BlendFactor::OneMinusSrcAlpha) == gl::ONE_MINUS_SRC_ALPHA);
    CHECK(gl_blend_factor(rhi::BlendFactor::SrcAlphaSaturate) == gl::SRC_ALPHA_SATURATE);
    CHECK(gl_blend_op(rhi::BlendOp::ReverseSubtract) == gl::FUNC_REVERSE_SUBTRACT);
    CHECK(gl_blend_op(rhi::BlendOp::Max) == gl::MAX_EXT);   // EXT_blend_minmax: vitaGL and desktop drivers have it
    CHECK(gl_stencil_op(rhi::StencilOp::DecrementClamp) == gl::DECR);
    CHECK(gl_stencil_op(rhi::StencilOp::IncrementWrap) == gl::INCR_WRAP);
    CHECK(gl_primitive(rhi::Prim::TriangleStrip) == gl::TRIANGLE_STRIP);
    CHECK(gl_primitive(rhi::Prim::PointList) == gl::POINTS);
}

TEST_CASE("the winding rule turns round, because the backend renders with y negated") {
    // A triangle clockwise on a D3D screen (y down) is counter-clockwise in GL's window coordinates (y up) once the
    // vertex program negates y (shaders/fixed.vert.glsl, to_gl_clip_space).
    CHECK(gl_front_face(rhi::FrontFace::Clockwise) == gl::CCW);
    CHECK(gl_front_face(rhi::FrontFace::CounterClockwise) == gl::CW);
    CHECK(gl_cull_face(rhi::CullMode::Back) == gl::BACK);
    CHECK(gl_cull_face(rhi::CullMode::Front) == gl::FRONT);
}

TEST_CASE("vertex attributes become GL attribute formats, D3DCOLOR as normalised bytes") {
    const AttributeFormat color = gl_attribute(rhi::AttribType::UByte4Norm);
    CHECK(color.components == 4);
    CHECK(color.type == gl::UNSIGNED_BYTE);
    CHECK(color.normalized);
    const AttributeFormat uv = gl_attribute(rhi::AttribType::Float2);
    CHECK(uv.components == 2);
    CHECK(uv.type == gl::FLOAT);
    CHECK_FALSE(uv.normalized);
    CHECK(gl_attribute(rhi::AttribType::Float1).components == 1);
}

TEST_CASE("samplers map to texture parameters, with mipmaps only on a whole mip chain") {
    rhi::Sampler s;
    s.min = rhi::Filter::Linear;
    s.mip = rhi::Filter::Point;
    s.mag = rhi::Filter::Point;
    s.u = rhi::AddressMode::Mirror;
    s.v = rhi::AddressMode::Clamp;
    CHECK(gl_min_filter(s, true) == gl::LINEAR_MIPMAP_NEAREST);
    CHECK(gl_min_filter(s, false) == gl::LINEAR);   // GLES2 cannot limit the levels: a partial chain samples level 0
    CHECK(gl_mag_filter(s) == gl::NEAREST);
    CHECK(gl_wrap(s.u) == gl::MIRRORED_REPEAT);
    CHECK(gl_wrap(s.v) == gl::CLAMP_TO_EDGE);
    CHECK(gl_wrap(rhi::AddressMode::Wrap) == gl::REPEAT);
    s.mipmaps = false;   // D3DTEXF_NONE mip filter
    CHECK(gl_min_filter(s, true) == gl::LINEAR);
    s.mipmaps = true;
    s.min = rhi::Filter::Point;
    s.mip = rhi::Filter::Linear;
    CHECK(gl_min_filter(s, true) == gl::NEAREST_MIPMAP_LINEAR);
}

TEST_CASE("a mip chain is whole when it reaches 1x1") {
    CHECK(whole_mip_chain(rhi::TextureDesc{rhi::TextureFormat::RGBA8, 256, 64, 9}));
    CHECK_FALSE(whole_mip_chain(rhi::TextureDesc{rhi::TextureFormat::RGBA8, 256, 64, 8}));
    CHECK(whole_mip_chain(rhi::TextureDesc{rhi::TextureFormat::BC1, 1, 1, 1}));
    CHECK_FALSE(whole_mip_chain(rhi::TextureDesc{rhi::TextureFormat::BC1, 2, 2, 1}));
}

TEST_CASE("compressed formats map to the S3TC formats, RGBA8 to uncompressed bytes") {
    CHECK(gl_compressed_format(rhi::TextureFormat::BC1) == gl::COMPRESSED_RGBA_S3TC_DXT1_EXT);
    CHECK(gl_compressed_format(rhi::TextureFormat::BC2) == gl::COMPRESSED_RGBA_S3TC_DXT3_EXT);
    CHECK(gl_compressed_format(rhi::TextureFormat::RGBA8) == 0);
}

TEST_CASE("the back buffer is shown in the largest centred 4:3 rectangle of the display") {
    const PresentRect vita = present_rect(960, 544);   // the Vita: pillarboxed
    CHECK(vita.x == 117);
    CHECK(vita.y == 0);
    CHECK(vita.width == 725);
    CHECK(vita.height == 544);
    const PresentRect tall = present_rect(640, 960);   // letterboxed
    CHECK(tall.x == 0);
    CHECK(tall.y == 240);
    CHECK(tall.width == 640);
    CHECK(tall.height == 480);
    const PresentRect exact = present_rect(1280, 960);
    CHECK(exact.x == 0);
    CHECK(exact.width == 1280);
    CHECK(exact.height == 960);
}

TEST_CASE("has_extension matches whole names only") {
    const char* list = "GL_OES_depth24 GL_EXT_texture_compression_s3tc GL_OES_packed_depth_stencil";
    CHECK(gl::has_extension(list, "GL_EXT_texture_compression_s3tc"));
    CHECK(gl::has_extension(list, "GL_OES_packed_depth_stencil"));
    CHECK_FALSE(gl::has_extension(list, "GL_OES_depth"));
    CHECK_FALSE(gl::has_extension(list, "GL_EXT_texture_compression"));
    CHECK_FALSE(gl::has_extension(nullptr, "GL_OES_depth24"));
}
