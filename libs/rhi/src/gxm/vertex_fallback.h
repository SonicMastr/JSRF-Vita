#pragma once
#include <rhi/native_vertices.h>
namespace rhi::gxm {
bool vertex_fallback(const FrameList&, const DrawCall&, NativeVertexFallback& scratch,
                     FrameList& storage, DrawCall& output, std::string& reason);
} // namespace rhi::gxm
