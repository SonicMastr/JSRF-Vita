#include "geometry.h"

#include <algorithm>
#include <cstring>

namespace jet2gxm {

bool plan_geometry(uint32_t stride, uint32_t vertex_count, uint32_t index_count, GeometryPlan& out, std::string& err) {
    out = GeometryPlan{};
    if (vertex_count == 0 || index_count == 0 || stride == 0 || stride % 4 != 0) {
        err = "geometry: " + std::to_string(vertex_count) + " vertices of " + std::to_string(stride) + " bytes, " +
              std::to_string(index_count) + " indices";
        return false;
    }
    out.vertex_count = vertex_count;
    out.index_count = index_count;
    out.stride = stride;
    out.index16 = vertex_count <= kMaxIndex16Vertices;
    out.vertex_bytes = stride * vertex_count;
    out.index_offset = out.vertex_bytes;   // a multiple of 4, enough for either index width
    out.index_bytes = index_count * (out.index16 ? 2u : 4u);
    out.bytes = out.index_offset + out.index_bytes;
    return true;
}

bool write_geometry(const GeometryPlan& plan, const float* vertices, const uint32_t* indices, uint8_t* dst,
                    std::string& err) {
    // Indices are checked before anything is written: the GPU would read past the vertices.
    for (uint32_t i = 0; i < plan.index_count; ++i)
        if (indices[i] >= plan.vertex_count) {
            err = "geometry: index " + std::to_string(indices[i]) + " of " + std::to_string(plan.vertex_count) +
                  " vertices";
            return false;
        }
    std::memcpy(dst, vertices, plan.vertex_bytes);
    uint8_t* at = dst + plan.index_offset;
    if (!plan.index16) {
        std::memcpy(at, indices, plan.index_bytes);
        return true;
    }
    uint16_t* narrow = reinterpret_cast<uint16_t*>(at);   // index_offset is a multiple of 4
    for (uint32_t i = 0; i < plan.index_count; ++i) narrow[i] = uint16_t(indices[i]);
    return true;
}

KeptGeometry* GeometryStore::create(const float* vertices, uint32_t stride, uint32_t vertex_count,
                                    const uint32_t* indices, uint32_t index_count, std::string& err) {
    KeptGeometry* geometry = reserve(stride, vertex_count, index_count, err);
    if (geometry && !write_geometry(geometry->plan, vertices, indices, geometry->memory.data, err)) {
        arena_.release_now(geometry->memory);  // never used: the last entry, taken out again
        geometry_.pop_back();
        return nullptr;
    }
    return geometry;
}

KeptGeometry* GeometryStore::reserve(uint32_t stride, uint32_t vertex_count, uint32_t index_count, std::string& err) {
    auto geometry = std::make_unique<KeptGeometry>();
    if (!plan_geometry(stride, vertex_count, index_count, geometry->plan, err)) return nullptr;
    if (!arena_.allocate(geometry->plan.bytes, geometry->memory, err)) return nullptr;
    geometry_.push_back(std::move(geometry));
    return geometry_.back().get();
}

void GeometryStore::note_use(KeptGeometry& geometry, uint32_t serial) {
    if (!geometry.used || serial_after(serial, geometry.last_use)) geometry.last_use = serial;
    geometry.used = true;
}

void GeometryStore::release(KeptGeometry* geometry) {
    if (geometry == nullptr || geometry->released) return;
    geometry->released = true;
    releasing_.push_back(geometry);
}

void GeometryStore::retire(uint32_t completed_serial) {
    for (size_t i = 0; i < releasing_.size();) {
        KeptGeometry* geometry = releasing_[i];
        if (geometry->used && !serial_reached(completed_serial, geometry->last_use)) {
            ++i;
            continue;
        }
        arena_.release_now(geometry->memory);
        releasing_.erase(releasing_.begin() + i);
        geometry_.erase(std::find_if(geometry_.begin(), geometry_.end(),
                                     [&](const std::unique_ptr<KeptGeometry>& g) { return g.get() == geometry; }));
    }
    arena_.retire(completed_serial);
}

}  // namespace jet2gxm
