// Shim tests of plan Task 40 (spec M17-D5a): the draw emitter draws the vertex and index runs where a frame arena holds
// them, when the recording's arena is a block create_device mapped, and copies them into the frame slot otherwise. The
// shim checks that every vertex stream and index pointer a draw names lies in mapped memory (gxm_shim_gxm.cpp draw()).
#include <cstring>

#include "draw_fixture.h"
#include "gxm/m17/vita/draw_vita.h"
#include "gxm_shim.h"
#include "gxm_test.h"

using namespace rhi;
using namespace rhi::gxm::m17;
using namespace rhi::gxm::m17::vita;
using namespace t30;
namespace vita = rhi::gxm::m17::vita;

namespace {

const uint8_t* pointer_arg(const GxmCall& call, size_t arg) {
    return reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(call.args[arg]));
}

void run_ok(Rig& rig, const FrameList& frame) {
    std::string err;
    require(rig.run(frame, err), "frame failed: " + err);
}

// Whether [p, p + bytes) lies inside one of the device's frame slots.
bool in_slots(const vita::Device& device, const uint8_t* p, size_t bytes) {
    for (const vita::Span& slot : device.frame_slots) {
        const uint8_t* base = static_cast<const uint8_t*>(slot.base);
        if (p >= base && p + bytes <= base + slot.bytes) return true;
    }
    return false;
}

// One non-indexed draw of vertices [5, 11) of 12, and one indexed draw of 6 indices (the first 2 skipped) over 8
// vertices.
void two_draws(FrameList& fr) {
    DrawCall plain = fixed_draw(fr, 12);
    plain.first = 5;
    plain.count = 6;
    fr.draw(plain);
    DrawCall indexed = fixed_draw(fr, 8);
    const uint16_t indices[] = {7, 7, 0, 1, 2, 3, 4, 5};
    indexed.indices = fr.append(indices, sizeof indices);
    indexed.first = 2;
    indexed.count = 6;
    fr.draw(indexed);
}

}  // namespace

GXM_TEST("runs in a mapped frame arena are drawn in place: the stream base and the index pointer are the arena's") {
    shim_reset();
    Rig rig;
    const ArenaBlock block = rig.f.add_frame_arena(1u << 20);
    const FrameList frame = make_frame(two_draws, &block);
    require(frame.arena().data() == block.data && !frame.outgrew_block(), "the frame recorded into the block");
    rig.expect(frame);
    std::string err;
    require(rig.start(err), err);
    const size_t start = shim_calls().size();
    run_ok(rig, frame);

    const DrawCall& plain = frame.draws()[0];
    const DrawCall& indexed = frame.draws()[1];
    const uint8_t* arena = frame.arena().data();
    const std::vector<GxmCall> streams = calls_named("sceGxmSetVertexStream", start);
    std::vector<const uint8_t*> stream0;
    for (const GxmCall& call : streams)
        if (call.args[1] == 0) stream0.push_back(pointer_arg(call, 2));
    require(stream0.size() == 2, "stream 0 set for each draw");
    require(stream0[0] == arena + plain.vertices.offset + 5 * 24, "stream base = the run + first x stride, in the arena");
    require(stream0[1] == arena + indexed.vertices.offset, "the indexed draw's run, in the arena");
    const std::vector<GxmCall> draws = calls_named("sceGxmDraw", start);
    require(draws.size() == 2, "two draws");
    require(pointer_arg(draws[0], 3) == rig.f.device.sequential_indices.base, "the non-indexed draw reads 0, 1, 2 ...");
    require(pointer_arg(draws[1], 3) == arena + indexed.indices.offset + 2 * 2 && draws[1].args[4] == 6,
            "the index pointer is the run's, from its first index, in the arena");
    require(!in_slots(rig.f.device, stream0[0], 24) && !in_slots(rig.f.device, pointer_arg(draws[1], 3), 12),
            "no run went into a slot");
    require(rig.emitter->runs_in_place() == 3, "two vertex runs and one index run in place");
    require(rig.f.stats.arena_runs_in_place == 3 && rig.f.stats.arena_runs_copied == 0, "counted");
    require_clean();   // the shim found every stream and index pointer in mapped memory
}

