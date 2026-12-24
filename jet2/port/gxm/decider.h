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

#include "alpha.h"
#include "records.h"

namespace jet2::gxm {

class Decider final : public RecordCompleter {
public:
    struct Options {
        bool keep_alpha_test = false;            // JET2_GXM_DISCARD=keep
        bool record_left_out = false;            // JET2_GXM_DISCARD=check: draws that draw nothing are played too
        BlendedTest blended_test = BlendedTest::kRules;
        RunTester* runs = nullptr;               // of JET2_GXM_RUNS, or null (run_pass.h)
    };
    explicit Decider(const Options& options) : options_(options) {}

    // The record the Recorder wrote, completed in place. Draw: the decisions, or left_out, and the ranges of its runs.
    // Copy: the alpha facts of the target written over. EndFrame: the draws left out this frame. Every other record is
    // left as it is.
    void complete(RecordHeader* record) override;

    // The draws left out so far, for the device's counters (any thread).
    uint32_t left_out_draws() const { return left_out_total_.load(std::memory_order_relaxed); }

private:
    void draw(DrawRecord& record);

    const Options options_;
    DrawParts parts_;            // as the records before the last left them (records.h)
    PixelFacts pixel_{};         // of the pixel constants' block the draws now read
    uint32_t left_out_draws_ = 0, left_out_indices_ = 0;   // of this frame
    std::atomic<uint32_t> left_out_total_{0};   // 32 bits: an 8-byte atomic needs a library here
};

}  // namespace jet2::gxm
