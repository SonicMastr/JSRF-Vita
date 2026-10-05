// The SDL GPU backend's pure parts (spec M3b §4.2, §4.7): value mappings, a pipeline's vertex input, the pipeline
// cache key, the sampler description, the probe schedule and the arena runs a frame uploads to its vertex and index
// buffer. None of these needs a GPU.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include "sdlgpu/frame_probe.h"
#include "sdlgpu/frame_upload.h"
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
    CHECK(input.buffers[1].pitch == 128);   // eight float4 defaults, one per AttribSlot (spec M5-D5)
    CHECK(input.buffers[1].input_rate == SDL_GPU_VERTEXINPUTRATE_INSTANCE);
    // Location = AttribSlot: 0 Position, 1 Normal, 2 Diffuse, 3 Specular, 4 Tex0, 5 Tex1, 6 Tex2, 7 Tex3.
    CHECK(input.attributes[0].buffer_slot == 0);
    CHECK(input.attributes[0].format == SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3);
    CHECK(input.attributes[0].offset == 0);
    CHECK(input.attributes[2].buffer_slot == 0);
    CHECK(input.attributes[2].format == SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM);
    CHECK(input.attributes[2].offset == 12);
    for (uint32_t location : {1u, 3u, 4u, 5u, 6u, 7u}) {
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

TEST_CASE("canonical_pipeline_state resets what a disabled blend, stencil, depth test or cull cannot use") {
    rhi::PipelineState s;
    s.blend_enable = false;
    s.src = rhi::BlendFactor::SrcAlpha;
    s.dst = rhi::BlendFactor::OneMinusSrcAlpha;
    s.blend_op = rhi::BlendOp::Max;
    s.stencil.enable = false;
    s.stencil.func = rhi::CompareFunc::LessEqual;
    s.stencil.ref = 1;
    s.stencil.read_mask = 0x0F;
    s.stencil.write_mask = 0xF0;
    s.stencil.fail = rhi::StencilOp::Zero;
    s.stencil.depth_fail = rhi::StencilOp::Invert;
    s.stencil.pass = rhi::StencilOp::IncrementClamp;
    s.depth_enable = false;
    s.depth_func = rhi::CompareFunc::GreaterEqual;
    s.depth_write = true;
    s.cull = rhi::CullMode::None;
    s.front_face = rhi::FrontFace::CounterClockwise;
    s.color_write_mask = 0x7;   // always used: kept

    const rhi::PipelineState c = canonical_pipeline_state(s);
    rhi::PipelineState expected;   // the defaults are the canonical don't-care values
    expected.depth_write = false;  // no depth test, so no depth writes either (PipelineCache::create)
    expected.color_write_mask = 0x7;
    CHECK(c == expected);
}

TEST_CASE("canonical_pipeline_state keeps every field an enabled stage uses") {
    rhi::PipelineState s;
    s.blend_enable = true;
    s.src = rhi::BlendFactor::Zero;
    s.dst = rhi::BlendFactor::One;
    s.blend_op = rhi::BlendOp::Subtract;
    s.stencil.enable = true;
    s.stencil.func = rhi::CompareFunc::LessEqual;
    s.stencil.read_mask = 0x0F;
    s.stencil.write_mask = 0xF0;
    s.stencil.fail = rhi::StencilOp::Zero;
    s.stencil.depth_fail = rhi::StencilOp::Invert;
    s.stencil.pass = rhi::StencilOp::IncrementClamp;
    s.depth_enable = true;
    s.depth_func = rhi::CompareFunc::GreaterEqual;
    s.depth_write = false;
    s.cull = rhi::CullMode::Back;
    s.front_face = rhi::FrontFace::CounterClockwise;
    CHECK(canonical_pipeline_state(s) == s);
}

TEST_CASE("draws whose states differ only in don't-care fields share a pipeline key") {
    rhi::DrawCall a;
    a.pipeline.blend_enable = false;
    a.pipeline.src = rhi::BlendFactor::SrcAlpha;   // left over from an earlier blended draw
    rhi::DrawCall b;
    b.pipeline.blend_enable = false;
    CHECK(pipeline_key(a) == pipeline_key(b));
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

TEST_CASE("only the arena ranges draws read as vertices or indices go to the vertex and index buffer") {
    rhi::FrameList f;
    f.begin_frame(1);
    const std::vector<uint8_t> level(8192, 0xAB);
    const std::vector<uint8_t> vertices(96, 1);
    const std::vector<uint8_t> indices(12, 2);
    // Texture bytes before, between and after the draws' data, as xd3d8 appends them when a draw binds a texture.
    f.update_texture(1, 0, f.append(level.data(), level.size()));            // [0, 8192)
    rhi::DrawCall a;
    a.vertices = f.append(vertices.data(), vertices.size());                 // [8192, 8288)
    a.indices = f.append(indices.data(), indices.size());                    // [8288, 8300)
    f.update_texture(2, 0, f.append(level.data(), level.size()));            // [8300, 16492)
    rhi::DrawCall b;
    b.vertices = f.append(vertices.data(), vertices.size());                 // [16492, 16588)
    rhi::DrawCall c = b;                                                     // a second draw of the same vertices
    f.update_texture(3, 0, f.append(level.data(), level.size()));
    f.begin_pass(rhi::Target::Backbuffer, {});
    f.draw(b);   // out of arena order on purpose
    f.draw(a);
    f.draw(c);

    const std::vector<rhi::ArenaRange> runs = vertex_index_runs(f);
    REQUIRE(runs.size() == 2);
    CHECK(runs[0].offset == 8192);
    CHECK(runs[0].size == 108);   // a's vertices and indices touch: one run
    CHECK(runs[1].offset == 16492);
    CHECK(runs[1].size == 96);
}

TEST_CASE("vertex_index_runs joins ranges separated only by alignment padding, and is empty without draws") {
    rhi::FrameList f;
    f.begin_frame(1);
    const uint8_t three[3] = {1, 2, 3};
    rhi::DrawCall a;
    a.vertices = f.append(three, 3);   // [0, 3); the next append starts at 4
    rhi::DrawCall b;
    b.vertices = f.append(three, 3);   // [4, 7)
    CHECK(vertex_index_runs(f).empty());
    f.begin_pass(rhi::Target::Backbuffer, {});
    f.draw(a);
    f.draw(b);
    const std::vector<rhi::ArenaRange> runs = vertex_index_runs(f);
    REQUIRE(runs.size() == 1);
    CHECK(runs[0].offset == 0);
    CHECK(runs[0].size == 7);
}
