#pragma once
#include <rhi/rhi.h>

namespace rhi::gxm {
constexpr uint32_t kDiagnosticSlotCount = 3, kDiagnosticSlotBytes = 256u << 10;
VertexLayout diagnostic_layout();
VertexLayout diagnostic_textured_layout();
VertexLayout diagnostic_combiner_layout();
bool full_fragment(const DrawCall& draw);
size_t diagnostic_draw_bytes(const DrawCall& draw);
std::string diagnostic_error(const FrameList& frame);
size_t diagnostic_geometry_bytes(const FrameList& frame);
} // namespace rhi::gxm
