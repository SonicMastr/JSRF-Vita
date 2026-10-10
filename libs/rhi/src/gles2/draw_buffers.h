#pragma once
// GPU buffer placement for a validated GLES2 draw (M15 Vita driver notes).
#include "gles2/gl_api.h"
#include "gles2/gl_driver.h"
#include <rhi/rhi.h>

namespace rhi::gles2 {

struct DrawBufferBinding {
    uint32_t vertex_offset;
    uint32_t index_offset;
};

template<class Gl>
DrawBufferBinding bind_draw_buffers(Gl& gl, const DriverTraits& traits, const FrameList& frame,
                                   const DrawCall& draw, gl::GLuint arena_buffer,
                                   gl::GLuint index_buffer) {
    gl.BindBuffer(gl::ARRAY_BUFFER, arena_buffer);
    if (traits.patches_vertex_offsets) {
        // BufferData gives each draw fresh driver-owned storage, retained until
        // its GPU commands finish (installed buffers.o's frame purge path).
        // Relative offsets depend only on the layout, never the frame address.
        gl.BufferData(gl::ARRAY_BUFFER, gl::GLsizeiptr(draw.vertices.size),
                      frame.arena().data() + draw.vertices.offset, gl::STREAM_DRAW);
        if (draw.indices.size) {
            gl.BindBuffer(gl::ELEMENT_ARRAY_BUFFER, index_buffer);
            gl.BufferData(gl::ELEMENT_ARRAY_BUFFER, gl::GLsizeiptr(draw.indices.size),
                          frame.arena().data() + draw.indices.offset, gl::STREAM_DRAW);
        }
        return {0, 0};
    }
    if (draw.indices.size) gl.BindBuffer(gl::ELEMENT_ARRAY_BUFFER, arena_buffer);
    return {draw.vertices.offset, draw.indices.offset};
}

} // namespace rhi::gles2
