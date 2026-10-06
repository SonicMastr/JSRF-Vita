#include "sdlgpu/gpu_formats.h"

namespace rhi::detail {

SDL_GPUCompareOp sdl_compare_op(CompareFunc func) {
    switch (func) {
        case CompareFunc::Never: return SDL_GPU_COMPAREOP_NEVER;
        case CompareFunc::Less: return SDL_GPU_COMPAREOP_LESS;
        case CompareFunc::Equal: return SDL_GPU_COMPAREOP_EQUAL;
        case CompareFunc::LessEqual: return SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        case CompareFunc::Greater: return SDL_GPU_COMPAREOP_GREATER;
        case CompareFunc::NotEqual: return SDL_GPU_COMPAREOP_NOT_EQUAL;
        case CompareFunc::GreaterEqual: return SDL_GPU_COMPAREOP_GREATER_OR_EQUAL;
        case CompareFunc::Always: return SDL_GPU_COMPAREOP_ALWAYS;
    }
    return SDL_GPU_COMPAREOP_INVALID;
}

SDL_GPUBlendFactor sdl_blend_factor(BlendFactor factor) {
    switch (factor) {
        case BlendFactor::Zero: return SDL_GPU_BLENDFACTOR_ZERO;
        case BlendFactor::One: return SDL_GPU_BLENDFACTOR_ONE;
        case BlendFactor::SrcColor: return SDL_GPU_BLENDFACTOR_SRC_COLOR;
        case BlendFactor::OneMinusSrcColor: return SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR;
        case BlendFactor::SrcAlpha: return SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        case BlendFactor::OneMinusSrcAlpha: return SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        case BlendFactor::DstAlpha: return SDL_GPU_BLENDFACTOR_DST_ALPHA;
        case BlendFactor::OneMinusDstAlpha: return SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA;
        case BlendFactor::DstColor: return SDL_GPU_BLENDFACTOR_DST_COLOR;
        case BlendFactor::OneMinusDstColor: return SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR;
        case BlendFactor::SrcAlphaSaturate: return SDL_GPU_BLENDFACTOR_SRC_ALPHA_SATURATE;
    }
    return SDL_GPU_BLENDFACTOR_INVALID;
}

SDL_GPUBlendFactor sdl_alpha_blend_factor(BlendFactor factor) {
    switch (factor) {
        case BlendFactor::SrcColor: return SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        case BlendFactor::OneMinusSrcColor: return SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        case BlendFactor::DstColor: return SDL_GPU_BLENDFACTOR_DST_ALPHA;
        case BlendFactor::OneMinusDstColor: return SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA;
        default: return sdl_blend_factor(factor);
    }
}

SDL_GPUBlendOp sdl_blend_op(BlendOp op) {
    switch (op) {
        case BlendOp::Add: return SDL_GPU_BLENDOP_ADD;
        case BlendOp::Subtract: return SDL_GPU_BLENDOP_SUBTRACT;
        case BlendOp::ReverseSubtract: return SDL_GPU_BLENDOP_REVERSE_SUBTRACT;
        case BlendOp::Min: return SDL_GPU_BLENDOP_MIN;
        case BlendOp::Max: return SDL_GPU_BLENDOP_MAX;
    }
    return SDL_GPU_BLENDOP_INVALID;
}

SDL_GPUStencilOp sdl_stencil_op(StencilOp op) {
    switch (op) {
        case StencilOp::Keep: return SDL_GPU_STENCILOP_KEEP;
        case StencilOp::Zero: return SDL_GPU_STENCILOP_ZERO;
        case StencilOp::Replace: return SDL_GPU_STENCILOP_REPLACE;
        case StencilOp::IncrementClamp: return SDL_GPU_STENCILOP_INCREMENT_AND_CLAMP;
        case StencilOp::DecrementClamp: return SDL_GPU_STENCILOP_DECREMENT_AND_CLAMP;
        case StencilOp::Invert: return SDL_GPU_STENCILOP_INVERT;
        case StencilOp::IncrementWrap: return SDL_GPU_STENCILOP_INCREMENT_AND_WRAP;
        case StencilOp::DecrementWrap: return SDL_GPU_STENCILOP_DECREMENT_AND_WRAP;
    }
    return SDL_GPU_STENCILOP_INVALID;
}

SDL_GPUCullMode sdl_cull_mode(CullMode mode) {
    switch (mode) {
        case CullMode::None: return SDL_GPU_CULLMODE_NONE;
        case CullMode::Front: return SDL_GPU_CULLMODE_FRONT;
        case CullMode::Back: return SDL_GPU_CULLMODE_BACK;
    }
    return SDL_GPU_CULLMODE_NONE;
}

SDL_GPUFrontFace sdl_front_face(FrontFace face) {
    return face == FrontFace::Clockwise ? SDL_GPU_FRONTFACE_CLOCKWISE : SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
}

SDL_GPUPrimitiveType sdl_primitive(Prim prim) {
    switch (prim) {
        case Prim::TriangleList: return SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        case Prim::TriangleStrip: return SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP;
        case Prim::LineList: return SDL_GPU_PRIMITIVETYPE_LINELIST;
        case Prim::LineStrip: return SDL_GPU_PRIMITIVETYPE_LINESTRIP;
        case Prim::PointList: return SDL_GPU_PRIMITIVETYPE_POINTLIST;
    }
    return SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
}

SDL_GPUVertexElementFormat sdl_vertex_format(AttribType type) {
    switch (type) {
        case AttribType::Float1: return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT;
        case AttribType::Float2: return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
        case AttribType::Float3: return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
        case AttribType::Float4: return SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
        case AttribType::UByte4Norm: return SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
    }
    return SDL_GPU_VERTEXELEMENTFORMAT_INVALID;
}

SDL_GPUTextureFormat sdl_texture_format(TextureFormat format) {
    switch (format) {
        case TextureFormat::RGBA8: return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        case TextureFormat::BC1: return SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM;
        case TextureFormat::BC2: return SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM;
        case TextureFormat::D24S8: return SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT;   // the store picks the device's
    }
    return SDL_GPU_TEXTUREFORMAT_INVALID;
}

SDL_GPUFilter sdl_filter(Filter filter) {
    return filter == Filter::Point ? SDL_GPU_FILTER_NEAREST : SDL_GPU_FILTER_LINEAR;
}

SDL_GPUSamplerMipmapMode sdl_mipmap_mode(Filter filter) {
    return filter == Filter::Point ? SDL_GPU_SAMPLERMIPMAPMODE_NEAREST : SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
}

SDL_GPUSamplerAddressMode sdl_address_mode(AddressMode mode) {
    switch (mode) {
        case AddressMode::Wrap: return SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
        case AddressMode::Mirror: return SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT;
        case AddressMode::Clamp: return SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    }
    return SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
}

SDL_GPUColorComponentFlags sdl_color_write_mask(uint8_t mask) {
    SDL_GPUColorComponentFlags flags = 0;
    if (mask & 1) flags |= SDL_GPU_COLORCOMPONENT_R;
    if (mask & 2) flags |= SDL_GPU_COLORCOMPONENT_G;
    if (mask & 4) flags |= SDL_GPU_COLORCOMPONENT_B;
    if (mask & 8) flags |= SDL_GPU_COLORCOMPONENT_A;
    return flags;
}

}  // namespace rhi::detail
