// Resident vertex buffers (spec M18-D4.11): a draw names a quiet stream-0 vertex buffer where it lies instead of
// copying it, and a Lock or a release of a buffer that recordings name first stops them reading it: the draws of the
// current frame are frozen onto a copy, and the frames before are waited for until the frame queue recycles them.
#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "d3d_fixture.h"
#include "device.h"
#include "frame_builder.h"
#include "frame_record.h"
#include "guest_ptr.h"

using namespace xd3d8;

namespace {

// FVF 0x042 (XYZ | DIFFUSE), 16 bytes.
struct ColorVertex {
    float x, y, z;
    uint32_t diffuse;
};

// --d3d-resident for one test (CreateDevice reads it), off again afterwards.
struct ResidentScope {
    explicit ResidentScope(bool on) { set_resident_vertices(on); }
    ~ResidentScope() { set_resident_vertices(false); }
};

// A vertex buffer of `count` vertices, vertex k at (k, 0, 0) with diffuse `colour`, bound as stream 0 with FVF 0x042.
D3DVertexBuffer* bind_buffer(uint32_t count, uint32_t colour) {
    D3DVertexBuffer* vb = nullptr;
    REQUIRE(D3DDevice_CreateVertexBuffer(count * sizeof(ColorVertex), 0, 0, 0, out(vb)) == kS_OK);
    BYTE* p = nullptr;
    D3DVertexBuffer_Lock(gp(vb), 0, count * sizeof(ColorVertex), out(p), 0);
    for (uint32_t k = 0; k < count; ++k) {
        const ColorVertex v{float(k), 0, 0, colour};
        std::memcpy(p + k * sizeof v, &v, sizeof v);
    }
    D3DDevice_SetStreamSource(0, gp(vb), sizeof(ColorVertex));
    D3DDevice_SetVertexShader(0x042);
    return vb;
}

const uint8_t* buffer_bytes(D3DVertexBuffer* vb) {
    return detail::guest_ptr<uint8_t>(vb->Data);
}

// Writes every vertex's diffuse to `colour` through a Lock, as the game rewrites a buffer.
void rewrite(D3DVertexBuffer* vb, uint32_t count, uint32_t colour) {
    BYTE* p = nullptr;
    D3DVertexBuffer_Lock(gp(vb), 0, count * sizeof(ColorVertex), out(p), 0);
    for (uint32_t k = 0; k < count; ++k) std::memcpy(p + k * sizeof(ColorVertex) + 12, &colour, 4);
}

uint32_t diffuse_of(const rhi::FrameList& frame, const rhi::DrawCall& draw, uint32_t vertex) {
    uint32_t colour;
    std::memcpy(&colour, frame.bytes(draw.vertices) + vertex * sizeof(ColorVertex) + 12, 4);
    return colour;
}

// Pops frames from the device's queue and recycles each a few milliseconds later, as the render thread and the GPU do.
struct Consumer {
    explicit Consumer(rhi::FrameQueue& queue)
        : thread([this, &queue] {
              while (!stop) {
                  rhi::FrameList frame;
                  if (!queue.pop_wait(frame, 1'000'000)) continue;
                  std::this_thread::sleep_for(std::chrono::milliseconds(5));
                  queue.recycle_frame(std::move(frame));
              }
          }) {}
    ~Consumer() {
        stop = true;
        thread.join();
    }
    std::atomic<bool> stop{false};
    std::thread thread;
};

}  // namespace

TEST_CASE("M18-D4.11: a vertex buffer quiet for two frames is drawn in place; one locked within them is copied") {
    ResidentScope resident(true);
    D3dFixture f;
    create_jsrf_device();
    D3DVertexBuffer* vb = bind_buffer(6, 0xFF0000FF);   // locked in frame 0
    for (int frame = 0; frame < 3; ++frame) {
        INFO("frame " << frame);
        D3DDevice_DrawVertices(5, 3, 3);   // vertices 3..5
        const rhi::FrameList& recording = detail::frame();
        REQUIRE(recording.draws().size() == 1);
        const rhi::ArenaRange& run = recording.draws()[0].vertices;
        if (frame < 2) {
            CHECK(run.resident == nullptr);   // the Lock of frame 0: copied in frames 0 and 1
        } else {
            CHECK(run.resident == buffer_bytes(vb) + 3 * sizeof(ColorVertex));
            CHECK(run.size == 3 * sizeof(ColorVertex));
        }
        CHECK(diffuse_of(recording, recording.draws()[0], 0) == 0xFF0000FF);
        D3DDevice_Swap(0);
    }
    CHECK(detail::device().resident_buffers.counts.runs == 1);
}

