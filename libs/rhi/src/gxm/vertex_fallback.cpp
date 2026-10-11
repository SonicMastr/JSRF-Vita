#include "vertex_fallback.h"
#include "diagnostic_support.h"
#include "native_vertex_packing.h"
namespace rhi::gxm {
bool vertex_fallback(const FrameList& frame, const DrawCall& source, NativeVertexFallback& scratch,
                     FrameList& storage, DrawCall& output, std::string& reason) {
    const bool textured = program_reads_texture(source.program,0);
    const bool full = full_fragment(source);
    const auto packing = full ? NativeVertexPacking::Combiner :
        (textured ? NativeVertexPacking::Textured : NativeVertexPacking::Color);
    // Ordinary RHI depth is retained; the fixed GXM entry performs 2*z-w once.
    return lower_native_vertex_draw_packed(frame, source, scratch, storage, output, packing, reason);
}
} // namespace rhi::gxm
