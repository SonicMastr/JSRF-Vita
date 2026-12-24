#pragma once
// Kept geometry (gpu::Device::CreateGeometry, design 2.4): one block in the geometry arena, the float4 vertices as
// they are, then the indices. The caller's pointers are valid only during the call, so the copy is made at once.
//
// 16-bit indices when every vertex is below 64000: psp2/gxm.h says of SCE_GXM_INDEX_SOURCE_INDEX_16BIT "Values must be
// lower than 64000" (the guide gives 64K for instanced sources). Larger geometry keeps 32 bits. The index width is part
// of the patched vertex program's stream, so the device picks the program variant from plan.index16.
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "memory.h"
#include "vertex_layout.h"

namespace jet2gxm {

constexpr uint32_t kMaxIndex16Vertices = 64000;

struct GeometryPlan {
    uint32_t vertex_count = 0, index_count = 0;
    uint32_t stride = 0;         // bytes a stored vertex
    uint32_t source_stride = 0;  // bytes a vertex as it is given (float4s)
    const VertexLayout* layout = nullptr;   // how it is stored; null: as it is given
    uint32_t vertex_bytes = 0;   // of the stored vertices
    uint32_t index_offset = 0;   // from the block's start
    uint32_t index_bytes = 0;
    uint32_t bytes = 0;
    bool index16 = false;
};
// False and `err` for no vertices or indices, or a stride that is not a positive multiple of 4.
// `stride` is the given vertices'. With a layout they are stored packed, and `stride` must be its source_stride.
bool plan_geometry(uint32_t stride, uint32_t vertex_count, uint32_t index_count, GeometryPlan& out, std::string& err,
                   const VertexLayout* layout = nullptr);
// Writes plan.bytes at `dst` (sequential, so it suits uncached memory). False when an index names a missing vertex.
bool write_geometry(const GeometryPlan& plan, const float* vertices, const uint32_t* indices, uint8_t* dst,
                    std::string& err);

struct KeptGeometry {
    GeometryPlan plan;
    Allocation memory;
    bool in_cdram = false;       // else in uncached main memory
    uint32_t last_use = 0;
    bool used = false;
    bool released = false;

    const uint8_t* vertices() const { return memory.data; }
    const uint8_t* indices() const { return memory.data + plan.index_offset; }
};

// What a draw reads of a kept mesh. The mesh's gpu::Geometry holds a copy of it in the line the render thread reads at
// every draw anyway, so that the draw does not read the KeptGeometry's (M41). Fixed once the mesh is reserved.
struct GeometryWords {
    const uint8_t* vertices = nullptr;
    const uint8_t* indices = nullptr;
    uint32_t vertex_count = 0, index_count = 0;
    const VertexLayout* layout = nullptr;
    uint16_t stride = 0;
    bool index32 = false;
};

inline GeometryWords words_of(const KeptGeometry& kept) {
    return {kept.vertices(),  kept.indices(),
            kept.plan.vertex_count, kept.plan.index_count,
            kept.plan.layout, static_cast<uint16_t>(kept.plan.stride),
            !kept.plan.index16};
}

// Geometry allocated in an arena. Single-threaded.
class GeometryStore {
public:
    explicit GeometryStore(GpuArena& arena) : arena_(arena) {}
    // Null and `err` when the data is bad or the arena is full (the device then draws without keeping it).
    KeptGeometry* create(const float* vertices, uint32_t stride, uint32_t vertex_count, const uint32_t* indices,
                         uint32_t index_count, std::string& err, const VertexLayout* layout = nullptr);
    // Planned and allocated, not written: the caller writes it with write_geometry (the device leaves that to a
    // worker, so that the device layer's thread writes no uncached memory). Null and `err` as for create.
    // The layout, if there is one, outlives the geometry (vertex_layout.h VertexLayouts).
    KeptGeometry* reserve(uint32_t stride, uint32_t vertex_count, uint32_t index_count, std::string& err,
                          const VertexLayout* layout = nullptr);
    void note_use(KeptGeometry& geometry, uint32_t serial);
    void release(KeptGeometry* geometry);   // freed after its last frame
    void retire(uint32_t completed_serial);
    size_t live_count() const { return geometry_.size(); }

private:
    GpuArena& arena_;
    std::vector<std::unique_ptr<KeptGeometry>> geometry_;
    std::vector<KeptGeometry*> releasing_;
};

}  // namespace jet2gxm
