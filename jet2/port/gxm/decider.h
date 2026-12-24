// What the device decides about a draw from objects the render thread does not see: whether its alpha test can go
// (alpha.h, region.h), whether it can be drawn without blending, and whether every fragment fails the test, so that it
// is left out. The device thread writes a draw's record with everything else (encode.h) and the constants the decisions
// read (records.h PixelFacts, VertexAlphaFacts); complete() fills the decisions into that record, in place, before the
// render thread may read it. The same code does it in both layouts (M33a): with JET2_GXM_ENCODE=inline the device
// thread calls it as it records, with =thread the encode thread calls it on each record in turn (ring.h's stage).
//
// What complete() reads of the textures' and geometry's alpha facts is its own from the moment a record names the
// object: a texture's min_alpha and grid, a geometry's smallest and largest w, boxes, cells and region memos. The device
// thread writes them only before the first record that names the object (a scan at its creation), and afterwards they
// change through records (Copy, Scanned), so that they change in the order of the draws.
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

    // The record the device thread wrote, completed in place. Draw: the decisions, or left_out, and the ranges of its
    // runs. Copy: the alpha facts
    // of the target written over. EndFrame: the draws left out this frame. Scanned: what the scan found, into the
    // object. Every other record is left as it is.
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

// The encode thread's loop: completes each record the producer published, in turn, until `stop` is set and the ring's
// stage is woken (ring.h wake_stage) with nothing left.
void decide_on_stage(Ring& ring, Decider& decider, const std::atomic<bool>& stop);

}  // namespace jet2::gxm
