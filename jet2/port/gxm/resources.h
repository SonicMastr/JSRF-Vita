// The resource worker: the CPU work that fills a new texture's or a kept geometry's GPU memory (Morton order, block
// reorder, mip filtering, index narrowing). Renderer design 2.2 and 5 put it on its own thread on CPU2.
//
// The render thread hands the jobs over from Sink::create_texture and Sink::create_geometry, and before the first draw
// that reads an object it checks the object's flag (Texture::stored->converted, Geometry::ready) and waits if unset.
//
// ResourceWorker is the job interface. InlineResourceWorker is a SYNCHRONOUS STAND-IN for the CPU2 thread: it does the
// work on the calling thread (the render thread, so it is off the device layer's thread, but it delays submission).
#pragma once

#include <atomic>

#include "frame_memory.h"
#include "gpu.h"
#include "textures_convert.h"

namespace jet2::gxm {

class ResourceWorker {
public:
    virtual ~ResourceWorker() = default;
    // data: CreateTexture's staging block (texture_data.h's tight layout) or null, which zeroes the texture. The worker
    // releases it to `staging` once read, writes texture.stored's memory and then sets stored->converted. A target
    // (desc.target) has no memory to fill: only the block is released.
    virtual void convert_texture(gpu::Texture& texture, void* data, Staging& staging) = 0;
    // block: CreateGeometry's staging block: the vertices, then 32-bit indices. The worker releases it, writes
    // geometry.kept's memory and then sets ready (and broken, if an index names a missing vertex).
    virtual void write_geometry(gpu::Geometry& geometry, void* block, Staging& staging) = 0;
    // Returns once `done` (one of the flags above) is set.
    virtual void wait(const std::atomic<bool>& done) = 0;
};

// Does each job before returning.
class InlineResourceWorker : public ResourceWorker {
public:
    void convert_texture(gpu::Texture& texture, void* data, Staging& staging) override;
    void write_geometry(gpu::Geometry& geometry, void* block, Staging& staging) override;
    void wait(const std::atomic<bool>&) override {}

private:
    jet2gxm::ConvertScratch scratch_;
    std::vector<gpu::SubData> levels_;
};

}  // namespace jet2::gxm
