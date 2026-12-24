#include "scans.h"

#include <algorithm>
#include <limits>

#include "alpha.h"
#include "prefetch.h"

namespace jet2::gxm {
namespace {

uint8_t min_alpha_of(const gpu::TextureDesc& desc, const gpu::SubData* initial, bool census, TextureScan& out) {
    uint8_t (*scan)(const uint8_t*, uint32_t, uint32_t, uint32_t) = nullptr;
    switch (desc.format) {
        case gpu::FORMAT_BGRA8: scan = &min_alpha_bgra8; break;
        case gpu::FORMAT_BC1: scan = &min_alpha_bc1; break;
        case gpu::FORMAT_BC2: scan = &min_alpha_bc2; break;
        case gpu::FORMAT_BC3: scan = &min_alpha_bc3; break;
        default: return 0;
    }
    const uint32_t faces = desc.kind == gpu::KIND_CUBE ? 6 : 1;
    const uint32_t levels = desc.generateMips ? 1 : desc.levels;   // made levels average the first
    uint8_t smallest = 255;
    for (uint32_t face = 0; face < faces; ++face) {
        for (uint32_t level = 0; level < levels; ++level) {
            const gpu::SubData& sub = initial[face * levels + level];
            const uint32_t width = std::max(desc.width >> level, 1u), height = std::max(desc.height >> level, 1u);
            const uint32_t slices = desc.kind == gpu::KIND_3D ? std::max(desc.depth >> level, 1u) : 1;
            for (uint32_t z = 0; z < slices; ++z) {
                const uint8_t* data = static_cast<const uint8_t*>(sub.data) + z * sub.slicePitch;
                const uint8_t level_min = scan(data, width, height, sub.rowPitch);
                smallest = std::min(smallest, level_min);
                if (!census) continue;   // the counts below are for the census's lines alone
                const uint32_t zero = level_min == 0 ? zero_alpha_texels(desc.format, data, width, height, sub.rowPitch) : 0;
                (level == 0 ? out.zero_first : out.zero_rest) += zero;
                (level == 0 ? out.texels_first : out.texels_rest) += width * height;
            }
        }
    }
    return smallest;
}

// The smallest w (up to 1; -1 for a float4 with a NaN) and the largest of each float4 of kept geometry's vertices: what
// a program that hands one through as its diffuse alpha gives. A float4 past the stride: the largest is infinity, which
// no proof takes (alpha.h vertex_input).
void w_bounds(const float* vertices, uint32_t stride, uint32_t count, float (&smallest)[16], float (&largest)[16]) {
    const uint32_t floats = stride / sizeof(float), slots = std::min(floats / 4, 16u);
    std::fill(std::begin(largest), std::end(largest), std::numeric_limits<float>::infinity());
    for (uint32_t slot = 0; slot < slots; ++slot) {
        float lowest = 1, highest = 0;
        for (uint32_t vertex = 0; vertex < count; ++vertex) {
            const float* const at = vertices + static_cast<size_t>(vertex) * floats + 4 * slot + 3;
            jet2gxm::prefetch_ahead(at);   // the scans after this one find the vertices in the cache
            const float w = *at;
            if (w > highest) highest = w;
            if (w < lowest) lowest = w;
            else if (w != w) { lowest = -1; break; }
        }
        smallest[slot] = lowest;
        largest[slot] = highest;
    }
}

}  // namespace

TextureScan scan_texture(const gpu::TextureDesc& desc, const gpu::SubData* initial, bool census) {
    TextureScan scan;
    scan.min_alpha = min_alpha_of(desc, initial, census, scan);
    // A grid for a texture with alpha below 255 somewhere (the test's proof and the blend's both look at it) whose every
    // level is given: the levels the GPU makes itself (generateMips) are not known here, and neither is the level a
    // sample reads, so the grid holds all of them (region.h fold_alpha_level).
    if (scan.min_alpha < 255 && desc.kind == gpu::KIND_2D && desc.levels >= 1 && !desc.generateMips) {
        auto grid = std::make_unique<AlphaGrid>();
        bool built = build_alpha_grid(*grid, desc.format, static_cast<const uint8_t*>(initial->data), desc.width,
                                      desc.height, initial->rowPitch);
        for (uint32_t level = 1; built && level < desc.levels; ++level)
            built = fold_alpha_level(*grid, desc.format, static_cast<const uint8_t*>(initial[level].data),
                                     std::max(desc.width >> level, 1u), std::max(desc.height >> level, 1u),
                                     initial[level].rowPitch);
        if (built) scan.grid = std::move(grid);
    }
    return scan;
}

GeometryScan scan_geometry(const float* vertices, uint32_t stride, uint32_t vertex_count, const uint32_t* indices,
                           uint32_t index_count, uint64_t address_wanted, const RunSettings& runs) {
    GeometryScan scan;
    w_bounds(vertices, stride, vertex_count, scan.min_w, scan.max_w);
    const uint32_t floats = stride / sizeof(float), slots = std::min(floats / 4, 16u);
    for (uint32_t slot = 0; slot < slots; ++slot)
        if (vertex_input(scan.min_w[slot], scan.max_w[slot]) == AlphaInput::kZero)
            scan.zero_w |= static_cast<uint16_t>(1u << slot);
    for (uint32_t slot = 0; slot < slots; ++slot)
        scan.boxes[slot] = coordinate_box(vertices + 4 * slot, floats, vertex_count);
    scan.triangle_cells = triangle_cells(vertices, floats, slots, vertex_count, indices, index_count, scan.boxes);
    if (address_wanted != 0) scan.address_values = address_columns(vertices, stride, vertex_count, address_wanted);
    scan.runs = build_runs(vertices, floats, vertex_count, indices, index_count, runs);
    return scan;
}

}  // namespace jet2::gxm
