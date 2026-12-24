#include "backend.h"

#include <algorithm>
#include <cstring>

#include "../profile/ab_switch.h"
#include "alpha.h"
#include "objects.h"
#include "programs.h"

namespace jet2::gxm {

namespace {

// The blur and scale answers come from two masks of the pixel constants, made when the constants change, and the units
// a program samples are filled and looked at for a target in one walk; else each draw asks anew.
jet2::ab::Switch known_answers("JET2_M49_ANSWERS");

// The rows of a geometry drawn by a program with a scale it was not last drawn with. Out of line: once a geometry,
// program and scale.
[[gnu::noinline]] void fill_row_memo(const gpu::Shader& vertex, gpu::Geometry& geometry, uint32_t scale_bits) {
    float scale;
    std::memcpy(&scale, &scale_bits, sizeof scale);
    RowMemo& memo = geometry.row_memo;
    memo.program = &vertex;
    memo.scale = scale_bits;
    memo.whole = !address_rows(vertex.constants, geometry.address_values, scale, memo.rows);
    if (!memo.whole) memo.spans = row_spans(memo.rows);
}

// Whether JET2_GXM_ROWS=check compares the draws of this frame. Out of line: the check's alone.
[[gnu::noinline]] bool frame_checked(const std::vector<uint32_t>& checked, uint32_t frame) {
    return std::find(checked.begin(), checked.end(), frame) != checked.end();
}

// The rows a draw with a program that reads through a0 reads: those its kept geometry's addresses reach, else all of
// c[] (the claim already in info).
void narrow_rows(const gpu::Shader& vertex, const gpu::Draw& draw, DrawInfo& info) {
    const ConstantPlan& plan = vertex.constants;
    gpu::Geometry* const geometry = draw.geometry;
    if (plan.narrow && geometry != nullptr) {
        uint32_t scale = 0;   // past the game's constants the block is zero
        if (draw.vertexConstants != nullptr && draw.vertexConstantBytes >= 4 &&
            plan.scale_at <= draw.vertexConstantBytes - 4)
            std::memcpy(&scale, static_cast<const uint8_t*>(draw.vertexConstants) + plan.scale_at, 4);
        const RowMemo& memo = geometry->row_memo;
        if (memo.program != &vertex || memo.scale != scale) fill_row_memo(vertex, *geometry, scale);
        if (!memo.whole) {
            info.vertex_rows = &memo.rows;
            info.vertex_spans = &memo.spans;
            return;
        }
    }
    info.whole_palette = true;
}

}  // namespace

void Backend::fill_sampled_units(const gpu::Shader& pixel, DrawInfo& info) const {
    for (uint32_t unit = 0; unit < 4; unit++) {
        if (!(pixel.samplers >> unit & 1)) continue;
        const bool cube = pixel.cubes >> unit & 1;
        const gpu::Texture* bound = info.textures[unit];
        if (bound && (bound->desc.kind == gpu::KIND_CUBE) == cube) continue;
        info.textures[unit] = cube ? setup_.white_cube : setup_.white_2d;
        info.samplers[unit] = setup_.stand_in_sampler;
        info.sampler_generation[unit] = kStandInSamplerGeneration;
    }
}

void Backend::sample_units(const gpu::Shader& pixel, DrawInfo& info) const {
    for (uint32_t unit = 0; unit < 4; unit++) {
        const gpu::Texture* bound = info.textures[unit];
        if (pixel.samplers >> unit & 1) {
            const bool cube = pixel.cubes >> unit & 1;
            if (bound == nullptr || (bound->desc.kind == gpu::KIND_CUBE) != cube) {
                bound = info.textures[unit] = cube ? setup_.white_cube : setup_.white_2d;
                info.samplers[unit] = setup_.stand_in_sampler;
                info.sampler_generation[unit] = kStandInSamplerGeneration;
            }
        }
        if (bound != nullptr) info.samples_target |= bound->desc.target;
    }
}

// The path every draw takes: no allocation, no hashing, and the constants are copied only when their generation says
// they are new (encode.h).
void Backend::draw(const gpu::Draw& draw) {
    if (setup_.runs.testing() && draw.geometry != nullptr) __builtin_prefetch(&draw.geometry->run_box);
    DrawInfo info(draw);
#ifdef JET2_GPU_CONSTANT_GENERATIONS
    info.vertex_generation = draw.vertexConstantsGeneration;
    info.pixel_generation = draw.pixelConstantsGeneration;
#endif
#ifdef JET2_GPU_PART_GENERATIONS
    info.view_generation = draw.viewGeneration;
    info.state_generation = draw.stateGeneration;
    for (int i = 0; i < 4; i++) info.sampler_generation[i] = draw.samplerGeneration[i];
#endif
    const gpu::Shader& pixel = *draw.pixelShader;
    info.vertex_buffer_bytes = draw.vertexShader->buffer_bytes;
    info.pixel_buffer_bytes = pixel.buffer_bytes;
    // Decided here, from the game's constants in cached memory (programs.h).
    const bool known = known_answers.on();
    if (known) {
        // The same generation and size again are the same constants (DrawInfo), so the masks stand.
        if (info.pixel_generation == 0 || info.pixel_generation != masks_generation_ ||
            draw.pixelConstantBytes != masks_bytes_ || draw.pixelConstants == nullptr) {
            masks_ = scale_masks(draw.pixelConstants, draw.pixelConstantBytes);
            masks_generation_ = draw.pixelConstants != nullptr ? info.pixel_generation : 0;
            masks_bytes_ = draw.pixelConstantBytes;
        }
        info.without_blur = pixel.ref.noblur >= 0 && blur_is_off(masks_, pixel.full_samplers);
        info.without_scale = info.without_blur && pixel.ref.noblur_noscale >= 0 &&
                             scale_is_one(masks_, pixel.full_samplers, pixel.full_cubes);
        sample_units(pixel, info);
    } else {
        info.without_blur = pixel.ref.noblur >= 0 &&
                            blur_is_off(setup_.bank, pixel.ref, draw.pixelConstants, draw.pixelConstantBytes);
        info.without_scale = info.without_blur &&
                             scale_is_one(setup_.bank, pixel.ref, draw.pixelConstants, draw.pixelConstantBytes);
        if (pixel.samplers) fill_sampled_units(pixel, info);
    }
    const gpu::Shader& vertex = *draw.vertexShader;
    // What the decisions need of the vertex constants; the rest of what they read is in the record (decider.h).
    const VertexAlpha& from = vertex.vertex_alpha;
    if (from.kind == VertexAlpha::kConstant || from.kind == VertexAlpha::kProduct) {
        info.vertex_alpha_given = true;
        info.vertex_alpha.alpha = constant_vertex_alpha(from, draw.vertexConstants, draw.vertexConstantBytes);
        info.vertex_alpha.input =
            static_cast<uint32_t>(constant_vertex_input(from, draw.vertexConstants, draw.vertexConstantBytes));
    }
    if (vertex.constants.known) {
        info.vertex_rows = &vertex.constants.claim;
        info.vertex_spans = &vertex.constants.claim_spans;
        if (vertex.constants.relative) narrow_rows(vertex, draw, info);
    }
    if (setup_.rows_mode == RowsMode::kCheck)
        info.check_rows = frame_checked(setup_.checked_frames, setup_.recorder.frame());

    if (!known)
        for (const gpu::Texture* texture : info.textures)
            if (texture != nullptr) info.samples_target |= texture->desc.target;
    setup_.runs.attach(draw, info);   // the decisions test the draw's runs (run_pass.h)
    setup_.recorder.submit(draw, info);
}

}  // namespace jet2::gxm
