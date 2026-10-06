#include "sdlgpu/pipeline_cache.h"

#include "sdlgpu/gpu_formats.h"

namespace rhi::detail {

bool operator==(const PipelineKey& a, const PipelineKey& b) {
    return a.state == b.state && a.layout == b.layout && a.prim == b.prim;
}

PipelineState canonical_pipeline_state(const PipelineState& state) {
    const PipelineState defaults;
    PipelineState c = state;
    if (!c.blend_enable) {
        c.src = defaults.src;
        c.dst = defaults.dst;
        c.blend_op = defaults.blend_op;
    }
    if (!c.stencil.enable) c.stencil = defaults.stencil;
    c.stencil.ref = 0;
    if (!c.depth_enable) {
        c.depth_func = defaults.depth_func;
        c.depth_write = false;
    }
    if (c.cull == CullMode::None) c.front_face = defaults.front_face;
    return c;
}

PipelineKey pipeline_key(const DrawCall& draw) {
    return PipelineKey{canonical_pipeline_state(draw.pipeline), draw.layout, draw.prim};
}

VertexInput vertex_input(const VertexLayout& layout) {
    VertexInput input{};
    input.buffers[0].slot = kVertexBufferSlot;
    input.buffers[0].pitch = layout.stride;
    input.buffers[0].input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    // Per-instance with one instance per draw: every vertex reads the defaults buffer's single element.
    input.buffers[1].slot = kDefaultsBufferSlot;
    input.buffers[1].pitch = kDefaultsStride;
    input.buffers[1].input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE;
    for (uint32_t location = 0; location < 8; ++location) {
        SDL_GPUVertexAttribute& a = input.attributes[location];
        a.location = location;
        a.buffer_slot = kDefaultsBufferSlot;
        a.format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
        a.offset = location * 16;
        for (uint8_t i = 0; i < layout.count && i < 8; ++i) {
            const VertexAttribute& from = layout.attributes[i];
            if (uint32_t(from.slot) != location) continue;
            a.buffer_slot = kVertexBufferSlot;
            a.format = sdl_vertex_format(from.type);
            a.offset = from.offset;
        }
    }
    return input;
}

PipelineCache::PipelineCache(SDL_GPUDevice* device, SDL_GPUShader* vertex_shader, SDL_GPUShader* pixel_shader,
                             SDL_GPUTextureFormat color_format, SDL_GPUTextureFormat depth_format)
    : device_(device), vertex_shader_(vertex_shader), pixel_shader_(pixel_shader), color_format_(color_format),
      depth_format_(depth_format) {}

PipelineCache::~PipelineCache() {
    for (const auto& entry : pipelines_) SDL_ReleaseGPUGraphicsPipeline(device_, entry.second);
}

SDL_GPUGraphicsPipeline* PipelineCache::get(const DrawCall& draw, std::string& err) {
    const PipelineKey key = pipeline_key(draw);
    for (const auto& entry : pipelines_) {
        if (entry.first == key) return entry.second;
    }
    SDL_GPUGraphicsPipeline* pipeline = create(key, err);
    if (pipeline) pipelines_.emplace_back(key, pipeline);
    return pipeline;
}

SDL_GPUGraphicsPipeline* PipelineCache::create(const PipelineKey& key, std::string& err) {
    const PipelineState& s = key.state;
    const VertexInput input = vertex_input(key.layout);

    SDL_GPUColorTargetDescription color{};
    color.format = color_format_;
    color.blend_state.enable_blend = s.blend_enable;
    color.blend_state.src_color_blendfactor = sdl_blend_factor(s.src);
    color.blend_state.dst_color_blendfactor = sdl_blend_factor(s.dst);
    color.blend_state.color_blend_op = sdl_blend_op(s.blend_op);
    color.blend_state.src_alpha_blendfactor = sdl_alpha_blend_factor(s.src);
    color.blend_state.dst_alpha_blendfactor = sdl_alpha_blend_factor(s.dst);
    color.blend_state.alpha_blend_op = sdl_blend_op(s.blend_op);
    color.blend_state.enable_color_write_mask = true;
    color.blend_state.color_write_mask = sdl_color_write_mask(s.color_write_mask);

    // D3D8 has one-sided stencil: both faces use the same ops.
    SDL_GPUStencilOpState stencil{};
    stencil.fail_op = sdl_stencil_op(s.stencil.fail);
    stencil.pass_op = sdl_stencil_op(s.stencil.pass);
    stencil.depth_fail_op = sdl_stencil_op(s.stencil.depth_fail);
    stencil.compare_op = sdl_compare_op(s.stencil.func);

    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vertex_shader_;
    info.fragment_shader = pixel_shader_;
    info.vertex_input_state.vertex_buffer_descriptions = input.buffers;
    info.vertex_input_state.num_vertex_buffers = 2;
    info.vertex_input_state.vertex_attributes = input.attributes;
    info.vertex_input_state.num_vertex_attributes = 8;   // one per AttribSlot (spec M5-D5)
    info.primitive_type = sdl_primitive(key.prim);
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = sdl_cull_mode(s.cull);
    info.rasterizer_state.front_face = sdl_front_face(s.front_face);
    info.rasterizer_state.enable_depth_clip = true;
    info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    info.depth_stencil_state.enable_depth_test = s.depth_enable;
    info.depth_stencil_state.enable_depth_write = s.depth_enable && s.depth_write;
    info.depth_stencil_state.compare_op = sdl_compare_op(s.depth_func);
    info.depth_stencil_state.enable_stencil_test = s.stencil.enable;
    info.depth_stencil_state.front_stencil_state = stencil;
    info.depth_stencil_state.back_stencil_state = stencil;
    info.depth_stencil_state.compare_mask = s.stencil.read_mask;
    info.depth_stencil_state.write_mask = s.stencil.write_mask;
    info.target_info.color_target_descriptions = &color;
    info.target_info.num_color_targets = 1;
    info.target_info.depth_stencil_format = depth_format_;
    info.target_info.has_depth_stencil_target = true;

    SDL_GPUGraphicsPipeline* pipeline = SDL_CreateGPUGraphicsPipeline(device_, &info);
    if (!pipeline) err = std::string("SDL_CreateGPUGraphicsPipeline: ") + SDL_GetError();
    return pipeline;
}

}  // namespace rhi::detail
