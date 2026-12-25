#include "draw_census.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "pass_type.h"

namespace jet2::gxm {

uint32_t census_seconds() {
    static const uint32_t seconds = [] {
        const char* value = std::getenv("JET2_GXM_CENSUS");
        return value != nullptr ? static_cast<uint32_t>(std::strtoul(value, nullptr, 10)) : 0u;
    }();
    return seconds;
}

DiscardFacts discard_facts(std::string_view hlsl) {
    DiscardFacts facts;
    const size_t test = hlsl.find("if (!(a ");
    if (test != std::string_view::npos) {
        facts.bits |= kAlphaTest;
        facts.greater = hlsl.compare(test + 8, 3, "> r") == 0;
        const size_t right = hlsl.find(" r", test + 8);   // after the comparison of "a > r" or "a >= r"
        if (right != std::string_view::npos && right - (test + 8) < sizeof facts.compare)
            hlsl.copy(facts.compare, right - (test + 8), test + 8);
    }
    if (hlsl.find(".a == 0) discard") != std::string_view::npos) facts.bits |= kAlphaKill;
    if (hlsl.find("clip(") != std::string_view::npos) facts.bits |= kClipPlane;
    return facts;
}

void DrawCensus::add(const CensusDraw& draw) {
    ++draws_;
    const bool discards = draw.discard.bits != 0 && !removes_test(draw.decision);
    ++decisions_[static_cast<int>(draw.decision)];
    decision_indices_[static_cast<int>(draw.decision)] += draw.indices;
    if (discards && draw.blended) {
        if (draw.zero_alpha == ZeroAlpha::kWritesDepthOrStencil) ++blended_depth_;
        if (draw.zero_alpha == ZeroAlpha::kBlendFactors) ++blended_factors_;
        ++blended_kept_[static_cast<int>(draw.decision)];
        blended_kept_indices_[static_cast<int>(draw.decision)] += draw.indices;
    }
    if (draw.cull_none) {
        ++cull_none_;
        cull_none_indices_ += draw.indices;
    }
    if (draw.blend_off) {
        ++blend_off_;
        blend_off_indices_ += draw.indices;
        blend_off_by_region_ += draw.blend_off_by_region;
    }
    const int pass = static_cast<int>(pass_type(draw.blended, discards));
    ++passes_[pass];
    if (last_pass_ >= 0 && pass != last_pass_) ++switches_;
    // Graphics Internals Guide line 303: a pass type that goes from Discard to Opaque or Translucent is a "Flush All",
    // a stall until the flushed pixels are shaded. Bit 0 of a pass type is "discards" (pass_type.h).
    if (last_pass_ >= 0 && (last_pass_ & 1) != 0 && (pass & 1) == 0) ++from_discard_;
    if (pass != last_pass_) order_.push_back(Run{static_cast<uint8_t>(pass), 0});
    ++order_.back().draws;
    last_pass_ = pass;
    if (draw.discard.bits & kAlphaTest) {
        if (!draw.discard.greater) ++other_test_;
        else if (draw.alpha_reference == 0) ++greater_zero_;
        else ++greater_;
    }
    if (draw.discard.bits & kAlphaKill) ++kills_;
    if (draw.discard.bits & kClipPlane) ++clips_;
    if (discards && !draw.blended && draw.depth_write) ++discard_depth_;
    if (draw.fragment_off) ++fragment_off_;
    if (draw.vertex_trimmed) {
        ++trimmed_;
        trimmed_vertices_ += draw.vertices;
    }
    const bool proven_region = draw.decision == AlphaDecision::kRemovedRegion;
    const bool proven_triangles = draw.decision == AlphaDecision::kRemovedTriangles;
    const bool kept_for_texture =
        draw.decision == AlphaDecision::kKeptTexture || draw.decision == AlphaDecision::kKeptRegion;
    if ((kept_for_texture || proven_region || proven_triangles) && draw.texture != nullptr) {
        Cutout& cutout = cutouts_[draw.texture];
        cutout.facts = draw;
        ++cutout.draws;
        cutout.region += proven_region;
        cutout.triangles += proven_triangles;
        cutout.indices += draw.indices;
        if (kept_for_texture) add_pair(cutout, draw);
    }
    auto shaded = std::find_if(shaded_.begin(), shaded_.end(), [&](const Shaded& pair) {
        return pair.vertex == draw.vertex_program && pair.pixel == draw.program;
    });
    if (shaded == shaded_.end()) shaded = shaded_.insert(shaded_.end(), Shaded{draw.vertex_program, draw.program});
    ++shaded->draws;
    shaded->vertices += draw.vertices;
    shaded->indices += draw.indices;
    if (discards) {
        auto kept = std::find_if(kept_.begin(), kept_.end(), [&](const Kept& pair) {
            return pair.vertex == draw.vertex_program && pair.pixel == draw.program &&
                   pair.decision == draw.decision && pair.blended == draw.blended;
        });
        if (kept == kept_.end())
            kept = kept_.insert(kept_.end(), Kept{draw.vertex_program, draw.program, draw.decision, draw.blended});
        ++kept->draws;
        kept->indices += draw.indices;
    }
    Program& program = programs_[draw.program];
    ++program.draws;
    program.indices += draw.indices;
    program.blended += draw.blended;
    program.discard = draw.discard.bits;
    program.noblur = draw.noblur;
}

void DrawCensus::add_pair(Cutout& cutout, const CensusDraw& draw) {
    ++cutout.kept_draws;
    cutout.kept_indices += draw.indices;
    for (Pair& pair : cutout.pairs) {
        if (pair.first.vertex_program != draw.vertex_program || pair.first.program != draw.program) continue;
        ++pair.draws;
        pair.indices += draw.indices;
        return;
    }
    cutout.pairs.push_back(Pair{draw, 1, draw.indices});
}

void DrawCensus::report_top(void (*log)(void* context, const char* line), void* context) const {
    const std::pair<const void* const, Cutout>* top = nullptr;
    for (const auto& entry : cutouts_)
        if (top == nullptr || entry.second.kept_indices > top->second.kept_indices) top = &entry;
    if (top == nullptr || top->second.kept_indices == 0) return;
    const Cutout& cutout = top->second;
    char line[400];
    std::snprintf(line, sizeof line,
                  "gxm census top texture %p (most indices kept for its alpha): %u draws %u indices, %u program pairs",
                  top->first, cutout.kept_draws, cutout.kept_indices, static_cast<unsigned>(cutout.pairs.size()));
    log(context, line);
    std::vector<Pair> pairs = cutout.pairs;
    std::sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) { return a.indices > b.indices; });
    for (const Pair& pair : pairs) {
        const CensusDraw& draw = pair.first;
        char coordinates[16] = "computed";
        if (draw.coordinate >= 0) std::snprintf(coordinates, sizeof coordinates, "ATTR%d", draw.coordinate);
        std::snprintf(line, sizeof line,
                      "gxm census   pair vs %016llx ps %016llx: %u draws %u indices; coordinates %s%s; keeps a %s %u/255; "
                      "scale %g %g",
                      static_cast<unsigned long long>(draw.vertex_program),
                      static_cast<unsigned long long>(draw.program), pair.draws, pair.indices, coordinates,
                      draw.plain ? "" : " (not sampled plainly)", draw.discard.compare, draw.alpha_reference,
                      draw.scale[0], draw.scale[1]);
        log(context, line);
        if (!draw.has_constants) continue;
        const float(&c)[2][4] = draw.constants;
        std::snprintf(line, sizeof line, "gxm census   pair constants: c98 %g %g %g %g; c99 %g %g %g %g", c[0][0],
                      c[0][1], c[0][2], c[0][3], c[1][0], c[1][1], c[1][2], c[1][3]);
        log(context, line);
    }
    const CensusDraw& first = pairs.front().first;
    if (!first.has_grid) {
        log(context, "gxm census   no alpha grid (not a 2D texture of BGRA8 or BC with its levels given)");
        return;
    }
    for (uint32_t row = 0; row < AlphaGrid::kCells; ++row) {
        int used = std::snprintf(line, sizeof line, "gxm census   grid row %2u:", row);
        for (uint32_t column = 0; column < AlphaGrid::kCells; ++column)
            used += std::snprintf(line + used, sizeof line - used, " %02x", first.grid.smallest[row][column]);
        log(context, line);
    }
}

