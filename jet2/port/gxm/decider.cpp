#include "decider.h"

#include <algorithm>
#include <cstring>
#include <new>

#include "geometry.h"
#include "objects.h"
#include "region.h"

namespace jet2::gxm {

namespace {

// A draw as the decisions see it: what its record says, with what the records before it left out filled in.
struct DecisionDraw {
    const gpu::Shader* pixel;
    const gpu::Shader* vertex;
    gpu::Geometry* geometry;
    gpu::Texture* textures[4];
    const gpu::Sampler* samplers[4];
    const gpu::State* state;
    bool has_depth, without_blur;
    const PixelFacts* constants;   // null: the game gave no pixel constants
    float vertex_alpha;            // constant_vertex_alpha of the draw's vertex constants
    AlphaInput vertex_input;       // constant_vertex_input of them
};

float factor_of(const DecisionDraw& draw) { return draw.constants ? draw.constants->factor : -1; }

// The smallest alpha of the inputs `formula` multiplies, for this draw. `unkept`: the vertex colour is in vertices of
// the draw's own, which are not examined.
AlphaBounds alpha_bounds(const DecisionDraw& draw, const AlphaFormula& formula, bool& unkept) {
    AlphaBounds bounds;
    unkept = false;
    for (int unit = 0; unit < 4; ++unit) {
        const gpu::Texture* texture = draw.textures[unit];
        if (formula.texture[unit] == 0 || texture == nullptr || texture->desc.target) continue;
        float smallest = texture->min_alpha / 255.0f;
        const gpu::Sampler* sampler = draw.samplers[unit];
        if (sampler != nullptr && (sampler->address[0] == gpu::ADDRESS_BORDER ||
                                   sampler->address[1] == gpu::ADDRESS_BORDER ||
                                   sampler->address[2] == gpu::ADDRESS_BORDER))
            smallest = std::min(smallest, sampler->border[3]);
        bounds.texture[unit] = smallest;
    }
    if (formula.factor != 0) {
        const float factor = factor_of(draw);
        bounds.factor = factor > 1 ? 1 : factor;
    }
    if (formula.vertex == 0) return bounds;
    const VertexAlpha& from = draw.vertex->vertex_alpha;
    if (from.kind == VertexAlpha::kAttribute) {
        unkept = draw.geometry == nullptr;
        const uint16_t mask = draw.vertex->ref.mask;
        if (!unkept && (mask >> from.attribute & 1))
            bounds.vertex = draw.geometry->min_w[attribute_offset(mask, from.attribute) / kVertexVectorBytes];
    } else {
        bounds.vertex = draw.vertex_alpha;
    }
    return bounds;
}

// The draw's inputs as the proof that every fragment fails the test sees them (alpha.h). A game texture's texels are of
// 8 bits, so finite, as is its border colour, a D3DCOLOR; a target's content is not known. The vertices of the draw's own
// are not examined.
AlphaInputs alpha_inputs(const DecisionDraw& draw) {
    AlphaInputs inputs;
    for (int unit = 0; unit < 4; ++unit) {
        const gpu::Texture* texture = draw.textures[unit];
        if (texture != nullptr && !texture->desc.target) inputs.texture[unit] = AlphaInput::kFinite;
    }
    inputs.factor = alpha_input(factor_of(draw));
    const VertexAlpha& from = draw.vertex->vertex_alpha;
    const uint16_t mask = draw.vertex->ref.mask;
    if (from.kind != VertexAlpha::kAttribute) {
        inputs.vertex = draw.vertex_input;
    } else if (draw.geometry != nullptr && (mask >> from.attribute & 1)) {
        const uint32_t slot = attribute_offset(mask, from.attribute) / kVertexVectorBytes;
        inputs.vertex = vertex_input(draw.geometry->min_w[slot], draw.geometry->max_w[slot]);
    }
    return inputs;
}

// Whether an input that the formula multiplies may be exactly 0 everywhere. Without one no draw can be proven to draw
// nothing, and nearly every draw is without one: this is all that they pay for the proof.
inline bool may_have_zero_input(const DecisionDraw& draw, const AlphaFormula& formula) {
    if (formula.factor != 0 && factor_of(draw) == 0) return true;
    if (formula.vertex == 0) return false;
    if (draw.vertex->vertex_alpha.kind == VertexAlpha::kAttribute)
        return draw.geometry != nullptr && draw.geometry->zero_w != 0;
    return draw.vertex_input == AlphaInput::kZero;
}

// Out of line: it runs for a few draws a frame, and the code of the others' path stays short for the instruction cache.
[[gnu::noinline]] bool draws_nothing(const DecisionDraw& draw, const AlphaFormula& formula, float reference) {
    return every_fragment_fails(formula, alpha_inputs(draw), reference);
}

// The triangles a draw makes of its kept geometry's indices (region.h): the sink draws them all, in this topology.
CellOrder cell_order(const gpu::State& state) {
    if (state.wireframe) return CellOrder::kNone;   // the edges of a triangle of no area are drawn too
    if (state.topology == gpu::TOPOLOGY_TRIANGLES) return CellOrder::kList;
    return state.topology == gpu::TOPOLOGY_TRIANGLE_STRIP ? CellOrder::kStrip : CellOrder::kNone;
}

// Replaces the smallest alpha of each texture whose grid and coordinate box are both known by that of the texels the draw
// can read (region.h): in `by_box` as the box of its coordinates bounds them, in `by_triangles` as its triangles do too,
// which is never less. False when there was no such texture.
bool bound_by_region(const DecisionDraw& draw, const AlphaFormula& formula, AlphaBounds& by_box,
                     AlphaBounds& by_triangles) {
    if (draw.geometry == nullptr) return false;
    bool bounded = false;
    const uint16_t mask = draw.vertex->ref.mask;
    for (int unit = 0; unit < 4; ++unit) {
        const gpu::Texture* texture = draw.textures[unit];
        const gpu::Sampler* sampler = draw.samplers[unit];
        const int attribute = draw.vertex->coordinates[unit];
        if (formula.texture[unit] == 0 || (formula.plain >> unit & 1) == 0 || texture == nullptr ||
            !texture->alpha_grid || sampler == nullptr || attribute < 0 || (mask >> attribute & 1) == 0 ||
            draw.constants == nullptr || draw.constants->bytes < kTextureScaleBytes + 16u * (unit + 1))
            continue;
        // the blur's taps reach past the box, unless the program drawn has none. An anisotropic sampler needs no rule of
        // its own: the sink draws it as bilinear (state.cpp sampler_words, "anisotropic filtering is linear
        // filtering"), so a sample reads the two texels a side around its coordinate, at whichever level; the grid
        // holds every level's texels with a texel of that level as the margin (region.h fold_alpha_level).
        const float* scale = draw.constants->scale[unit];
        if (!draw.without_blur && scale[2] != 0) continue;
        const auto repeats = [](uint8_t mode) { return mode == gpu::ADDRESS_WRAP; };
        const auto clamps = [](uint8_t mode) { return mode == gpu::ADDRESS_CLAMP; };
        const uint8_t u = sampler->address[0], v = sampler->address[1];
        if ((!repeats(u) && !clamps(u)) || (!repeats(v) && !clamps(v))) continue;
        const uint32_t slot = attribute_offset(mask, static_cast<uint8_t>(attribute)) / kVertexVectorBytes;
        const CoordinateBox& box = draw.geometry->boxes[slot];
        if (!box.known || !(scale[0] >= 0) || !(scale[1] >= 0)) continue;
        const RegionBounds smallest = remembered_min_alpha(
            draw.geometry->region_memo[unit], *texture->alpha_grid, texture->desc.width, texture->desc.height, box, slot,
            scale[0], scale[1], repeats(u), repeats(v), draw.geometry->triangle_cells, cell_order(*draw.state));
        by_box.texture[unit] = smallest.box / 255.0f;
        by_triangles.texture[unit] = smallest.triangles / 255.0f;
        bounded = true;
    }
    return bounded;
}

AlphaDecision decide_alpha(const DecisionDraw& draw, bool keep, BlendedTest blended_test) {
    const gpu::Shader& pixel = *draw.pixel;
    if (pixel.discard.bits == 0) return AlphaDecision::kNoTest;
    if (keep) return AlphaDecision::kKeptSwitch;
    if (draw.state->blendEnable && blended_test == BlendedTest::kKeep) return AlphaDecision::kKeptSwitch;
    if (pixel.discard.bits != kAlphaTest) return AlphaDecision::kKeptOtherDiscard;
    const AlphaFormula& formula = pixel.formula;
    const bool has_reference = draw.constants != nullptr && draw.constants->bytes >= kAlphaReferenceBytes + 4;
    const float reference = has_reference ? draw.constants->reference : 255.0f;
    // First: a draw that draws nothing needs no program without the test. Not with a fallback of the bank's, which is
    // not the game's program, nor where the reference is past the game's constants (the program reads 0 there, which
    // keeps an alpha of 0 with a >= r).
    if (has_reference && !pixel.ref.fallback && !draw.vertex->ref.fallback && may_have_zero_input(draw, formula) &&
        draws_nothing(draw, formula, reference))
        return AlphaDecision::kDrawsNothing;
    if (pixel.ref.notest < 0) return AlphaDecision::kKeptNoVariant;
    // the measurement that is not the game's picture (alpha.h): the test goes even where it decides a depth write
    if (draw.state->blendEnable && blended_test == BlendedTest::kDrop && pixel.discard.greater && reference == 0)
        return AlphaDecision::kRemovedBlend;
    // a blended draw of a > 0 that writes no depth: what the test drops would have changed nothing
    if (pixel.discard.greater && reference == 0 &&
        zero_alpha(*draw.state, draw.has_depth) == ZeroAlpha::kChangesNothing)
        return AlphaDecision::kRemovedBlend;
    if (!formula.known) return AlphaDecision::kKeptFormula;
    bool unkept = false;
    AlphaBounds bounds = alpha_bounds(draw, formula, unkept);
    AlphaDecision decision = prove_alpha_test(formula, bounds, static_cast<uint32_t>(reference));
    AlphaBounds by_triangles = bounds;
    if (decision == AlphaDecision::kKeptTexture && bound_by_region(draw, formula, bounds, by_triangles)) {
        decision = prove_alpha_test(formula, bounds, static_cast<uint32_t>(reference));
        if (decision == AlphaDecision::kRemovedOpaque) return AlphaDecision::kRemovedRegion;
        if (decision == AlphaDecision::kKeptTexture) {
            decision = prove_alpha_test(formula, by_triangles, static_cast<uint32_t>(reference));
            if (decision == AlphaDecision::kRemovedOpaque) return AlphaDecision::kRemovedTriangles;
            if (decision == AlphaDecision::kKeptTexture) return AlphaDecision::kKeptRegion;
        }
    }
    return decision == AlphaDecision::kKeptVertex && unkept ? AlphaDecision::kKeptUnkept : decision;
}

// Whether a blended draw can be drawn without blending: its blend copies the source at alpha 1, every fragment's alpha
// is 1, and no discard is left to make it punch-through anyway. `by_region`: the whole textures do not show the alpha to
// be 1, the region the draw can read does (region.h).
bool blend_is_off(const DecisionDraw& draw, AlphaDecision decision, bool keep, bool& by_region) {
    by_region = false;
    if (keep || !blend_copies_at_alpha_one(*draw.state)) return false;
    if (decision != AlphaDecision::kNoTest && !removes_test(decision)) return false;
    const AlphaFormula& formula = draw.pixel->formula;
    if (!formula.known) return false;
    bool unkept = false;
    AlphaBounds bounds = alpha_bounds(draw, formula, unkept);
    if (alpha_is_one(formula, bounds)) return true;
    // The grid holds the smallest alpha of each cell over every level, with the levels' margins. So where the cells that
    // the draw's coordinates can read are all 255, every texel that any sample of the draw can touch is 255, and a
    // filtered sample of such texels is 1: what the whole-texture rule assumes too. The triangles' bound is never below
    // the box's, so it alone decides.
    AlphaBounds by_box = bounds;
    by_region = bound_by_region(draw, formula, by_box, bounds) && alpha_is_one(formula, bounds);
    return by_region;
}

}  // namespace

void decide_on_stage(Ring& ring, Decider& decider, const std::atomic<bool>& stop) {
    for (;;) {
        if (RecordHeader* record = ring.stage_front()) {
            decider.complete(record);
            ring.stage_pass();
        } else if (stop.load(std::memory_order_seq_cst)) {
            ring.stage_flush();
            return;
        } else {
            ring.stage_sleep(&stop);
        }
    }
}

void Decider::complete(RecordHeader* header) {
    switch (static_cast<RecordType>(header->type)) {
        case RecordType::Draw:
            draw(*std::launder(reinterpret_cast<DrawRecord*>(header)));
            break;
        case RecordType::Copy: {
            gpu::Texture* to = std::launder(reinterpret_cast<CopyRecord*>(header))->to.get();
            if (to) {
                to->min_alpha = 0;
                to->alpha_grid.reset();
            }
            break;
        }
        case RecordType::EndFrame: {
            EndFrameRecord& r = *std::launder(reinterpret_cast<EndFrameRecord*>(header));
            r.left_out_draws += left_out_draws_;
            r.left_out_indices += left_out_indices_;
            left_out_draws_ = left_out_indices_ = 0;
            break;
        }
        case RecordType::Scanned: {
            ScanResult* result = std::launder(reinterpret_cast<ScannedRecord*>(header))->result.get();
            result->apply();
            delete result;
            break;
        }
        default:
            break;
    }
}

void Decider::draw(DrawRecord& r) {
    DrawFound found;
    read_draw_record(r, parts_, found);
    if (found.pixel_facts) std::memcpy(&pixel_, found.pixel_facts, sizeof pixel_);
    DecisionDraw d;
    d.pixel = r.pixel_shader.get();
    d.vertex = r.vertex_shader.get();
    d.geometry = r.geometry.get();
    for (int unit = 0; unit < 4; ++unit) {
        d.textures[unit] = found.textures[unit];
        d.samplers[unit] = found.textures[unit] ? &parts_.samplers[unit] : nullptr;
    }
    d.state = &parts_.state;
    d.has_depth = parts_.depth != nullptr;
    d.without_blur = r.without_blur;
    d.constants = r.pixel_constants_given ? &pixel_ : nullptr;
    const VertexAlpha& from = d.vertex->vertex_alpha;
    if (found.has_vertex_alpha) {
        d.vertex_alpha = found.vertex_alpha.alpha;
        d.vertex_input = static_cast<AlphaInput>(found.vertex_alpha.input);
    } else {   // a source that does not read the constants
        d.vertex_alpha = constant_vertex_alpha(from, nullptr, 0);
        d.vertex_input = constant_vertex_input(from, nullptr, 0);
    }
    const AlphaDecision decision = decide_alpha(d, options_.keep_alpha_test, options_.blended_test);
    // A draw whose every fragment fails the test changes nothing: it is not played, only counted for the census
    // (alpha.h). JET2_GXM_DISCARD=check plays it all the same: the sink leaves it out of a shot's first drawing and
    // draws it in the second, with the test, and the comparison shows on the device that no pixel differs.
    if (decision == AlphaDecision::kDrawsNothing && !options_.record_left_out) {
        r.left_out = 1;
        ++left_out_draws_;
        left_out_indices_ += r.index_count;
        left_out_total_.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    r.alpha = static_cast<uint8_t>(decision);
    bool by_region = false;
    r.blend_off = blend_is_off(d, decision, options_.keep_alpha_test, by_region);
    r.blend_off_by_region = by_region;
    if (found.runs != nullptr && options_.runs != nullptr) {
        // the request and the ranges are in the record, which is this thread's until it passes it on
        auto& request = *reinterpret_cast<RunRequest*>(const_cast<uint8_t*>(found.runs));
        const jet2gxm::GeometryPlan& plan = d.geometry->kept->plan;
        const gpu::Texture* target = parts_.colour != nullptr ? parts_.colour : parts_.depth;
        options_.runs->test(RunDraw{d.vertex->position.get(), d.geometry->runs.get(), cell_order(*d.state),
                                    parts_.view.viewport, parts_.view.scissor, target ? target->desc.width : 0u,
                                    target ? target->desc.height : 0u, static_cast<uint8_t>(d.state->cull),
                                    plan.index_count, plan.vertex_count},
                            request);
    }
}

}  // namespace jet2::gxm
