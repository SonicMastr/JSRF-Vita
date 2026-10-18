#include <doctest/doctest.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <vector>

#include "fixture_suite.h"
#include "frame_arenas.h"
#include "gxm/m17/budget.h"
#include "gxm/m17/slot_ring.h"
#include "smoke_renderer.h"
#include "streaming_frames.h"

// The GXM device fixtures record their frames into frame arenas, as the game's frames reach the gxm renderer (spec
// M17-D5a; apps/gxm_smoke/frame_arenas.h): the renderer draws their vertex and index runs in place, and a recording is
// reused only after its arena fence passed.
using namespace gxm_smoke;

namespace {

constexpr size_t kArenaBytes = 8u << 20;   // as the Vita host's: an 8 MiB block, its last 4 KiB the guard
constexpr size_t kGuardBytes = 4096;

// Heap memory standing in for the Vita host's memblocks.
struct Blocks {
    explicit Blocks(size_t count, size_t block_bytes = kArenaBytes) {
        for (size_t i = 0; i < count; ++i) {
            storage.emplace_back(block_bytes, uint8_t(0));
            blocks.push_back(rhi::ArenaBlock{storage.back().data(), block_bytes - kGuardBytes, kGuardBytes});
        }
    }
    std::vector<std::vector<uint8_t>> storage;
    std::vector<rhi::ArenaBlock> blocks;
};

const rhi::ArenaBlock* block_holding(const std::vector<rhi::ArenaBlock>& blocks, const uint8_t* data, size_t bytes) {
    for (const rhi::ArenaBlock& block : blocks)
        if (data >= block.data && data + bytes <= block.data + block.bytes) return &block;
    return nullptr;
}

// A backend that reads a frame's arena after execute() as the gxm renderer does when it draws the runs in place: the
// fence of every frame on a block is a new serial, which passes only when wait_arena_fence is called. It checks that
// nothing writes the arena before its fence passed, and that the recording's bytes are overwritten after it did.
class ArenaCheckingBackend final : public rhi::Backend {
public:
    explicit ArenaCheckingBackend(std::vector<rhi::ArenaBlock> blocks)
        : null_(rhi::create_null_backend()), blocks_(std::move(blocks)) {}

    bool execute(const rhi::FrameList& frame, std::string& err) override {
        check_previous_poisoned();
        if (!null_->execute(frame, err)) return false;
        const rhi::ArenaView arena = frame.arena();
        const rhi::ArenaBlock* block = arena.empty() ? nullptr : block_holding(blocks_, arena.data(), arena.size());
        if (arena.empty()) {
            ++frames_without_arena;
            fence_ = 0;
        } else if (block) {
            ++frames_in_arena;
            largest_in_arena = std::max(largest_in_arena, arena.size());
            if (frame.outgrew_block()) ++outgrown;
            in_flight_.assign(arena.begin(), arena.end());
            in_flight_data_ = arena.data();
            fence_ = ++submitted_;
        } else {
            ++frames_on_heap;
            heap_sizes.push_back(arena.size());
            fence_ = 0;
        }
        return true;
    }
    uint32_t arena_fence() override { return fence_; }
    bool arena_fence_passed(uint32_t fence) override { return fence <= completed_; }
    void wait_arena_fence(uint32_t fence) override {
        ++waits;
        if (fence != submitted_) ++waits_not_newest;   // a wait names the newest submitted serial (M17-D2)
        // Until the fence passes the GPU reads the arena: it must still hold what the frame recorded.
        if (in_flight_data_ && std::memcmp(in_flight_data_, in_flight_.data(), in_flight_.size()) != 0)
            ++written_before_fence;
        completed_ = submitted_;
        previous_ = in_flight_data_;
        previous_bytes_ = in_flight_.size();
        in_flight_data_ = nullptr;
    }
    const char* name() const override { return "arena-checking"; }

    uint64_t frames_in_arena = 0, frames_on_heap = 0, frames_without_arena = 0;
    uint64_t outgrown = 0, waits = 0, waits_not_newest = 0, written_before_fence = 0, not_poisoned = 0;
    size_t largest_in_arena = 0;
    std::vector<size_t> heap_sizes;

private:
    // The recording whose fence passed last was overwritten before the next frame (ArenaRecordings::kPoison).
    void check_previous_poisoned() {
        if (!previous_) return;
        if (std::any_of(previous_, previous_ + previous_bytes_, [](uint8_t b) { return b != ArenaRecordings::kPoison; }))
            ++not_poisoned;
        previous_ = nullptr;
    }

