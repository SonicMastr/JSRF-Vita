#pragma once
// rhi values as SDL GPU values (spec M3b §4.2). Pure functions, so tests check them without a GPU.
#include <SDL3/SDL_gpu.h>

#include "rhi/rhi.h"

namespace rhi::detail {

SDL_GPUCompareOp sdl_compare_op(CompareFunc func);
SDL_GPUBlendFactor sdl_blend_factor(BlendFactor factor);
// The factor for the alpha channel. Direct3D 12 refuses a pipeline whose alpha blend factor is a colour factor
// (D3D12_RENDER_TARGET_BLEND_DESC: "Blend options that end in _COLOR are not allowed" for SrcBlendAlpha and
// DestBlendAlpha), and for the alpha channel a colour factor means that colour's alpha anyway: SrcColor becomes
// SrcAlpha, DstColor becomes DstAlpha, and the same for their complements. The game blends with DESTCOLOR (facts §8).
SDL_GPUBlendFactor sdl_alpha_blend_factor(BlendFactor factor);
SDL_GPUBlendOp sdl_blend_op(BlendOp op);
SDL_GPUStencilOp sdl_stencil_op(StencilOp op);
SDL_GPUCullMode sdl_cull_mode(CullMode mode);
SDL_GPUFrontFace sdl_front_face(FrontFace face);
SDL_GPUPrimitiveType sdl_primitive(Prim prim);
SDL_GPUVertexElementFormat sdl_vertex_format(AttribType type);
SDL_GPUTextureFormat sdl_texture_format(TextureFormat format);
SDL_GPUFilter sdl_filter(Filter filter);
SDL_GPUSamplerMipmapMode sdl_mipmap_mode(Filter filter);
SDL_GPUSamplerAddressMode sdl_address_mode(AddressMode mode);
// PipelineState::color_write_mask (bit 0 R, 1 G, 2 B, 3 A) as SDL's component flags.
SDL_GPUColorComponentFlags sdl_color_write_mask(uint8_t mask);

}  // namespace rhi::detail
