#pragma once
#include <rhi/native_vertices.h>

namespace rhi {
// Backend-owned CPU fallback packets. Complete preserves VertexOut including
// CPU fog; Combiner keeps all seven float4 outputs without that trailing scalar.
// compact packets retain position/diffuse and optionally the first texcoord.
enum class NativeVertexPacking { Complete, Combiner, Color, Textured };

// Reuses only scratch's batch workspace; writes directly into destination.
// Point packets append validated oPts.x. No full intermediate arena is made.
bool lower_native_vertex_draw_packed(const FrameList& source, const DrawCall&,
    NativeVertexFallback& scratch, FrameList& destination, DrawCall& output,
    NativeVertexPacking, std::string& reason);
} // namespace rhi