TEST_CASE("M18-D4.11: off, a *UP draw, a buffer the game made itself and an XYZRHW draw are always copied") {
    SUBCASE("--d3d-resident off") {
        D3dFixture f;
        create_jsrf_device();
        bind_buffer(3, 0xFFFFFFFF);
        for (int frame = 0; frame < 3; ++frame) D3DDevice_Swap(0);
        D3DDevice_DrawVertices(5, 0, 3);
        CHECK(detail::frame().draws()[0].vertices.resident == nullptr);
    }
    SUBCASE("a *UP draw") {
        ResidentScope resident(true);
        D3dFixture f;
        create_jsrf_device();
        D3DDevice_SetVertexShader(0x042);
        const ColorVertex vertices[3] = {{0, 0, 0, 1}, {1, 0, 0, 2}, {0, 1, 0, 3}};
        for (int frame = 0; frame < 3; ++frame) D3DDevice_Swap(0);
        D3DDevice_DrawVerticesUP(5, 3, g_as<BYTE>(vertices), sizeof(ColorVertex));
        CHECK(detail::frame().draws()[0].vertices.resident == nullptr);
    }
    SUBCASE("an XYZRHW draw, which the back converts") {
        ResidentScope resident(true);
        D3dFixture f;
        create_jsrf_device();
        struct RhwVertex {
            float x, y, z, rhw;
            uint32_t diffuse;
        };
        D3DVertexBuffer* vb = nullptr;
        REQUIRE(D3DDevice_CreateVertexBuffer(3 * sizeof(RhwVertex), 0, 0, 0, out(vb)) == kS_OK);
        D3DDevice_SetStreamSource(0, gp(vb), sizeof(RhwVertex));
        D3DDevice_SetVertexShader(0x044);   // XYZRHW | DIFFUSE
        for (int frame = 0; frame < 3; ++frame) D3DDevice_Swap(0);
        D3DDevice_DrawVertices(5, 0, 3);
        REQUIRE(detail::frame().draws().size() == 1);
        CHECK(detail::frame().draws()[0].vertices.resident == nullptr);
        CHECK(detail::device().resident_buffers.counts.runs == 0);
    }
}

TEST_CASE("M18-D4.11: a Lock in the frame that drew a buffer in place freezes those draws on the bytes before it") {
    ResidentScope resident(true);
    D3dFixture f;
    create_jsrf_device();
    D3DVertexBuffer* vb = bind_buffer(6, 0xFF00FF00);
    // Frames 0 and 1 copy (the Lock of frame 0); nothing names the buffer in place before frame 2.
    for (int frame = 0; frame < 2; ++frame) {
        D3DDevice_DrawVertices(5, 0, 3);
        D3DDevice_Swap(0);
    }
    D3DDevice_DrawVertices(5, 0, 3);   // in place: vertices 0..2
    D3DDevice_DrawVertices(5, 3, 3);   // in place: vertices 3..5
    REQUIRE(detail::frame().draws()[0].vertices.resident != nullptr);
    rewrite(vb, 6, 0xFFFF0000);        // the game writes it in the same frame
    const rhi::FrameList& recording = detail::frame();
    REQUIRE(recording.draws().size() == 2);
    for (const rhi::DrawCall& draw : recording.draws()) {
        CHECK(draw.vertices.resident == nullptr);   // moved to the arena
        for (uint32_t v = 0; v < 3; ++v) CHECK(diffuse_of(recording, draw, v) == 0xFF00FF00);   // the bytes before
    }
    CHECK(detail::device().resident_buffers.counts.freezes == 1);
    CHECK(detail::device().resident_buffers.counts.lock_waits == 0);   // no earlier frame named it
    // Locked now, so the next draws copy again, the new bytes.
    D3DDevice_DrawVertices(5, 0, 3);
    CHECK(detail::frame().draws()[2].vertices.resident == nullptr);
    CHECK(diffuse_of(detail::frame(), detail::frame().draws()[2], 0) == 0xFFFF0000);
}

