#pragma once
#include <rhi/rhi.h>
#include "texture_heap.h"

namespace rhi::gxm {
constexpr uint32_t kDiagnosticSlotCount = 3, kDiagnosticSlotBytes = 256u << 10;
VertexLayout diagnostic_layout(bool points = false);
VertexLayout diagnostic_textured_layout(bool points = false);
VertexLayout diagnostic_combiner_layout(bool points = false);
// M3b ruling R8 / fixed.vs.hlsl pre_transformed_uv: UV1 selects the second
// input; every other valid source selects UV0. Bits name stages zero/one.
unsigned diagnostic_uv_variant(const DrawCall&);
uint64_t diagnostic_vertex_bytes(const DrawCall& draw);
// Write prevalidated source vertices into diagnostic_vertex_bytes(draw)
// bytes in the leased slot, adding size one for fixed points that omit it.
void diagnostic_write_vertices(const FrameList&, const DrawCall&, uint8_t* destination);
bool full_fragment(const DrawCall& draw);
uint64_t diagnostic_index_count(const DrawCall& draw);
// The frame/draw must have passed diagnostic_error and the destination must
// hold diagnostic_index_count(draw) U16s in the leased geometry slot.
void diagnostic_write_indices(const FrameList& frame, const DrawCall& draw, uint16_t* destination);
size_t diagnostic_draw_bytes(const DrawCall& draw);
std::string diagnostic_error(const FrameList& frame);
std::string diagnostic_target_error(const FrameList&, const TexturePlan&);
size_t diagnostic_geometry_bytes(const FrameList& frame);
} // namespace rhi::gxm
