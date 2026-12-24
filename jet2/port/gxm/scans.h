// The scans of a new texture's texels and a new mesh's vertices. Their results are proofs that let a draw go without its
// alpha test or blending, with fewer constant rows, or not at all (alpha.h, region.h, constant_plan.h). No draw needs
// them: an object starts with "not known" (objects.h), which gives the same picture.
//
// Each scan reads only its arguments, so it can run on any thread. The device thread writes the results into the objects.
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "constant_plan.h"
#include "gpu.h"
#include "region.h"
#include "runs.h"

namespace jet2::gxm {

struct TextureScan {
    uint8_t min_alpha = 0;   // Texture::min_alpha
    // for the census, only when it is wanted: texels of alpha 0 and all texels, of the first level and of the others
    uint32_t zero_first = 0, texels_first = 0, zero_rest = 0, texels_rest = 0;
    std::unique_ptr<AlphaGrid> grid;   // Texture::alpha_grid, without its serial
};
// Of a sampled texture created from data. `initial` as gpu::Device::CreateTexture's, at any pitches: the game's own
// pointers, or those of a staging block (texture_data.h). `census`: count the texels of alpha 0 too.
TextureScan scan_texture(const gpu::TextureDesc& desc, const gpu::SubData* initial, bool census);

struct GeometryScan {
    float min_w[16] = {};   // Geometry's fields of the same names (objects.h)
    float max_w[16] = {};
    uint16_t zero_w = 0;
    CoordinateBox boxes[16];
    std::vector<TriangleCells> triangle_cells;
    std::vector<AddressColumn> address_values;
    std::unique_ptr<MeshRuns> runs;   // runs.h
};
// Of a mesh to be kept: `vertices` of `stride` bytes of float4s and its indices. `address_wanted`: the vertex values
// that vertex programs take a0 from (ConstantPlan::columns of every one so far). `runs`: how its runs are made.
GeometryScan scan_geometry(const float* vertices, uint32_t stride, uint32_t vertex_count, const uint32_t* indices,
                           uint32_t index_count, uint64_t address_wanted, const RunSettings& runs = {});

}  // namespace jet2::gxm
