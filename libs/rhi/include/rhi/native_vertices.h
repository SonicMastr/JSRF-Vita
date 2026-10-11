#pragma once
// M16-D3/D6: renderer fallback consumes owned draw bytes, never guest memory.
#include "rhi.h"

namespace rhi {
struct NativeVertexScratch;
struct NativeVertexFallback {
    NativeVertexFallback();
    ~NativeVertexFallback();
    NativeVertexFallback(const NativeVertexFallback&) = delete;
    NativeVertexFallback& operator=(const NativeVertexFallback&) = delete;
    FrameList storage;
    DrawCall draw;
    std::unique_ptr<NativeVertexScratch> scratch; // lazy, reused across rejected draws
};

// The source draw has passed validate(). Rejection must leave a reason;
// success produces an ordinary pre-transformed draw preserving its pipeline,
// textures, primitive and index/first ranges. Source data remains unchanged.
bool lower_native_vertex_draw(const FrameList& source, const DrawCall&,
                              NativeVertexFallback& out, std::string& reason);
// Binding scan plus grouped intermediate-range admission for experimental
// GPU trials. Driver rounding, denormals and raster tails need qualification.
bool native_vertex_bindings_supported(const FrameList&, const DrawCall&, std::string& reason);
} // namespace rhi
