// Resident ranges (spec M18-D4.11): a draw's vertex run may name bytes in resident memory, the guest block the host
// registers, instead of a copy in the frame's arena. Every consumer reads a range through FrameList::bytes, validate
// accepts a resident range only inside the registered memory, and a dropped frame's passes move their resident
// ranges as they are, without copying the bytes.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include <cstring>
#include <vector>

#include "rhi_test_helpers.h"

namespace {

// Registers `memory` as the resident memory for one test, and unregisters it at the end.
struct ResidentMemoryScope {
    explicit ResidentMemoryScope(const std::vector<uint8_t>& memory) {
        rhi::set_resident_memory(memory.data(), memory.size());
    }
    ~ResidentMemoryScope() { rhi::set_resident_memory(nullptr, 0); }
};

// Three ColorVertex vertices laid in `memory` at `offset`, as a guest vertex buffer holds them.
void put_triangle(std::vector<uint8_t>& memory, size_t offset) {
    const std::vector<rhi_test::ColorVertex> triangle = rhi_test::full_screen_triangle(1, 0, 0, 1);
    std::memcpy(memory.data() + offset, triangle.data(), triangle.size() * sizeof(rhi_test::ColorVertex));
}

// A colour draw of the triangle at `offset` in `memory`, named in place.
rhi::DrawCall resident_draw(const std::vector<uint8_t>& memory, size_t offset) {
    rhi::FrameList scratch;
    rhi::DrawCall d = rhi_test::color_draw(scratch, rhi_test::full_screen_triangle(1, 0, 0, 1));
    d.vertices = rhi::resident_range(memory.data() + offset, 3 * sizeof(rhi_test::ColorVertex));
    return d;
}

}  // namespace

TEST_CASE("M18-D4.11: a resident range names bytes outside the arena; bytes() returns them, the arena holds none") {
    std::vector<uint8_t> memory(4096);
    put_triangle(memory, 256);
    const rhi::ArenaRange resident = rhi::resident_range(memory.data() + 256, 96);
    CHECK(resident.resident == memory.data() + 256);
    CHECK(resident.size == 96);

    rhi::FrameList f;
    f.begin_frame(1);
    const uint32_t before = uint32_t(f.arena().size());
    const rhi::ArenaRange copied = f.append(memory.data() + 256, 96);
    CHECK(copied.resident == nullptr);
    CHECK(f.bytes(copied) == f.arena().data() + copied.offset);
    CHECK(f.bytes(resident) == memory.data() + 256);
    CHECK(std::memcmp(f.bytes(copied), f.bytes(resident), 96) == 0);
    CHECK(f.arena().size() == before + 96);   // only the copy took arena bytes
}

TEST_CASE("M18-D4.11: validate accepts resident vertices only inside the registered resident memory") {
    std::vector<uint8_t> memory(4096);
    put_triangle(memory, 128);
    std::vector<uint8_t> elsewhere(4096);
    put_triangle(elsewhere, 0);

    const auto frame_with = [](const rhi::DrawCall& d) {
        rhi::FrameList f;
        f.begin_frame(1);
        f.begin_pass(rhi::Target::Backbuffer, {});
        f.draw(d);
        f.end_pass();
        f.present();
        return f;
    };
    SUBCASE("nothing registered") {
        CHECK(rhi::validate(frame_with(resident_draw(memory, 128))) == "Draw vertices outside resident memory");
    }
    SUBCASE("inside the registered memory") {
        ResidentMemoryScope scope(memory);
        CHECK(rhi::validate(frame_with(resident_draw(memory, 128))) == "");
    }
    SUBCASE("in other memory") {
        ResidentMemoryScope scope(memory);
        CHECK(rhi::validate(frame_with(resident_draw(elsewhere, 0))) == "Draw vertices outside resident memory");
    }
    SUBCASE("running past the end of the registered memory") {
        ResidentMemoryScope scope(memory);
        rhi::DrawCall d = resident_draw(memory, 128);
        d.vertices = rhi::resident_range(memory.data() + memory.size() - 64, 96);
        CHECK(rhi::validate(frame_with(d)) == "Draw vertices outside resident memory");
    }
}