    std::unique_ptr<rhi::NullBackend> null_;
    std::vector<rhi::ArenaBlock> blocks_;
    uint32_t fence_ = 0, submitted_ = 0, completed_ = 0;
    std::vector<uint8_t> in_flight_;
    const uint8_t* in_flight_data_ = nullptr;
    const uint8_t* previous_ = nullptr;
    size_t previous_bytes_ = 0;
};

// A backend whose fence never passes: its waits return early, as a failed sceGxmNotificationWait does.
class StuckFenceBackend final : public rhi::Backend {
public:
    bool execute(const rhi::FrameList&, std::string&) override { return true; }
    uint32_t arena_fence() override { return 7; }
    bool arena_fence_passed(uint32_t) override { return false; }
    void wait_arena_fence(uint32_t) override { ++waits; }
    const char* name() const override { return "stuck-fence"; }
    unsigned waits = 0;
};

// A backend that keeps the last frame it executed, to compare with what the check built.
class KeepingBackend final : public rhi::Backend {
public:
    bool execute(const rhi::FrameList& frame, std::string&) override {
        arena.assign(frame.arena().begin(), frame.arena().end());
        arena_data = frame.arena().data();
        commands = frame.commands();
        draws = frame.draws();
        updates.clear();
        for (const rhi::TextureUpdate& update : frame.texture_updates()) {
            const uint8_t* bytes = frame.texture_bytes(update);
            updates.emplace_back(bytes, bytes + update.data.size);
        }
        return true;
    }
    const char* name() const override { return "keeping"; }
    std::vector<uint8_t> arena;
    const uint8_t* arena_data = nullptr;
    std::vector<rhi::Command> commands;
    std::vector<rhi::DrawCall> draws;
    std::vector<std::vector<uint8_t>> updates;
};

// A frame of every command kind: a texture created and given three levels (one from the arena, one owned, one shared),
// a pass on a target with a clear, an indexed draw, a destroy and the present.
rhi::FrameList every_command(uint64_t number) {
    rhi::FrameList frame;
    frame.begin_frame(number);
    rhi::TextureDesc desc;
    desc.width = desc.height = 2;
    desc.mip_levels = 2;
    frame.create_texture(5, desc);
    const uint8_t level0[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    frame.update_texture(5, 0, frame.append(level0, sizeof level0));
    const uint8_t level1[4] = {21, 22, 23, 24};
    frame.update_texture(5, 1, level1, sizeof level1);
    frame.update_texture(5, 1, std::make_shared<const std::vector<uint8_t>>(std::vector<uint8_t>{31, 32, 33, 34}));
    rhi::ClearOp clear;
    clear.color = true;
    clear.rgba[1] = 0.5f;
    frame.begin_pass(rhi::Target{5, 0}, clear);
    const float vertices[3][8] = {{-1, -1, .5f, 1, 1, 0, 0, 1}, {1, -1, .5f, 1, 0, 1, 0, 1}, {0, 1, .5f, 1, 0, 0, 1, 1}};
    const uint16_t indices[] = {2, 0, 1};
    rhi::DrawCall draw;
    draw.layout.stride = 32;
    draw.layout.count = 2;
    draw.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
    draw.layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::Float4, 16};
    const uint8_t odd = 9;
    frame.append(&odd, 1);   // so the next range starts after alignment padding
    draw.vertices = frame.append(vertices, sizeof vertices);
    draw.indices = frame.append(indices, sizeof indices);
    draw.count = 3;
    frame.draw(draw);
    frame.clear(clear);
    frame.end_pass();
    frame.destroy_texture(5);
    frame.present();
    return frame;
}

}  // namespace

TEST_CASE("GXM smoke frame arenas: a frame recorded into an arena keeps its offsets, commands and texture levels") {
    Blocks blocks(1);
    const rhi::FrameList source = every_command(3);
    rhi::FrameList recording;
    recording.bind_block(blocks.blocks[0]);
    std::string err;
    REQUIRE_MESSAGE(record_into_arena(source, recording, err), err);

    CHECK(recording.arena().data() == blocks.blocks[0].data);   // in the block, not on the heap
    CHECK_FALSE(recording.outgrew_block());
    REQUIRE(recording.arena().size() == source.arena().size());
    CHECK(std::equal(source.arena().begin(), source.arena().end(), recording.arena().begin()));
    CHECK(recording.commands() == source.commands());
    CHECK(recording.frame_number() == 3);
    REQUIRE(recording.pass_count() == 1);
    CHECK(recording.pass_target(0) == rhi::Target{5, 0});
    CHECK(recording.pass_clear(0).rgba[1] == 0.5f);
    REQUIRE(recording.draws().size() == 1);
    CHECK(recording.draws()[0].vertices.offset == source.draws()[0].vertices.offset);
    CHECK(recording.draws()[0].indices.offset == source.draws()[0].indices.offset);
    CHECK(recording.draws()[0].count == 3);
    CHECK(recording.clears().size() == 1);
    CHECK(recording.texture_creates().size() == 1);
    CHECK(recording.texture_destroys() == std::vector<rhi::TextureId>{5});
    REQUIRE(recording.texture_updates().size() == 3);
    for (size_t i = 0; i < 3; ++i) {
        const rhi::TextureUpdate& a = source.texture_updates()[i];
        const rhi::TextureUpdate& b = recording.texture_updates()[i];
        CHECK(a.mip == b.mip);
        REQUIRE(a.data.size == b.data.size);
        CHECK(std::memcmp(source.texture_bytes(a), recording.texture_bytes(b), a.data.size) == 0);
    }
    // The level that lives in the arena is read from the block; the owned levels stay owned.
    CHECK(recording.texture_bytes(recording.texture_updates()[0]) == blocks.blocks[0].data);
    CHECK(bool(recording.texture_updates()[1].pixels));
    CHECK(rhi::validate(recording).empty());
}

