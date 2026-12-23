// What one frame's draws cost the hidden-surface removal: which programs can discard and why, which draws blend, how
// often the pass type changes, and the programs used most. Taken for one frame every few seconds and written as log
// lines. A program that can discard keeps the GPU from rejecting hidden fragments before they are shaded (Graphics
// Internals Guide 11: order opaque, then punch-through, then translucent), so these are the draws to look at first.
#pragma once

#include <cstdint>
#include <string_view>
#include <unordered_map>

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
};
DiscardFacts discard_facts(std::string_view hlsl);

struct CensusDraw {
    uint64_t program = 0;   // the source's hash
    DiscardFacts discard;
    bool noblur = false, blended = false, depth_write = false;
    uint32_t alpha_reference = 0;   // meaningful with an alpha test
    uint32_t indices = 0;
};

class DrawCensus {
public:
    void add(const CensusDraw& draw);
    // Writes the lines and starts again.
    void report(void (*log)(void* context, const char* line), void* context, uint32_t frame);

private:
    struct Program {
        uint32_t draws = 0, indices = 0, blended = 0;
        uint8_t discard = 0;
        bool noblur = false;
    };
    std::unordered_map<uint64_t, Program> programs_;
    uint32_t draws_ = 0, passes_[4] = {}, switches_ = 0;
    int last_pass_ = -1;
    // of the draws with an alpha test: keeping a > 0, a > r, another comparison; then alpha kill and clip planes
    uint32_t greater_zero_ = 0, greater_ = 0, other_test_ = 0, kills_ = 0, clips_ = 0;
    uint32_t discard_depth_ = 0;   // discarding, not blended, writing depth: the ones that stop the ISP
};

}  // namespace jet2::gxm
