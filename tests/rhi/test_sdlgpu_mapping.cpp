// The SDL GPU backend's pure parts (spec M3b §4.2, §4.7): value mappings, a pipeline's vertex input, the pipeline
// cache key, the sampler description and the probe schedule. None of these needs a GPU.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include "sdlgpu/frame_probe.h"
#include "sdlgpu/gpu_formats.h"
#include "sdlgpu/pipeline_cache.h"
#include "sdlgpu/sampler_cache.h"

using namespace rhi::detail;

TEST_CASE("rhi values map to the SDL GPU values the game's states need") {
    CHECK(sdl_compare_op(rhi::CompareFunc::GreaterEqual) == SDL_GPU_COMPAREOP_GREATER_OR_EQUAL);   // ZFUNC 0x206
    CHECK(sdl_stencil_op(rhi::StencilOp::IncrementClamp) == SDL_GPU_STENCILOP_INCREMENT_AND_CLAMP);   // INCRSAT
    CHECK(sdl_stencil_op(rhi::StencilOp::DecrementClamp) == SDL_GPU_STENCILOP_DECREMENT_AND_CLAMP);   // DECRSAT
    CHECK(sdl_texture_format(rhi::TextureFormat::BC1) == SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM);
    CHECK(sdl_texture_format(rhi::TextureFormat::BC2) == SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM);
    CHECK(sdl_vertex_format(rhi::AttribType::UByte4Norm) == SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM);
    CHECK(sdl_color_write_mask(0xF) ==
          (SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B | SDL_GPU_COLORCOMPONENT_A));
    CHECK(sdl_color_write_mask(0x9) == (SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_A));
}

TEST_CASE("alpha blend factors never name a colour, which Direct3D 12 refuses") {
    CHECK(sdl_blend_factor(rhi::BlendFactor::DstColor) == SDL_GPU_BLENDFACTOR_DST_COLOR);
    CHECK(sdl_alpha_blend_factor(rhi::BlendFactor::DstColor) == SDL_GPU_BLENDFACTOR_DST_ALPHA);
    CHECK(sdl_alpha_blend_factor(rhi::BlendFactor::SrcColor) == SDL_GPU_BLENDFACTOR_SRC_ALPHA);
    CHECK(sdl_alpha_blend_factor(rhi::BlendFactor::OneMinusSrcColor) == SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA);
    CHECK(sdl_alpha_blend_factor(rhi::BlendFactor::OneMinusDstColor) == SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA);
    CHECK(sdl_alpha_blend_factor(rhi::BlendFactor::OneMinusSrcAlpha) == SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA);
}

TEST_CASE("a pipeline's vertex input takes missing attributes from the defaults buffer") {
    rhi::VertexLayout layout;   // FVF 0x042: float3 position at 0, D3DCOLOR diffuse at 12
    layout.stride = 16;
    layout.count = 2;
    layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float3, 0};
    layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::UByte4Norm, 12};
    const VertexInput input = vertex_input(layout);
    CHECK(input.buffers[0].slot == 0);
    CHECK(input.buffers[0].pitch == 16);
    CHECK(input.buffers[0].input_rate == SDL_GPU_VERTEXINPUTRATE_VERTEX);
    CHECK(input.buffers[1].slot == 1);
    CHECK(input.buffers[1].pitch == 96);
    CHECK(input.buffers[1].input_rate == SDL_GPU_VERTEXINPUTRATE_INSTANCE);
    // Location = AttribSlot: 0 Position, 1 Normal, 2 Diffuse, 3 Specular, 4 Tex0, 5 Tex1.
    CHECK(input.attributes[0].buffer_slot == 0);
    CHECK(input.attributes[0].format == SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3);
    CHECK(input.attributes[0].offset == 0);
    CHECK(input.attributes[2].buffer_slot == 0);
    CHECK(input.attributes[2].format == SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM);
    CHECK(input.attributes[2].offset == 12);
    for (uint32_t location : {1u, 3u, 4u, 5u}) {
        CAPTURE(location);
        CHECK(input.attributes[location].location == location);
        CHECK(input.attributes[location].buffer_slot == 1);
        CHECK(input.attributes[location].format == SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4);
        CHECK(input.attributes[location].offset == location * 16);   // the slot's float4 in the defaults element
    }
}

TEST_CASE("the pipeline key ignores the stencil reference and the program key, but not the primitive") {
    rhi::DrawCall a;
    a.pipeline.stencil.ref = 1;
    rhi::DrawCall b = a;
    b.pipeline.stencil.ref = 0;                              // set per draw with SDL_SetGPUStencilReference
    b.program.stages[0].color_op = rhi::StageOp::Modulate;   // reaches the programs as uniforms
    CHECK(pipeline_key(a) == pipeline_key(b));
    b.prim = rhi::Prim::TriangleStrip;
    CHECK_FALSE(pipeline_key(a) == pipeline_key(b));
}

TEST_CASE("sampler_info limits a sampler without mipmaps to level 0") {
    rhi::Sampler s;
    s.min = s.mag = rhi::Filter::Linear;
    s.mipmaps = false;   // MIPFILTER NONE on stage 1 (facts §8)
    s.u = rhi::AddressMode::Clamp;
    s.lod_bias = -0.8f;
    const SDL_GPUSamplerCreateInfo info = sampler_info(s);
    CHECK(info.min_filter == SDL_GPU_FILTER_LINEAR);
    CHECK(info.address_mode_u == SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE);
    CHECK(info.address_mode_v == SDL_GPU_SAMPLERADDRESSMODE_REPEAT);
    CHECK(info.mip_lod_bias == -0.8f);
    CHECK(info.max_lod == 0.0f);
    s.mipmaps = true;
    CHECK(sampler_info(s).max_lod == 1000.0f);
}

TEST_CASE("take_due_probes fires once per listed frame, at that frame or the first one after it") {
    std::vector<uint64_t> pending = {100, 200, 201, 500};
    CHECK_FALSE(take_due_probes(pending, 99));
    CHECK(take_due_probes(pending, 100));
    CHECK_FALSE(take_due_probes(pending, 100));
    CHECK(take_due_probes(pending, 205));   // 200 and 201 never arrived: one probe covers both
    CHECK(pending == std::vector<uint64_t>{500});
    CHECK_FALSE(take_due_probes(pending, 499));
    CHECK(take_due_probes(pending, 600));
    CHECK(pending.empty());
}