namespace {
// What was decided about a draw's alpha test, in AlphaDecision's order.
const char* const kDecisionNames[] = {"no test", "removed proven", "removed blend", "removed region",
                                      "removed triangles", "kept by switch", "kept other discard", "kept no variant",
                                      "kept formula", "kept texture alpha", "kept region", "kept vertex alpha",
                                      "kept unkept vertex alpha", "kept factor", "draws nothing"};
static_assert(sizeof kDecisionNames / sizeof *kDecisionNames == static_cast<size_t>(AlphaDecision::kCount), "");
}  // namespace

// The runs of one pass type in the order drawn, kRunsALine a line: where a discard stands among the other draws is
// what the hidden-surface removal pays for (Graphics Internals Guide line 303).
void DrawCensus::report_order(void (*log)(void* context, const char* line), void* context) const {
    static const char kLetters[] = {'O', 'o', 'B', 'b'};   // PassType's order
    static_assert(sizeof kLetters == static_cast<size_t>(PassType::kCount), "a letter a pass type");
    for (size_t start = 0; start < order_.size(); start += kRunsALine) {
        char line[512];
        int used = std::snprintf(line, sizeof line, "%s",
                                 start == 0 ? "gxm census order (O opaque, o with discard, B blended, b with discard; "
                                              "draws a run):"
                                            : "gxm census order, continued:");
        for (size_t i = start; i < order_.size() && i < start + kRunsALine; ++i) {
            if (used >= static_cast<int>(sizeof line)) break;
            const Run& run = order_[i];
            used += std::snprintf(line + used, sizeof line - used, " %c%u", kLetters[run.pass], run.draws);
        }
        log(context, line);
    }
}