TEST_CASE("M18-D4.11: a Lock of a buffer an earlier frame drew in place waits until the queue recycled every frame") {
    ResidentScope resident(true);
    D3dFixture f;
    Consumer consumer(f.frames);
    create_jsrf_device();
    D3DVertexBuffer* vb = bind_buffer(3, 0xFF0000FF);
    for (int frame = 0; frame < 3; ++frame) {
        D3DDevice_DrawVertices(5, 0, 3);
        D3DDevice_Swap(0);   // frame 2 is pushed with the run in place
    }
    rewrite(vb, 3, 0xFFFFFFFF);   // frame 3: waits for frame 2's recording to come back
    CHECK(detail::device().resident_buffers.counts.lock_waits == 1);
    CHECK(detail::device().resident_buffers.counts.freezes == 0);
}

TEST_CASE("M18-D4.11: a Lock whose earlier frames have all been recycled does not wait") {
    ResidentScope resident(true);
    D3dFixture f;
    Consumer consumer(f.frames);
    create_jsrf_device();
    D3DVertexBuffer* vb = bind_buffer(3, 0xFF0000FF);
    for (int frame = 0; frame < 3; ++frame) {
        D3DDevice_DrawVertices(5, 0, 3);
        D3DDevice_Swap(0);   // frame 2 names it in place
    }
    D3DDevice_Swap(0);   // frames 3 and 4 do not draw it
    D3DDevice_Swap(0);
    f.frames.wait_until_drained();   // the render thread and the GPU are done with everything pushed
    rewrite(vb, 3, 0xFFFFFFFF);      // frame 5: frame 2 is three frames back and recycled
    CHECK(detail::device().resident_buffers.counts.lock_waits == 0);
    CHECK(detail::device().resident_buffers.counts.lock_skips == 1);
}

TEST_CASE("M18-D4.11: releasing a buffer that a recording names waits too, and its memory starts with no record") {
    ResidentScope resident(true);
    D3dFixture f;
    Consumer consumer(f.frames);
    create_jsrf_device();
    D3DVertexBuffer* vb = bind_buffer(3, 0xFF0000FF);
    for (int frame = 0; frame < 3; ++frame) {
        D3DDevice_DrawVertices(5, 0, 3);
        D3DDevice_Swap(0);
    }
    // The stream still holds an internal reference: unbind it, then the game's release frees the memory.
    D3DDevice_SetStreamSource(0, nullptr, 0);
    D3DResource_Release(resource(vb));
    CHECK(detail::device().resident_buffers.counts.lock_waits == 1);
}

TEST_CASE("M18-D4.11: in thread mode a frozen draw keeps the bytes from before the Lock in the finished frame") {
    ResidentScope resident(true);
    std::vector<std::vector<uint8_t>> finished;
    static std::vector<std::vector<uint8_t>>* g_finished = nullptr;
    g_finished = &finished;
    set_frame_finished([](const rhi::FrameList& frame) {
        std::string err;
        g_finished->push_back(host::serialize_frame_alone(frame, err));
    });
    set_recorder_mode(RecorderMode::Thread, 64 * 1024);
    {
        D3dFixture f;
        Consumer consumer(f.frames);
        create_jsrf_device();
        D3DVertexBuffer* vb = bind_buffer(3, 0xFF00FF00);
        for (int frame = 0; frame < 2; ++frame) {
            D3DDevice_DrawVertices(5, 0, 3);
            D3DDevice_Swap(0);
        }
        D3DDevice_DrawVertices(5, 0, 3);   // frame 2, in place
        rewrite(vb, 3, 0xFFFF0000);        // frozen; frame 1 named nothing in place, so no wait
        D3DDevice_Swap(0);
        detail::device().recorder.drain();
        CHECK(detail::device().resident_buffers.counts.freezes == 1);
    }
    set_recorder_mode(RecorderMode::Inline, 0);
    set_frame_finished(nullptr);
    // Every draw of every finished frame was made before the Lock, so each holds the vertices as they were then; the
    // last of the three named them in place and was frozen.
    size_t frames_with_draws = 0;
    for (const std::vector<uint8_t>& file : finished) {
        host::FrameRecord record;
        std::string err;
        REQUIRE_MESSAGE(host::parse_frame_record(file.data(), file.size(), record, err), err);
        const rhi::FrameList& frame = record.frame;
        INFO("frame " << frame.frame_number() << ", draws " << frame.draws().size());
        if (frame.draws().empty()) continue;
        ++frames_with_draws;
        REQUIRE(frame.draws().size() == 1);
        for (uint32_t v = 0; v < 3; ++v) CHECK(diffuse_of(frame, frame.draws()[0], v) == 0xFF00FF00);
    }
    CHECK(frames_with_draws == 3);
}

