// The front's forms of the back's draw-state functions, over the live device (spec M18-D4.1), and the draw-state cache
// over them (draw_snapshot.h).
#include "draw_state.h"

#include "fixed_function.h"
#include "kernel_log.h"
#include "render_states.h"
#include "surfaces.h"
#include "vertex_path.h"

namespace xd3d8::detail {

ShadowView live_shadows() {
    return ShadowView(shadows().bytes(kSnapshotBegin, DWORD(kSnapshotBytes)));
}

uint32_t device_host_inputs(const Device& d) {
    const bool has_texture[4] = {d.state.textures[0] != nullptr, d.state.textures[1] != nullptr,
                                 d.state.textures[2] != nullptr, d.state.textures[3] != nullptr};
    return snapshot_host_inputs(d.state.pixel_shader != 0, has_texture);
}

rhi::PipelineState pipeline_state(const Device&, bool* unmapped) {
    return pipeline_state(live_shadows(), kernel_log(), unmapped);
}

bool pixel_key(const Device& d, rhi::ProgramKey& key) {
    return pixel_key(live_shadows(), device_host_inputs(d), kernel_log(), key);
}

xshader::combiner::Config combiner_config(const Device&) {
    return combiner_config(live_shadows(), kernel_log());
}

rhi::CombinerUniforms combiner_uniforms(const Device&) {
    return combiner_uniforms(live_shadows(), kernel_log());
}

rhi::PixelUniforms pixel_uniforms(const Device&) {
    return pixel_uniforms(live_shadows());
}

rhi::Sampler sampler(const Device&, int stage) {
    return sampler(live_shadows(), stage, kernel_log());
}

void fixed_function_program(const Device& d, DWORD fvf, rhi::ProgramKey& key, rhi::VertexUniforms& uniforms) {
    fixed_function_program(live_shadows(), d.back_recorder.state(), fvf, key, uniforms, kernel_log());
}

bool fvf_info(DWORD fvf, FvfInfo& info) {
    return fvf_info(fvf, info, kernel_log());
}

bool fvf_layout(DWORD fvf, rhi::VertexLayout& layout) {
    return fvf_layout(fvf, layout, kernel_log());
}

float depth_scale(const Device& d) {
    return depth_scale_for(d.depth_target ? format_code(d.depth_target->Format) : 0);
}

DrawStateCache& begin_draw_snapshot(Device& d) {
    d.draw_cache.same_inputs(shadows().bytes(kSnapshotBegin, DWORD(kSnapshotBytes)), device_host_inputs(d));
    return d.draw_cache;
}

const rhi::PipelineState& cached_pipeline_state(const Device& d, DrawStateCache& cache, bool& unmapped) {
    if (!cache.has_pipeline) {
        cache.pipeline = pipeline_state(d, &cache.pipeline_unmapped);
        cache.has_pipeline = true;
    }
    unmapped = cache.pipeline_unmapped;
    return cache.pipeline;
}

void cached_pixel_half(const Device& d, DrawStateCache& cache, rhi::DrawCall& call) {
    if (!cache.has_pixel) {
        cache.pixel_key = rhi::ProgramKey{};
        pixel_key(d, cache.pixel_key);
        cache.pixel_uniforms = pixel_uniforms(d);
        if (cache.pixel_key.combiners) cache.combiner = combiner_uniforms(d);   // spec M5-D1
        cache.has_pixel = true;
    }
    call.program = cache.pixel_key;
    call.pixel_uniforms = cache.pixel_uniforms;
    if (cache.pixel_key.combiners) call.combiner = cache.combiner;
}

const rhi::Sampler& cached_sampler(const Device& d, DrawStateCache& cache, int stage) {
    const uint8_t bit = uint8_t(1u << stage);
    if ((cache.has_sampler & bit) == 0) {
        cache.samplers[stage] = sampler(d, stage);
        cache.has_sampler |= bit;
    }
    return cache.samplers[stage];
}

rhi::Viewport viewport(const Device& d) {
    return viewport(d.state.viewport);
}

void target_size(const Device& d, float& width, float& height) {
    DWORD w = d.params.BackBufferWidth, h = d.params.BackBufferHeight;
    if (d.render_target) surface_extent(*d.render_target, w, h);
    width = float(w);
    height = float(h);
}

}  // namespace xd3d8::detail