void DrawCensus::add_small(const SmallDraw& draw) {
    if (scenes_.empty()) return;
    Scene& scene = scenes_.back();
    ++scene.draws;
    if (scene.few.size() < kSmallScene) scene.few.push_back(draw);
}

void DrawCensus::report_scenes(void (*log)(void* context, const char* line), void* context) const {
    static const char* const kNames[] = {"opaque", "opaque with discard", "blended", "blended with discard"};
    // %u, not %zu: the Vita's printf does not take the z
    for (unsigned s = 0; s < scenes_.size(); ++s) {
        const Scene& scene = scenes_[s];
        char line[512];
        std::snprintf(line, sizeof line, "gxm census scene %u: %ux%u, %u draws", s, scene.width, scene.height,
                      scene.draws);
        log(context, line);
        if (scene.draws > kSmallScene) continue;
        for (unsigned i = 0; i < scene.few.size(); ++i) {
            const SmallDraw& draw = scene.few[i];
            int used = std::snprintf(line, sizeof line,
                                     "gxm census scene %u draw %u: vertex %016llx pixel %016llx%s%s, %s", s, i,
                                     static_cast<unsigned long long>(draw.vertex),
                                     static_cast<unsigned long long>(draw.pixel), draw.noblur ? " noblur" : "",
                                     draw.noscale ? " noscale" : "", kNames[static_cast<int>(draw.pass)]);
            if (draw.pass == PassType::kBlended || draw.pass == PassType::kBlendedDiscard)
                used += std::snprintf(line + used, sizeof line - used, " %u/%u", draw.source, draw.destination);
            used += std::snprintf(line + used, sizeof line - used, ", %u vertices, %u indices", draw.vertices,
                                  draw.indices);
            for (int unit = 0; unit < 4; ++unit)
                if (draw.width[unit] != 0)
                    used += std::snprintf(line + used, sizeof line - used, ", t%d %ux%u", unit, draw.width[unit],
                                          draw.height[unit]);
            if (draw.has_box)
                std::snprintf(line + used, sizeof line - used, ", x %.1f to %.1f, y %.1f to %.1f",
                              static_cast<double>(draw.box[0]), static_cast<double>(draw.box[2]),
                              static_cast<double>(draw.box[1]), static_cast<double>(draw.box[3]));
            log(context, line);
        }
    }
}

// The pairs that keep a test, the one with the most indices first; ties by the hashes and the decision, so that the
// order is fixed.
void DrawCensus::report_kept(void (*log)(void* context, const char* line), void* context) {
    std::sort(kept_.begin(), kept_.end(), [](const Kept& a, const Kept& b) {
        if (a.indices != b.indices) return a.indices > b.indices;
        if (a.vertex != b.vertex) return a.vertex < b.vertex;
        if (a.pixel != b.pixel) return a.pixel < b.pixel;
        return a.decision != b.decision ? a.decision < b.decision : a.blended < b.blended;
    });
    for (size_t i = 0; i < kept_.size() && i < kKeptListed; ++i) {
        const Kept& pair = kept_[i];
        char line[512];
        std::snprintf(line, sizeof line,
                      "gxm census kept pair vertex %016llx pixel %016llx: %u draws, %u indices, %s, %s",
                      static_cast<unsigned long long>(pair.vertex), static_cast<unsigned long long>(pair.pixel),
                      pair.draws, pair.indices, kDecisionNames[static_cast<int>(pair.decision)],
                      pair.blended ? "blended" : "opaque");
        log(context, line);
    }
}

