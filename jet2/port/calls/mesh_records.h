// What a mesh draw looks up in its buffers' headers (jet2_draw_mesh, entry_points.cpp): for a vertex buffer and an
// index buffer, the index buffer's Data, and that the vertex buffer was static. Four words a pair, so a mesh costs half
// a cache line where the three calls it replaces read both headers and the vertex buffer's facts, a line each.
//
// A record is right while the buffers' generation is what it was made at (buffers_changed, recording.h): every call
// that can make a buffer at an address, give a header another Data or turn a buffer dynamic is a waiting call, which
// bumps it. CWrappedBuffer::Release frees two headers with no call; whatever is made there next is made by such a
// call. The one header the game writes itself (CWrappedBuffer::WrapBuffers, indexBuffer->Data) it writes right after
// XGSetIndexBufferHeader, which waits. Game thread only.
#pragma once

#include <stdint.h>

namespace jet2::calls {

struct MeshRecord {
    const void* vertices;   // both headers: the record is of this pair and no other
    const void* indices;
    uint32_t index_data;    // the index buffer header's Data
    uint32_t generation;    // 0: never made
};

// One record for each pair, found by the vertex buffer's address: a pair whose place another took is looked up again.
class MeshRecords {
public:
    static constexpr uint32_t kBits = 12;   // 4096 records, 64 KB, of which a frame touches its meshes'

    MeshRecord& at(const void* vertices) {
        // the address times 2^32 over the golden ratio, and its top bits: the headers lie a few words apart
        const uint32_t address = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(vertices));
        return records_[(address * 0x9E3779B1u) >> (32 - kBits)];
    }

private:
    MeshRecord records_[1u << kBits] = {};
};

}  // namespace jet2::calls
