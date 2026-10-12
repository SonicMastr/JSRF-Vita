#pragma once
// M16-D3/D6: renderer fallback consumes owned draw bytes, never guest memory.
#include "rhi.h"
#include <xshader/vertex_domain.h>

namespace rhi {
struct NativeVertexScratch;
struct NativeVertexFallback {
    NativeVertexFallback();
    ~NativeVertexFallback();
    NativeVertexFallback(const NativeVertexFallback&) = delete;
    NativeVertexFallback& operator=(const NativeVertexFallback&) = delete;
    FrameList storage;
    DrawCall draw;
    // M16 point fallback: raw oPts.x per source vertex, retained independently
    // of first/index ranges. Empty for other primitives and rejected draws.
    std::vector<float> point_sizes;
    std::unique_ptr<NativeVertexScratch> scratch; // lazy, reused across rejected draws
};

// The source draw has passed validate(). Rejection must leave a reason;
// success produces an ordinary pre-transformed draw preserving its pipeline,
// textures, primitive and index/first ranges. Source data remains unchanged.
// Point rendering must also consume out.point_sizes; the ordinary vertex
// stream alone does not carry oPts.x.
bool lower_native_vertex_draw(const FrameList& source, const DrawCall&,
                              NativeVertexFallback& out, std::string& reason);
// Binding scan plus grouped intermediate-range admission for experimental
// GPU trials. Driver rounding, denormals and raster tails need qualification.
bool native_vertex_bindings_supported(const FrameList&, const DrawCall&, std::string& reason);
// Options describe qualified driver arithmetic. Point validation always
// follows the draw's primitive, independently of the caller's options.
bool native_vertex_bindings_supported(const FrameList&, const DrawCall&, std::string& reason,
                                     const xshader::VertexDomainOptions&);
} // namespace rhi
