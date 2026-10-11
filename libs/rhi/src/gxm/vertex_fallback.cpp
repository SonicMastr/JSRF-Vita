#include "vertex_fallback.h"
#include "diagnostic_support.h"
#include <xshader/xshader.h>
#include <cstring>
namespace rhi::gxm {
bool vertex_fallback(const FrameList& frame, const DrawCall& source, NativeVertexFallback& scratch,
                     FrameList& storage, DrawCall& output, std::string& reason) {
    storage.reset(); output = {};
    if (!lower_native_vertex_draw(frame,source,scratch,reason)) return false;
    output = scratch.draw;
    const bool textured = program_reads_texture(source.program,0);
    const bool full = full_fragment(source);
    const bool points = source.prim == Prim::PointList;
    output.layout = full ? diagnostic_combiner_layout(points) :
        (textured ? diagnostic_textured_layout(points) : diagnostic_layout(points));
    const size_t count = output.vertices.size / sizeof(xshader::VertexOut);
    output.vertices = storage.allocate(count * output.layout.stride);
    for (size_t i=0;i<count;++i) {
        xshader::VertexOut vertex;
        std::memcpy(&vertex,scratch.storage.arena().data()+scratch.draw.vertices.offset+i*sizeof vertex,sizeof vertex);
        // Ordinary RHI depth: the fixed GXM entry performs 2*z-w once.
        auto* to = storage.arena_bytes(output.vertices)+i*output.layout.stride;
        std::memcpy(to,vertex.pos,16); std::memcpy(to+16,vertex.d0,16);
        if (full) {
            std::memcpy(to+32,vertex.d1,16); std::memcpy(to+48,vertex.t,64);
        } else if (textured) std::memcpy(to+32,vertex.t[0],16);
        if (points) {
            const float size=scratch.point_sizes[i];
            uint32_t bits; std::memcpy(&bits,&size,4);
            const auto magnitude=bits&0x7FFFFFFFu;
            if (magnitude>=0x7F800000u || ((bits>>31) && magnitude)) {
                reason="GXM point size must be finite and nonnegative";
                storage.reset(); output={}; return false;
            }
            std::memcpy(to+output.layout.stride-4,&size,4);
        }
    }
    if (scratch.draw.indices.size) output.indices = storage.append(
        scratch.storage.arena().data()+scratch.draw.indices.offset,scratch.draw.indices.size);
    return true;
}
} // namespace rhi::gxm