TEST_CASE("M18-D4.11: disabled, a Lock plans nothing and keeps no record") {
    // The whole-branch review: before_write recorded every locked Data, resident or not, and nothing erased a record
    // of a header the game built itself. Disabled (--d3d-resident off), a write needs nothing and leaves nothing.
    xd3d8::detail::ResidentBuffers buffers;
    for (uint32_t data = 0x00100000; data < 0x00100000 + 64 * 0x100; data += 0x100) {
        const auto plan = buffers.before_write(data, 7, false);
        CHECK_FALSE(plan.named());
    }
    CHECK(buffers.record_count() == 0u);
    CHECK_FALSE(buffers.may_name(0x00100000, 100));
}

TEST_CASE("M18-D4.11: a Lock through a header whose Data lies inside a named buffer freezes and waits for that buffer") {
    // The whole-branch review: a Lock was matched to a named buffer by its exact Data only. A header the game built
    // over part of a D3D-created buffer (Data = base + offset) must stop the draws that name the buffer as well.
    xd3d8::detail::ResidentBuffers buffers;
    buffers.set_enabled(true);
    std::vector<uint8_t> memory(0x400);
    const uint32_t data = 0x00200000;
    CHECK(buffers.readable(data, [](uint32_t) { return 0x400u; }) == 0x400u);
    REQUIRE(buffers.may_name(data, 10));
    buffers.note_named(data, memory.data(), memory.data() + 0x40, 0x80, 10);

    // In the same frame: the draws are frozen on the named span.
    auto plan = buffers.before_write(data + 0x100, 10, false);
    CHECK(plan.freeze);
    CHECK(plan.span == memory.data() + 0x40);
    CHECK(plan.span_bytes == 0x80u);
    // The write counts as the buffer's Lock: it is copied until quiet again.
    CHECK_FALSE(buffers.may_name(data, 11));

    // Named again later; a write inside it from a later frame waits for that frame.
    REQUIRE(buffers.may_name(data, 13));
    buffers.note_named(data, memory.data(), memory.data(), 0x40, 13);
    plan = buffers.before_write(data + 0x3FC, 14, false);
    CHECK_FALSE(plan.freeze);
    CHECK(plan.earlier_frame == 13u);
    // Past its end: another buffer's memory, no plan.
    CHECK_FALSE(buffers.before_write(data + 0x400, 20, false).named());
}

TEST_CASE("M18-D4.11: a named span that grows catches writes in its grown part, and starts again after a free") {
    // note_named keeps the span in the buffer's record and updates the span map only when it grows (the map's search
    // ran at every draw); a span that grows later must still reach the map.
    xd3d8::detail::ResidentBuffers buffers;
    buffers.set_enabled(true);
    std::vector<uint8_t> memory(0x400);
    const uint32_t data = 0x00300000;   // readable() never asked: the span is the runs' extent
    REQUIRE(buffers.may_name(data, 10));
    buffers.note_named(data, memory.data(), memory.data(), 0x40, 10);
    // Outside [0, 0x40): another buffer's bytes. (A write makes a record for its own Data, so this probe uses an
    // address the test does not write through again.)
    CHECK_FALSE(buffers.before_write(data + 0x200, 10, false).named());
    buffers.note_named(data, memory.data(), memory.data(), 0x40, 10);    // the same run again: no growth
    buffers.note_named(data, memory.data(), memory.data() + 0x40, 0xC0, 10);   // grows to [0, 0x100)
    auto plan = buffers.before_write(data + 0xC0, 10, false);
    CHECK(plan.freeze);
    CHECK(plan.span == memory.data());
    CHECK(plan.span_bytes == 0x100u);

    // Freed: the record and the span go; named again later, the span starts from the new runs.
    buffers.before_write(data, 11, true);
    REQUIRE(buffers.may_name(data, 20));
    buffers.note_named(data, memory.data(), memory.data(), 0x20, 20);
    CHECK_FALSE(buffers.before_write(data + 0x40, 20, false).named());
    CHECK(buffers.before_write(data + 0x10, 20, false).freeze);
}
