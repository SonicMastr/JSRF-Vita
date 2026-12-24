// What the device decides about a draw from objects the render thread does not see: whether its alpha test can go
// (alpha.h, region.h), whether it can be drawn without blending, and whether every fragment fails the test, so that it
// is left out. The Recorder writes a draw's record with everything else (encode.h) and the constants the decisions read
// (records.h PixelFacts, VertexAlphaFacts); complete() fills the decisions into that record, in place, before the render
// thread may read it. It runs on the thread that records: the encode thread, or the device layer's without one
// (backend.h).
//
// What complete() reads of the textures' and geometry's alpha facts is the recording thread's from the moment a record
// names the object: a texture's min_alpha and grid, a geometry's smallest and largest w, boxes, cells and region memos.
// The device layer's thread writes them only before the first record that names the object (a scan at its creation),
// and afterwards they change in the order of the draws: through a Copy's record, and through a scan's result (backend.h
// ScanResult).
#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "alpha.h"
#include "decider_memo.h"
#include "records.h"

namespace jet2::gxm {

// What the kept answers do (decider_memo.h), since the start; filled with Options::count or check only.
struct DecisionCounts {
    uint32_t kept = 0;           // draws of kept geometry
    uint32_t same_as_last = 0;   // of those, the inputs of the mesh's draw before (count)
    uint32_t answered = 0;       // the mesh had an answer for the inputs
    uint32_t bordered = 0;       // not kept: a border sampler
    uint32_t differing = 0;      // check: the kept answer was not the decisions'
    // meshes drawn in a frame with 1, 2, 3 or 4, and 5 or more different inputs, summed over the frames (count)
    uint32_t meshes[4] = {};
};
// The lines of a second's counts for the log: the means a frame of JET2_M49_COUNT=1, and the check's totals.
std::string counts_line(const DecisionCounts& now, const DecisionCounts& before, uint64_t frames);
std::string check_line(const DecisionCounts& now);

class Decider final : public RecordCompleter {
public:
    struct Options {
        bool keep_alpha_test = false;            // JET2_GXM_DISCARD=keep
        bool record_left_out = false;            // JET2_GXM_DISCARD=check: draws that draw nothing are played too
        BlendedTest blended_test = BlendedTest::kRules;
        bool count = false;                      // JET2_M49_COUNT=1
        bool check = false;                      // JET2_GXM_DECIDER=check: every draw both ways
    };
    explicit Decider(const Options& options);

    // The record the Recorder wrote, completed in place. Draw: the decisions, or left_out.
    // Copy: the alpha facts of the target written over. EndFrame: the draws left out this frame. Every other record is
    // left as it is.
    void complete(RecordHeader* record) override;

    // The draws left out so far, for the device's counters (any thread).
    uint32_t left_out_draws() const { return left_out_total_.load(std::memory_order_relaxed); }

    // While the recording thread is idle (as the recorder's counts).
    const DecisionCounts& counts() const { return counts_; }

private:
    void draw(DrawRecord& record);
    DecisionAnswer decide(const DrawRecord& record, const DrawFound& found) const;
    void give(DrawRecord& record, DecisionAnswer answer);
    void take_pixel_facts(const uint8_t* at);
    // The inputs of the draw's decisions; false where the answer is not to be kept.
    bool make_key(const DrawRecord& record, const DrawFound& found, DecisionKey& key) const;
    // The same as draw() for a draw with a key, counting and checking.
    DecisionAnswer examined(const DrawRecord& record, const DrawFound& found, DecisionMemo& memo,
                            const DecisionKey& key, bool keep_answers);
    void count_inputs(const gpu::Geometry* geometry, const DecisionKey& key);
    void count_frame();

    const Options options_;
    const uint32_t option_flags_;   // the options' part of DecisionKey::flags
    DrawParts parts_;            // as the records before the last left them (records.h)
    PixelFacts pixel_{};         // of the pixel constants' block the draws now read
    uint32_t pixel_number_ = 0;  // its number (decider_memo.h): the same block seen again has the same one
    struct KnownFacts {
        PixelFacts facts;
        uint32_t number;         // 0: empty
    };
    KnownFacts known_facts_[8] = {};   // the last blocks; a frame reads one or two
    uint32_t next_known_ = 0;
    uint32_t left_out_draws_ = 0, left_out_indices_ = 0;   // of this frame
    std::atomic<uint32_t> left_out_total_{0};   // 32 bits: an 8-byte atomic needs a library here

    DecisionCounts counts_;
    // With Options::count: the inputs each mesh was last drawn with, and those of this frame.
    struct Seen {
        DecisionKey last{};
        std::vector<DecisionKey> inputs;
        uint32_t frame = 0;
    };
    std::unordered_map<const gpu::Geometry*, Seen> seen_;
    std::vector<const gpu::Geometry*> drawn_;   // the meshes of this frame
    uint32_t frame_ = 1;
};

}  // namespace jet2::gxm
