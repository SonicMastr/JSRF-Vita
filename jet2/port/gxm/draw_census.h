// What one frame's draws cost the hidden-surface removal: which programs can discard and why, which draws blend, how
// often the pass type changes, and the programs used most. Taken for one frame every few seconds and written as log
// lines. A program that can discard keeps the GPU from rejecting hidden fragments before they are shaded (Graphics
// Internals Guide 11: order opaque, then punch-through, then translucent), so these are the draws to look at first.
#pragma once

#include <cstdint>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "alpha.h"
#include "pass_type.h"
#include "region.h"

namespace jet2::gxm {

// Why a pixel program can discard, read off its HLSL (Jet2's shaders.cpp writes each as one fixed statement).
enum DiscardBit : uint8_t {
    kAlphaTest = 1,   // `int a = ...; if (!(a OP r)) discard;`
    kAlphaKill = 2,   // `if (tN.a == 0) discard;`
    kClipPlane = 4,   // `clip(...)`
};
struct DiscardFacts {
    uint8_t bits = 0;
    bool greater = false;   // the alpha test keeps a > r, the usual one
    char compare[3] = {};   // the alpha test's comparison, ">" or ">="
};
DiscardFacts discard_facts(std::string_view hlsl);

struct CensusDraw {
    uint64_t program = 0;   // the source's hash
    DiscardFacts discard;
    bool noblur = false, blended = false, depth_write = false;
    bool blend_off = false;         // blended by the game, drawn without
    bool blend_off_by_region = false;   // of those, proven only by the region the draw reads (region.h)
    bool cull_none = false;         // both faces go to the tiler
    bool fragment_off = false;      // drawn without its fragment program (state.h set_fragment_off)
    bool vertex_trimmed = false;    // its vertex program writes only what the pixel program reads (programs.h)
    uint32_t alpha_reference = 0;   // meaningful with an alpha test
    uint32_t indices = 0;
    uint32_t vertices = 0;          // the vertices its vertex program shades
    AlphaDecision decision = AlphaDecision::kNoTest;
    ZeroAlpha zero_alpha = ZeroAlpha::kBlendFactors;
    // the texture that keeps the test (kKeptTexture): its identity and what the upload counted
    const void* texture = nullptr;
    uint32_t width = 0, height = 0, levels = 0, format = 0;
    uint32_t unit = 0, address_u = 0, address_v = 0;   // its stage and gpu::ADDRESS_* there
    uint32_t zero_first = 0, texels_first = 0, zero_rest = 0, texels_rest = 0;
    // of the vertex program and that texture's unit, for the report of the texture that keeps the most
    uint64_t vertex_program = 0;
    int coordinate = -1;          // the attribute coordinate set `unit` is handed through from; -1: computed
    bool plain = false;           // the texture is read at that set as it is, times textureScale (alpha.h)
    float scale[2] = {};          // textureScale[unit].xy
    bool has_constants = false;
    float constants[2][4] = {};   // the vertex constants c[98] and c[99]
    bool has_grid = false;
    AlphaGrid grid{};             // the texture's smallest alpha in 16x16 cells (region.h)
};

// One draw of a scene that has few of them: a display scene of a boost is two dozen quads, and which of them cover the
// screen with what decides its cost.
struct SmallDraw {
    uint64_t vertex = 0, pixel = 0;   // the sources' hashes
    PassType pass = PassType::kOpaque;
    bool noblur = false, noscale = false;
    uint32_t indices = 0, vertices = 0;
    uint32_t width[4] = {}, height[4] = {};   // of the textures its pixel program reads; 0: none
    uint8_t source = 0, destination = 0;      // the blend factors (gpu::State)
    bool has_box = false;   // its vertices were sent with it
    float box[4] = {};      // of their positions: least x and y, greatest x and y, as the game gave them
};

// JET2_GXM_CENSUS=<seconds>: one frame in so many seconds is counted and described in the log. 0, the default: none is,
// since the counts cost the frame, and each texture's creation a look at every texel for zero_first and zero_rest
// (scans.cpp).
uint32_t census_seconds();
inline bool census_wanted() { return census_seconds() != 0; }

class DrawCensus {
public:
    void add(const CensusDraw& draw);
    // Draws left out because they draw nothing (AlphaDecision::kDrawsNothing): in the alpha test line's count of that
    // decision, and in no other total.
    void left_out(uint32_t draws, uint32_t indices) {
        decisions_[static_cast<int>(AlphaDecision::kDrawsNothing)] += draws;
        decision_indices_[static_cast<int>(AlphaDecision::kDrawsNothing)] += indices;
    }
    // A scene of this size began: the draws up to the next are its own.
    void scene_began(uint32_t width, uint32_t height) { scenes_.push_back(Scene{width, height, 0, {}}); }
    void add_small(const SmallDraw& draw);
    // How many kept geometries hold triangle cells (region.h) now, and the bytes of all their cells, for the report.
    void set_cells_held(uint32_t geometries, uint32_t bytes) {
        cells_geometries_ = geometries;
        cells_bytes_ = bytes;
    }
    // Writes the lines and starts again.
    void report(void (*log)(void* context, const char* line), void* context, uint32_t frame);

private:
    // Every draw of a scene of at most kSmallScene draws is written, and only the size of a scene of more.
    static constexpr uint32_t kSmallScene = 40;
    struct Scene {
        uint32_t width, height, draws;
        std::vector<SmallDraw> few;   // the first kSmallScene
    };
    std::vector<Scene> scenes_;
    void report_scenes(void (*log)(void* context, const char* line), void* context) const;
    struct Program {
        uint32_t draws = 0, indices = 0, blended = 0;
        uint8_t discard = 0;
        bool noblur = false;
    };
    std::unordered_map<uint64_t, Program> programs_;
    // The draws of each (vertex program, pixel program): the vertex program's outputs that the pixel program does not
    // read are shaded and stored for nothing, so the pairs with the most vertices say where trimming them would pay.
    struct Shaded {
        uint64_t vertex = 0, pixel = 0;
        uint32_t draws = 0, vertices = 0, indices = 0;
    };
    static constexpr size_t kPairsListed = 8;
    std::vector<Shaded> shaded_;   // a frame has a few dozen pairs: a linear search
    // The pairs whose draws keep a test, by what keeps it: where a further proof would pay.
    struct Kept {
        uint64_t vertex = 0, pixel = 0;
        AlphaDecision decision = AlphaDecision::kNoTest;
        bool blended = false;
        uint32_t draws = 0, indices = 0;
    };
    static constexpr size_t kKeptListed = 12;
    std::vector<Kept> kept_;
    void report_kept(void (*log)(void* context, const char* line), void* context);
    struct Pair {
        CensusDraw first;   // one of the pair's draws
        uint32_t draws = 0, indices = 0;
    };
    struct Cutout {
        CensusDraw facts;
        uint32_t draws = 0, indices = 0, region = 0, triangles = 0;
        uint32_t kept_draws = 0, kept_indices = 0;   // of those, the ones drawn with their alpha test
        std::vector<Pair> pairs;                     // those by (vertex program, pixel program)
    };
    static void add_pair(Cutout& cutout, const CensusDraw& draw);
    // The texture with the most indices kept for its alpha: its program pairs and its alpha grid.
    void report_top(void (*log)(void* context, const char* line), void* context) const;
    std::unordered_map<const void*, Cutout> cutouts_;
    std::unordered_set<const void*> logged_;   // textures already described
    uint32_t draws_ = 0, passes_[4] = {}, switches_ = 0;
    uint32_t from_discard_ = 0;   // of the switches: from a pass type that discards to one that does not
    // The frame's draws in order: a run is consecutive draws of one pass type.
    struct Run {
        uint8_t pass = 0;
        uint32_t draws = 0;
    };
    std::vector<Run> order_;
    static constexpr size_t kRunsALine = 40;
    void report_order(void (*log)(void* context, const char* line), void* context) const;
    // what was decided for the blended draws that keep a test (the dear ones: device-results, gxm-m30d by pass type)
    uint32_t blended_kept_[static_cast<int>(AlphaDecision::kCount)] = {};
    uint32_t blended_kept_indices_[static_cast<int>(AlphaDecision::kCount)] = {};
    int last_pass_ = -1;
    uint32_t decisions_[static_cast<int>(AlphaDecision::kCount)] = {};
    uint32_t decision_indices_[static_cast<int>(AlphaDecision::kCount)] = {};
    uint32_t blended_depth_ = 0, blended_factors_ = 0;   // blended draws kept by rule 1 that rule 2 did not cover
    // of the draws with an alpha test: keeping a > 0, a > r, another comparison; then alpha kill and clip planes
    uint32_t greater_zero_ = 0, greater_ = 0, other_test_ = 0, kills_ = 0, clips_ = 0;
    uint32_t blend_off_ = 0, blend_off_indices_ = 0, blend_off_by_region_ = 0;
    uint32_t cull_none_ = 0, cull_none_indices_ = 0;
    uint32_t discard_depth_ = 0;   // discarding, not blended, writing depth: the ones that stop the ISP
    uint32_t fragment_off_ = 0;    // drawn without a fragment program
    uint32_t trimmed_ = 0, trimmed_vertices_ = 0;   // drawn with a trimmed vertex program
    uint32_t cells_geometries_ = 0, cells_bytes_ = 0;   // set_cells_held
};

}  // namespace jet2::gxm
