#pragma once
// One D3D draw becomes one self-contained rhi::DrawCall in the current frame (ruling R1; spec M3b §4.3 "Vertex path",
// M3b-D5: the vertices and indices a draw reads are copied into the frame's arena).
#include <cstdint>

#include "device.h"

namespace xd3d8::detail {

// Where a draw's vertices come from: stream 0's vertex buffer, or the pointer a *UP draw passes.
struct VertexSource {
    const uint8_t* base = nullptr;   // vertex 0 of the stream
    uint32_t readable = 0;           // bytes that may be read from base; 0 = unknown, which skips the draw (range)
    uint32_t stride = 0;
};

struct DrawRequest {
    DWORD primitive = 0;             // D3DPRIMITIVETYPE, already checked to be 1-10
    VertexSource source;
    uint32_t first_vertex = 0;       // non-indexed: the first vertex; indexed: added to every index (base vertex)
    uint32_t vertex_count = 0;       // non-indexed draws
    const uint16_t* indices = nullptr;   // indexed draws: 16-bit indices (survey §2.2)
    uint32_t index_count = 0;
};

// Records `request` as one draw, or skips it with a reason (counted in d.stats; its cause warned once).
void record_draw(Device& d, const DrawRequest& request);

// Records the vertices collected between Begin and End (d.immediate).
void record_immediate(Device& d);

}  // namespace xd3d8::detail
