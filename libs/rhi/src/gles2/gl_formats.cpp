#include "gles2/gl_formats.h"

#include <algorithm>

namespace rhi::gles2 {

gl::GLenum gl_compare(CompareFunc func) {
    switch (func) {
        case CompareFunc::Never: return gl::NEVER;
        case CompareFunc::Less: return gl::LESS;
        case CompareFunc::Equal: return gl::EQUAL;
        case CompareFunc::LessEqual: return gl::LEQUAL;
        case CompareFunc::Greater: return gl::GREATER;
        case CompareFunc::NotEqual: return gl::NOTEQUAL;
        case CompareFunc::GreaterEqual: return gl::GEQUAL;
        case CompareFunc::Always: return gl::ALWAYS;
    }
    return gl::ALWAYS;
}

gl::GLenum gl_blend_factor(BlendFactor factor) {
    switch (factor) {
        case BlendFactor::Zero: return gl::ZERO;
        case BlendFactor::One: return gl::ONE;
        case BlendFactor::SrcColor: return gl::SRC_COLOR;
        case BlendFactor::OneMinusSrcColor: return gl::ONE_MINUS_SRC_COLOR;
        case BlendFactor::SrcAlpha: return gl::SRC_ALPHA;
        case BlendFactor::OneMinusSrcAlpha: return gl::ONE_MINUS_SRC_ALPHA;
        case BlendFactor::DstAlpha: return gl::DST_ALPHA;
        case BlendFactor::OneMinusDstAlpha: return gl::ONE_MINUS_DST_ALPHA;
        case BlendFactor::DstColor: return gl::DST_COLOR;
        case BlendFactor::OneMinusDstColor: return gl::ONE_MINUS_DST_COLOR;
        case BlendFactor::SrcAlphaSaturate: return gl::SRC_ALPHA_SATURATE;
    }
    return gl::ONE;
}

gl::GLenum gl_blend_op(BlendOp op) {
    switch (op) {
        case BlendOp::Add: return gl::FUNC_ADD;
        case BlendOp::Subtract: return gl::FUNC_SUBTRACT;
        case BlendOp::ReverseSubtract: return gl::FUNC_REVERSE_SUBTRACT;
        case BlendOp::Min: return gl::MIN_EXT;
        case BlendOp::Max: return gl::MAX_EXT;
    }
    return gl::FUNC_ADD;
}

gl::GLenum gl_stencil_op(StencilOp op) {
    switch (op) {
        case StencilOp::Keep: return gl::KEEP;
        case StencilOp::Zero: return gl::ZERO;
        case StencilOp::Replace: return gl::REPLACE;
        case StencilOp::IncrementClamp: return gl::INCR;
        case StencilOp::DecrementClamp: return gl::DECR;
        case StencilOp::Invert: return gl::INVERT;
        case StencilOp::IncrementWrap: return gl::INCR_WRAP;
        case StencilOp::DecrementWrap: return gl::DECR_WRAP;
    }
    return gl::KEEP;
}

gl::GLenum gl_primitive(Prim prim) {
    switch (prim) {
        case Prim::TriangleList: return gl::TRIANGLES;
        case Prim::TriangleStrip: return gl::TRIANGLE_STRIP;
        case Prim::LineList: return gl::LINES;
        case Prim::LineStrip: return gl::LINE_STRIP;
        case Prim::PointList: return gl::POINTS;
    }
    return gl::TRIANGLES;
}

gl::GLenum gl_front_face(FrontFace face) {
    return face == FrontFace::Clockwise ? gl::CCW : gl::CW;
}

gl::GLenum gl_cull_face(CullMode mode) {
    return mode == CullMode::Front ? gl::FRONT : gl::BACK;
}

AttributeFormat gl_attribute(AttribType type) {
    switch (type) {
        case AttribType::Float1: return {1, gl::FLOAT, false};
        case AttribType::Float2: return {2, gl::FLOAT, false};
        case AttribType::Float3: return {3, gl::FLOAT, false};
        case AttribType::Float4: return {4, gl::FLOAT, false};
        case AttribType::UByte4Norm: return {4, gl::UNSIGNED_BYTE, true};
    }
    return {4, gl::FLOAT, false};
}

gl::GLenum gl_min_filter(const Sampler& sampler, bool whole_chain) {
    const bool linear = sampler.min == Filter::Linear;
    if (!sampler.mipmaps || !whole_chain) return linear ? gl::LINEAR : gl::NEAREST;
    if (sampler.mip == Filter::Linear) return linear ? gl::LINEAR_MIPMAP_LINEAR : gl::NEAREST_MIPMAP_LINEAR;
    return linear ? gl::LINEAR_MIPMAP_NEAREST : gl::NEAREST_MIPMAP_NEAREST;
}

gl::GLenum gl_mag_filter(const Sampler& sampler) {
    return sampler.mag == Filter::Linear ? gl::LINEAR : gl::NEAREST;
}

gl::GLenum gl_wrap(AddressMode mode) {
    switch (mode) {
        case AddressMode::Wrap: return gl::REPEAT;
        case AddressMode::Mirror: return gl::MIRRORED_REPEAT;
        case AddressMode::Clamp: return gl::CLAMP_TO_EDGE;
    }
    return gl::REPEAT;
}

bool whole_mip_chain(const TextureDesc& desc) {
    // Levels needed to reach 1x1: one more than the times the larger side halves before it is 1.
    uint32_t levels = 1;
    for (uint32_t side = std::max(desc.width, desc.height); side > 1; side /= 2) ++levels;
    return desc.mip_levels >= levels;
}

gl::GLenum gl_compressed_format(TextureFormat format) {
    switch (format) {
        case TextureFormat::BC1: return gl::COMPRESSED_RGBA_S3TC_DXT1_EXT;
        case TextureFormat::BC2: return gl::COMPRESSED_RGBA_S3TC_DXT3_EXT;
        case TextureFormat::RGBA8:
        case TextureFormat::D24S8: return 0;
    }
    return 0;
}

PresentRect present_rect(int width, int height) {
    // Compare width : height with 4 : 3 by cross-multiplying, so no rounding decides which side limits.
    if (width * 3 >= height * 4) {
        const int shown = height * 4 / 3;   // pillarbox: full height
        return PresentRect{(width - shown) / 2, 0, shown, height};
    }
    const int shown = width * 3 / 4;        // letterbox: full width
    return PresentRect{0, (height - shown) / 2, width, shown};
}

}  // namespace rhi::gles2