TEST_CASE("GXM smoke frame arenas: a frame larger than an arena is refused with both sizes, and nothing runs") {
    Blocks blocks(1, kGuardBytes + 64);   // an arena of 64 bytes
    rhi::FrameList source;
    source.begin_frame(1);
    const std::vector<uint8_t> bytes(100, 7);
    source.append(bytes.data(), bytes.size());
    source.present();
    ArenaRecordings recordings(blocks.blocks);
    auto backend = std::make_unique<KeepingBackend>();
    std::string err;
    CHECK_FALSE(recordings.execute(*backend, source, err));
    CHECK(err.find("100") != std::string::npos);
    CHECK(err.find("64") != std::string::npos);
    CHECK(backend->commands.empty());   // never executed
}

TEST_CASE("GXM smoke frame arenas: the backend runs the recording, in the next block each frame") {
    Blocks blocks(3);
    ArenaRecordings recordings(blocks.blocks);
    KeepingBackend backend;
    std::string err;
    for (unsigned i = 0; i < 4; ++i) {
        const rhi::FrameList source = every_command(10 + i);
        REQUIRE_MESSAGE(recordings.execute(backend, source, err), err);
        CHECK(backend.arena_data == blocks.blocks[i % 3].data);
        CHECK(backend.arena == std::vector<uint8_t>(source.arena().begin(), source.arena().end()));
        CHECK(backend.commands == source.commands());
        REQUIRE(backend.updates.size() == 3);
        CHECK(backend.updates[2] == std::vector<uint8_t>{31, 32, 33, 34});
    }
    // A backend that reads nothing after execute() (fence 0) frees the recording at once: its bytes are overwritten
    // without a wait.
    CHECK(std::all_of(blocks.storage[0].begin(), blocks.storage[0].begin() + 16,
                      [](uint8_t b) { return b == ArenaRecordings::kPoison; }));
    CHECK(recordings.fence_waits() == 0);
}

TEST_CASE("GXM smoke frame arenas: a fence that never passes fails the frame instead of reusing its arena") {
    Blocks blocks(3);
    ArenaRecordings recordings(blocks.blocks);
    StuckFenceBackend backend;
    std::string err;
    CHECK_FALSE(recordings.execute(backend, every_command(1), err));
    CHECK(err.find("fence 7") != std::string::npos);
    CHECK(backend.waits > 0);
    // The arena still holds the frame: it was not overwritten while the GPU might read it.
    CHECK(blocks.storage[0][0] != ArenaRecordings::kPoison);
}

TEST_CASE("GXM smoke fixtures: with frame arenas every frame runs from one of them, except the frame-slot stream") {
    Blocks blocks(3);
    auto checking = std::make_unique<ArenaCheckingBackend>(blocks.blocks);
    ArenaCheckingBackend* backend = checking.get();
    SmokeRenderer renderer(std::move(checking), SmokeRenderer::Mode::Collect, blocks.blocks);
    std::string err;
    REQUIRE_MESSAGE(run_fixture_suite(renderer, err), err);

    CHECK(backend->frames_in_arena > 1000);
    CHECK(backend->outgrown == 0);
    // Each recording was reused only after its fence passed, named as the newest serial, and overwritten after it.
    CHECK(backend->waits == backend->frames_in_arena);
    CHECK(backend->waits_not_newest == 0);
    CHECK(backend->written_before_fence == 0);
    CHECK(backend->not_poisoned == 0);

    // The title's heaviest geometry, in place: more than two frame slots hold, within the 8 MiB arena.
    const rhi::gxm::m17::BudgetOptions budget;
    const size_t usable_slot = budget.frame_slot_bytes - rhi::gxm::m17::kSlotGuardBytes;
    CHECK(backend->largest_in_arena == size_t(kArenaStreamingDraws) * kStreamingDrawBytes);
    CHECK(backend->largest_in_arena > 2 * usable_slot);
    CHECK(backend->largest_in_arena <= kArenaBytes - kGuardBytes);
    // The one frame from the heap is the frame slots' own stream: more than one slot holds, so it continues into a
    // second, with room left there for its uniform blocks.
    REQUIRE(backend->frames_on_heap == 1);
    REQUIRE(backend->heap_sizes.size() == 1);
    CHECK(backend->heap_sizes[0] == size_t(kSlotStreamingDraws) * kStreamingDrawBytes);
    CHECK(backend->heap_sizes[0] > usable_slot);
    CHECK(backend->heap_sizes[0] + (256u << 10) < 2 * usable_slot);
}
