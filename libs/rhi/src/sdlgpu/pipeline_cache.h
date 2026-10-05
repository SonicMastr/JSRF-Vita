#pragma once
// One SDL_GPUGraphicsPipeline per (PipelineState, VertexLayout, primitive) (spec M3b §4.2). SDL fixes the primitive type
// in the pipeline. The fixed programs read the ProgramKey from uniforms (program_uniforms.h), so the key does not pick
// a pipeline, and the stencil reference is set per draw (SDL_SetGPUStencilReference), so it does not either.
#include <SDL3/SDL_gpu.h>

#include <string>
#include <utility>
#include <vector>

#include "rhi/rhi.h"

namespace rhi::detail {

// Every pipeline reads two vertex buffers: the draw's vertices, and a one-element buffer of defaults for the
// attributes the layout lacks (fixed_resources.h; the values are listed in shaders/fixed.vs.hlsl).
constexpr uint32_t kVertexBufferSlot = 0;
constexpr uint32_t kDefaultsBufferSlot = 1;
constexpr uint32_t kDefaultsStride = 6 * 16;   // one float4 per AttribSlot

// `state` with every field the GPU cannot use reset to its default, so equivalent states share one pipeline (each
// pipeline is a Direct3D 12 PSO, created on the render thread at first use; facts §10.1):
// - blending off: the blend factors and op;
// - stencil off: the whole stencil state (Direct3D 12 neither tests nor writes the stencil then);
// - depth test off: the depth function, and depth writes (PipelineCache::create writes depth only with the test on);
// - no culling: the front face.
// The stencil reference is always reset: it is set per draw.
PipelineState canonical_pipeline_state(const PipelineState& state);

struct PipelineKey {
    PipelineState state;   // canonical_pipeline_state of the draw's state
    VertexLayout layout;
    Prim prim = Prim::TriangleList;
};
bool operator==(const PipelineKey& a, const PipelineKey& b);
PipelineKey pipeline_key(const DrawCall& draw);

// The vertex input of a pipeline for `layout`: one shader input per AttribSlot, at location = the slot's value, taken
// from the draw's vertices when the layout has the attribute and from the defaults buffer otherwise.
struct VertexInput {
    SDL_GPUVertexBufferDescription buffers[2];
    SDL_GPUVertexAttribute attributes[6];
};
VertexInput vertex_input(const VertexLayout& layout);

class PipelineCache {
public:
    PipelineCache(SDL_GPUDevice* device, SDL_GPUShader* vertex_shader, SDL_GPUShader* pixel_shader,
                  SDL_GPUTextureFormat color_format, SDL_GPUTextureFormat depth_format);
    ~PipelineCache();
    PipelineCache(const PipelineCache&) = delete;
    PipelineCache& operator=(const PipelineCache&) = delete;

    // The pipeline for `draw`, created on first use. nullptr with `err` set when SDL refuses to create it.
    SDL_GPUGraphicsPipeline* get(const DrawCall& draw, std::string& err);
    size_t size() const { return pipelines_.size(); }

private:
    SDL_GPUGraphicsPipeline* create(const PipelineKey& key, std::string& err);

    SDL_GPUDevice* device_;
    SDL_GPUShader* vertex_shader_;
    SDL_GPUShader* pixel_shader_;
    SDL_GPUTextureFormat color_format_;
    SDL_GPUTextureFormat depth_format_;
    // A frame uses a few dozen pipelines, so a linear search is enough and keeps the key a plain struct.
    std::vector<std::pair<PipelineKey, SDL_GPUGraphicsPipeline*>> pipelines_;
};

}  // namespace rhi::detail
