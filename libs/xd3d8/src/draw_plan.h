#pragma once
// One D3D draw, as the front decides it (spec M18-D4.1): every check and skip today's recording code made, the vertex
// range, the snapshot's pipeline and pixel key, the frame's opening and the texture binds, then one packet that the back
// produces the rhi::DrawCall from (xd3d8_back/back_recorder.h; ruling R1, spec M3b §4.3 "Vertex path", M3b-D5).
#include <cstdint>

#include "device.h"

namespace xd3d8::detail {

// Where a draw's vertices come from: stream 0's vertex buffer, or the pointer a *UP draw passes.
struct VertexSource {
    const uint8_t* base = nullptr;   // vertex 0 of the stream
    uint32_t readable = 0;           // bytes that may be read from base; 0 = unknown, which skips the draw (range)
    uint32_t stride = 0;
    // Spec M18-D4.11: the guest address of the vertex buffer's memory when the stream is a vertex buffer D3D created
    // (base is then that memory), which may be named in place; 0 otherwise (a *UP draw, a header the game built).
    uint32_t buffer = 0;
};

struct DrawRequest {
    DWORD primitive = 0;             // D3DPRIMITIVETYPE, already checked to be 1-10
    VertexSource source;
    uint32_t first_vertex = 0;       // non-indexed: the first vertex; indexed: added to every index (base vertex)
    uint32_t vertex_count = 0;       // non-indexed draws
    const uint16_t* indices = nullptr;   // indexed draws: 16-bit indices (survey §2.2)
    uint32_t index_count = 0;
};

// Plans `request` as one draw and hands it to the back, or skips it with a reason (counted in d.stats, its cause warned
// once). False when nothing is recorded: a skip, or a draw that draws nothing.
bool plan_draw(Device& d, const DrawRequest& request);

// The same for the vertices collected between Begin and End (d.immediate).
bool plan_immediate(Device& d);

}  // namespace xd3d8::detail