void DrawCensus::report(void (*log)(void* context, const char* line), void* context, uint32_t frame) {
    // a frame of nothing but draws left out is reported too
    if (log != nullptr && (draws_ != 0 || decisions_[static_cast<int>(AlphaDecision::kDrawsNothing)] != 0)) {
        char line[640];
        std::snprintf(line, sizeof line,
                      "gxm census of frame %u: %u draws: opaque %u, opaque with discard %u, blended %u, blended with "
                      "discard %u; blending turned off %u/%u indices (%u by region); no culling %u/%u indices; pass type changes %u (%u from a discard); alpha test a>0 %u, a>ref %u, other %u; alpha kill %u, clip %u; "
                      "opaque discard writing depth %u; fragment program off %u; vertex outputs trimmed %u draws, %u vertices",
                      frame, draws_, passes_[0], passes_[1], passes_[2], passes_[3], blend_off_, blend_off_indices_,
                      blend_off_by_region_, cull_none_, cull_none_indices_, switches_, from_discard_, greater_zero_,
                      greater_, other_test_, kills_, clips_, discard_depth_, fragment_off_, trimmed_,
                      trimmed_vertices_);
        log(context, line);
        // "name draws/indices" of what was decided for the draws
        // each texture that keeps a test, once, the busiest first
        std::vector<std::pair<const void*, Cutout>> cutouts(cutouts_.begin(), cutouts_.end());
        std::sort(cutouts.begin(), cutouts.end(), [](const auto& a, const auto& b) { return a.second.indices > b.second.indices; });
        for (const auto& [texture, cutout] : cutouts) {
            if (!logged_.insert(texture).second) continue;
            const CensusDraw& t = cutout.facts;
            std::snprintf(line, sizeof line,
                          "gxm census texture %p: format %u %ux%u levels %u; alpha 0 texels level 0 %u/%u (%.2f%%), "
                          "other levels %u/%u; unit %u wrap %u/%u; %u draws %u indices, %u proven by region, "
                          "%u by triangles",
                          texture, t.format, t.width, t.height, t.levels, t.zero_first, t.texels_first,
                          t.texels_first != 0 ? 100.0 * t.zero_first / t.texels_first : 0.0, t.zero_rest, t.texels_rest,
                          t.unit, t.address_u, t.address_v, cutout.draws, cutout.indices, cutout.region,
                          cutout.triangles);
            log(context, line);
        }
        const char* const* names = kDecisionNames;
        int used = std::snprintf(line, sizeof line, "gxm census alpha test (draws/indices):");
        for (int i = 0; i < static_cast<int>(AlphaDecision::kCount); ++i) {
            if (decisions_[i] == 0 || used >= static_cast<int>(sizeof line)) continue;
            used += std::snprintf(line + used, sizeof line - used, " %s %u/%u,", names[i], decisions_[i],
                                  decision_indices_[i]);
        }
        if (used < static_cast<int>(sizeof line))
            std::snprintf(line + used, sizeof line - used,
                          " blended and kept: depth write %u, blend factors %u; triangle cells held by %u geometries, "
                          "%u bytes",
                          blended_depth_, blended_factors_, cells_geometries_, cells_bytes_);
        log(context, line);
        if (blended_depth_ + blended_factors_ != 0) {
            used = std::snprintf(line, sizeof line, "gxm census blended draws that keep the test (draws/indices):");
            const char* separator = " ";
            for (int i = 0; i < static_cast<int>(AlphaDecision::kCount); ++i) {
                if (blended_kept_[i] == 0 || used >= static_cast<int>(sizeof line)) continue;
                used += std::snprintf(line + used, sizeof line - used, "%s%s %u/%u", separator, names[i],
                                      blended_kept_[i], blended_kept_indices_[i]);
                separator = ", ";
            }
            log(context, line);
        }
        report_order(log, context);
        report_scenes(log, context);
        std::vector<std::pair<uint64_t, Program>> top(programs_.begin(), programs_.end());
        std::sort(top.begin(), top.end(), [](const auto& a, const auto& b) {
            return a.second.draws != b.second.draws ? a.second.draws > b.second.draws : a.first < b.first;
        });
        for (size_t i = 0; i < top.size() && i < 10; ++i) {
            const Program& p = top[i].second;
            std::snprintf(line, sizeof line,
                          "gxm census program %016llx%s: %u draws (%u blended), %u indices, discard bits %u",
                          static_cast<unsigned long long>(top[i].first), p.noblur ? " noblur" : "", p.draws, p.blended,
                          p.indices, p.discard);
            log(context, line);
        }
        // the pairs that shade the most vertices; ties by indices, then by the hashes, so that the order is fixed
        std::sort(shaded_.begin(), shaded_.end(), [](const Shaded& a, const Shaded& b) {
            if (a.vertices != b.vertices) return a.vertices > b.vertices;
            if (a.indices != b.indices) return a.indices > b.indices;
            return a.vertex != b.vertex ? a.vertex < b.vertex : a.pixel < b.pixel;
        });
        for (size_t i = 0; i < shaded_.size() && i < kPairsListed; ++i) {
            const Shaded& pair = shaded_[i];
            std::snprintf(line, sizeof line,
                          "gxm census pair vertex %016llx pixel %016llx: %u draws, %u vertices, %u indices",
                          static_cast<unsigned long long>(pair.vertex), static_cast<unsigned long long>(pair.pixel),
                          pair.draws, pair.vertices, pair.indices);
            log(context, line);
        }
        report_kept(log, context);
        report_top(log, context);
    }
    DrawCensus next;
    next.logged_ = std::move(logged_);
    *this = std::move(next);
}

}  // namespace jet2::gxm