TEST_CASE("M18-D4.11: a dropped frame's passes move their resident vertices without copying them") {
    std::vector<uint8_t> memory(4096);
    put_triangle(memory, 512);
    ResidentMemoryScope scope(memory);

    rhi::FrameList dropped;
    dropped.begin_frame(1);
    dropped.begin_pass(rhi::Target{11, 0}, {});
    dropped.draw(resident_draw(memory, 512));
    dropped.end_pass();
    dropped.present();

    rhi::FrameList next;
    next.begin_frame(2);
    next.present();
    const size_t arena_before = next.arena().size();
    const rhi::AbsorbResult r = next.absorb_resources(std::move(dropped));
    CHECK(r.passes_moved == 1);
    CHECK(r.bytes_moved == 0);   // nothing was copied into the receiver's arena
    REQUIRE(next.draws().size() == 1);
    CHECK(next.draws()[0].vertices.resident == memory.data() + 512);
    CHECK(next.arena().size() == arena_before);
    CHECK(rhi::validate(next) == "");
}

TEST_CASE("M18-D4.11: repoint_resident gives the resident runs inside a span a copy of the span's earlier bytes") {
    // The freeze path: draws earlier in this frame named a buffer in place, and the game is about to write it. The
    // front copied the span the draws named before the Lock returned; the back repoints those draws to that copy.
    std::vector<uint8_t> memory(4096);
    put_triangle(memory, 256);    // the buffer the game will write: draws at 256 and 352
    put_triangle(memory, 352);
    put_triangle(memory, 2048);   // another buffer
    ResidentMemoryScope scope(memory);
    rhi::FrameList f;
    f.begin_frame(1);
    f.begin_pass(rhi::Target::Backbuffer, {});
    f.draw(resident_draw(memory, 256));
    f.draw(resident_draw(memory, 352));
    f.draw(resident_draw(memory, 2048));
    // The front's copy of the span [256, 448), taken before the game writes.
    const std::vector<uint8_t> frozen(memory.begin() + 256, memory.begin() + 448);
    std::memset(memory.data() + 256, 0xEE, 192);   // the game's write after the Lock
    CHECK(f.repoint_resident(memory.data() + 256, 192, frozen.data()) == 2);
    f.end_pass();
    f.present();
    REQUIRE(f.draws().size() == 3);
    for (size_t i = 0; i < 2; ++i) {
        const rhi::ArenaRange& range = f.draws()[i].vertices;
        CHECK(range.resident == nullptr);   // now in the arena
        CHECK(range.size == 96);
        CHECK(std::memcmp(f.bytes(range), frozen.data() + 96 * i, 96) == 0);   // the bytes before the write
    }
    CHECK(f.draws()[2].vertices.resident == memory.data() + 2048);   // outside the span: still resident
    CHECK(rhi::validate(f) == "");
}

TEST_CASE("validate compares a draw's largest index, as its producer gave it, instead of reading its indices back") {
    // The producer (xd3d8's recorder) knows the largest index it wrote. validate takes it on trust and reads none of
    // the indices; without it, validate scans them as before. A dropped frame's draws keep theirs when they move.
    const auto frame_with = [](uint32_t largest, uint16_t written) {
        rhi::FrameList f;
        f.begin_frame(1);
        f.begin_pass(rhi::Target{11, 0}, {});
        rhi::DrawCall d = rhi_test::color_draw(f, rhi_test::full_screen_triangle(1, 0, 0, 1));   // 3 vertices
        const uint16_t indices[3] = {0, 1, written};
        d.indices = f.append(indices, sizeof indices);
        d.count = 3;
        if (largest == rhi::FrameList::kLargestIndexUnknown) f.draw(d);
        else f.draw(d, largest);
        f.end_pass();
        f.present();
        return f;
    };
    // Unknown: the scan finds index 7 past the 3 vertices.
    CHECK(rhi::validate(frame_with(rhi::FrameList::kLargestIndexUnknown, 7)) == "Draw index past its vertices");
    CHECK(rhi::validate(frame_with(rhi::FrameList::kLargestIndexUnknown, 2)) == "");
    // Known: the given value decides, whatever the bytes hold.
    CHECK(rhi::validate(frame_with(2, 2)) == "");
    CHECK(rhi::validate(frame_with(3, 2)) == "Draw index past its vertices");
    CHECK(rhi::validate(frame_with(2, 7)) == "");   // the producer's word is taken: no bytes are read
    const rhi::FrameList one = frame_with(2, 2);
    CHECK(one.largest_index(0) == 2);
    rhi::FrameList next;
    next.begin_frame(2);
    next.present();
    next.absorb_resources(frame_with(2, 2));
    REQUIRE(next.draws().size() == 1);
    CHECK(next.largest_index(0) == 2);
}
