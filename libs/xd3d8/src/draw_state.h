#pragma once
// The rhi state of the next draw (spec M3b §4.3 "Snapshot at each draw"). The functions themselves are the back's, over a
// ShadowView (xd3d8_back/draw_state.h); here are their forms over the live device (its shadows and host inputs, warnings
// to the kernel log), which the front decides draws with and the tests drive, and the draw-state cache over them.
#include <rhi/rhi.h>
#include <xd3d8_back/draw_state.h>
#include <xd3d8_back/shadow_view.h>
#include <xshader/combiner.h>

#include "device.h"

namespace xd3d8::detail {

// A view of the live D3D_g_DeferredTextureState and D3D_g_RenderState[0..145].
ShadowView live_shadows();
// The pixel key's host inputs of the device now (draw_snapshot.h snapshot_host_inputs).
uint32_t device_host_inputs(const Device& d);

rhi::PipelineState pipeline_state(const Device& d, bool* unmapped = nullptr);
bool pixel_key(const Device& d, rhi::ProgramKey& key);
xshader::combiner::Config combiner_config(const Device& d);
rhi::CombinerUniforms combiner_uniforms(const Device& d);
rhi::PixelUniforms pixel_uniforms(const Device& d);
rhi::Sampler sampler(const Device& d, int stage);

// ---- The cached snapshot (draw_snapshot.h; M16 plan, survey item 8) ----
// One draw's view of d.draw_cache: begin_draw_snapshot compares the guarded shadow bytes and the host inputs with the
// previous draw's and forgets the cached values when anything differs; each cached_* function then returns the value
// its uncached namesake above would compute now, computing it on first use. Call begin_draw_snapshot once per draw,
// before any cached_* call, and change no shadow or host input in between.
DrawStateCache& begin_draw_snapshot(Device& d);
// pipeline_state(d, &unmapped).
const rhi::PipelineState& cached_pipeline_state(const Device& d, DrawStateCache& cache, bool& unmapped);
// The pixel half of a new call (call.program is still a default ProgramKey): pixel_key, pixel_uniforms and, for the
// combiners, combiner_uniforms.
void cached_pixel_half(const Device& d, DrawStateCache& cache, rhi::DrawCall& call);
// sampler(d, stage).
const rhi::Sampler& cached_sampler(const Device& d, DrawStateCache& cache, int stage);

// The rhi viewport of a fixed-function draw (xd3d8_back/draw_state.h) for the viewport the device stored.
rhi::Viewport viewport(const Device& d);
// The bound render target's size in pixels: the back buffer's, or an off-screen target's (spec M8-D3). Clip space is
// computed against it.
void target_size(const Device& d, float& width, float& height);

}  // namespace xd3d8::detail
