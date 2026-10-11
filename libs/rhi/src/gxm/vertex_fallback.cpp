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
    output.layout = full ? diagnostic_combiner_layout() :
        (textured ? diagnostic_textured_layout() : diagnostic_layout());
    const size_t count = output.vertices.size / sizeof(xshader::VertexOut);
    output.vertices = storage.allocate(count * output.layout.stride);
    for (size_t i=0;i<count;++i) {
        xshader::VertexOut vertex;
        std::memcpy(&vertex,scratch.storage.arena().data()+scratch.draw.vertices.offset+i*sizeof vertex,sizeof vertex);
        // Match native entry z and the diagnostic viewport's 0.5/0.5 depth.
        vertex.pos[2] = 2.0f*vertex.pos[2]-vertex.pos[3];
        auto* to = storage.arena_bytes(output.vertices)+i*output.layout.stride;
        std::memcpy(to,vertex.pos,16); std::memcpy(to+16,vertex.d0,16);
        if (full) {
            std::memcpy(to+32,vertex.d1,16); std::memcpy(to+48,vertex.t,64);
        } else if (textured) std::memcpy(to+32,vertex.t[0],16);
    }
    if (scratch.draw.indices.size) output.indices = storage.append(
        scratch.storage.arena().data()+scratch.draw.indices.offset,scratch.draw.indices.size);
    return true;
}
} // namespace rhi::gxm