GXM_TEST("the same draws from a heap arena, or from a block nobody mapped, are copied into the frame slot") {
    for (const bool unmapped_block : {false, true}) {
        shim_reset();
        Rig rig;
        // A block of uncached user memory that is not one of the device's frame arenas: the GPU cannot read it.
        vita::Span stray;
        ArenaBlock block;
        if (unmapped_block) {
            stray = rig.f.allocate("stray", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, 1u << 20, false);
            block = ArenaBlock{static_cast<uint8_t*>(stray.base), (1u << 20) - 4096, 4096};
        }
        const FrameList frame = make_frame(two_draws, unmapped_block ? &block : nullptr);
        rig.expect(frame);
        std::string err;
        require(rig.start(err), err);
        const size_t start = shim_calls().size();
        run_ok(rig, frame);
        const std::vector<GxmCall> draws = calls_named("sceGxmDraw", start);
        require(draws.size() == 2, "two draws");
        require(in_slots(rig.f.device, pointer_arg(draws[1], 3), 12), "the index run was copied into the slot");
        for (const GxmCall& call : calls_named("sceGxmSetVertexStream", start))
            if (call.args[1] == 0) require(in_slots(rig.f.device, pointer_arg(call, 2), 24), "each vertex run too");
        require(rig.emitter->runs_in_place() == 0, "nothing in place");
        require(rig.f.stats.arena_runs_in_place == 0 && rig.f.stats.arena_runs_copied == 3, "three runs copied");
        require_clean();
    }
}

GXM_TEST("a frame that outgrew its block takes the slot path") {
    shim_reset();
    Rig rig;
    const ArenaBlock block = rig.f.add_frame_arena(8192);   // an arena of 4,096 bytes
    const FrameList frame = make_frame(
        [](FrameList& fr) {
            for (int i = 0; i < 30; ++i) fr.draw(fixed_draw(fr, 9));   // 30 x 216 bytes: more than the block
        },
        &block);
    require(frame.outgrew_block(), "the frame spilled to the heap");
    rig.expect(frame);
    std::string err;
    require(rig.start(err), err);
    const size_t start = shim_calls().size();
    run_ok(rig, frame);
    for (const GxmCall& call : calls_named("sceGxmSetVertexStream", start))
        if (call.args[1] == 0) require(in_slots(rig.f.device, pointer_arg(call, 2), 24), "every run from the slot");
    require(rig.emitter->runs_in_place() == 0 && rig.f.stats.arena_runs_copied == 30, "all thirty copied");
    require_clean();
}

GXM_TEST("an undecided FVL draw in place is decided as VertexBoundsScan::bounded decides its run, bounded and strict") {
    // K1 proved an undecided draw while copying it; in place the run is scanned where it is (spec M17-D5a), with the
    // same verdict: bounded exactly when every float lane of every vertex of the run is within 2^24.
    const auto snapshot = nv2a_snapshot(true);
    const auto fill = [&](bool wild) {
        return [=](FrameList& fr) {
            DrawCall draw;
            draw.program.vertex = VertexMode::Nv2a;
            draw.layout.stride = 32;
            draw.layout.count = 2;
            draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float4, 0};
            draw.layout.attributes[1] = {AttribSlot::Normal, AttribType::Float4, 16};
            float vertices[4][8];
            for (int v = 0; v < 4; ++v)
                for (int lane = 0; lane < 8; ++lane) vertices[v][lane] = float(v * 8 + lane) * 0.5f - 7.0f;
            if (wild) vertices[3][1] = 1.0e30f;
            draw.vertices = fr.append(vertices, sizeof vertices);
            draw.count = 4;
            draw.prim = Prim::TriangleStrip;
            float constants[192][4] = {};
            std::string reason;
            draw.vertex_data = VertexDrawData::create_deferred(snapshot, constants, 640, 480, 1.0f, reason, 1);
            require(bool(draw.vertex_data), reason);
            fr.draw(draw);
        };
    };
    for (const bool wild : {false, true}) {
        shim_reset();
        Rig rig;
        const ArenaBlock block = rig.f.add_frame_arena(1u << 20);
        rig.expect(make_frame(fill(false)));
        rig.expect(make_frame(fill(true)));
        std::string err;
        require(rig.start(err), err);
        const FrameList frame = make_frame(fill(wild), &block);
        const DrawCall& draw = frame.draws()[0];
        require(draw.vertex_data->lowering_pending(), "the draw arrives undecided");
        const size_t start = shim_calls().size();
        run_ok(rig, frame);
        require(!draw.vertex_data->lowering_pending(), "the draw decided its lowering");
        const uint8_t* run = frame.arena().data() + draw.vertices.offset;
        const uint8_t* stream = nullptr;
        for (const GxmCall& call : calls_named("sceGxmSetVertexStream", start))
            if (call.args[1] == 0) stream = pointer_arg(call, 2);
        require(stream == run, "drawn in place");
        const bool scan = VertexBoundsScan(draw.layout).bounded(run, draw.vertices.size / draw.layout.stride);
        require(scan == !wild, "the run is bounded exactly when it has no wild value");
        require((&draw.vertex_data->lowering() == snapshot->bounded_lowering()) == scan, "the lowering follows the scan");
        require(rig.f.stats.bank_misses == 0, "no miss");
        require_clean();
    }
}
