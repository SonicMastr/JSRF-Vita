#pragma once
// The CPU side of the vertex path is the back's (xd3d8_back/vertex_path.h). The front adds what reads the device: the
// depth scale of its depth target, and fvf_info and fvf_layout with their warnings in the kernel log (draw_state.cpp).
#include <xd3d8_back/vertex_path.h>

#include "device.h"

namespace xd3d8::detail {

// The depth buffer's scale for the device's depth target (FUN_00192D90; facts §1).
float depth_scale(const Device& d);
bool fvf_info(DWORD fvf, FvfInfo& info);
bool fvf_layout(DWORD fvf, rhi::VertexLayout& layout);

}  // namespace xd3d8::detail
