// The frame digest log (spec M18-D10, plan Task T2a.0): one digest per finished frame, of the bytes --record-frames
// writes for the frame itself, so two runs that should record the same frame lists can be compared frame by frame.
// Every frame in here is synthetic (AGENTS rule 3).
#include <doctest/doctest.h>

#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "frame_digest.h"
#include "frame_record.h"
#include "gxm/m17/program_keys.h"   // hash_bytes
#include "../support/temp_path.h"

namespace {

// A small frame with a texture upload, a clear and a fixed-function draw whose vertices sit in the arena; `tweak`
// changes one draw field before the draw is recorded.
rhi::FrameList small_frame(uint64_t number, uint8_t vertex_byte = 7, float viewport_x = 0.0f) {
    rhi::FrameList f;
    f.begin_frame(number);
    f.create_texture(1, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 1, 1, 1, rhi::TextureUsage::Sampled});
    const uint8_t texel[4] = {1, 2, 3, 4};
    f.update_texture(1, 0, texel, sizeof texel);
    f.begin_pass(rhi::Target::Backbuffer, rhi::ClearOp{});
    rhi::ClearOp clear;
    clear.color = true;
    f.clear(clear);
    rhi::DrawCall draw;
    draw.program.vertex = rhi::VertexMode::FixedFunction;
    draw.layout.stride = 12;
    draw.layout.count = 1;
    draw.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float3, 0};
    std::vector<uint8_t> vertices(36, vertex_byte);
    draw.vertices = f.append(vertices.data(), vertices.size());
    draw.count = 3;
    draw.viewport = {viewport_x, 0, 640, 480, 0, 1};
    f.draw(draw);
    f.end_pass();
    f.present();
    return f;
}

uint64_t digest_of(const rhi::FrameList& frame) {
    uint64_t digest = 0;
    std::string err;
    REQUIRE_MESSAGE(host::frame_list_digest(frame, digest, err), err);
    return digest;
}

std::string read_text(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

}  // namespace

TEST_CASE("M18-D10: equal frame lists have equal digests, and one changed byte or field changes it") {
    const uint64_t base = digest_of(small_frame(5));
    CHECK(digest_of(small_frame(5)) == base);                    // built again: equal by value
    CHECK(digest_of(small_frame(6)) != base);                    // the frame number
    CHECK(digest_of(small_frame(5, 8)) != base);                 // one arena byte (every vertex byte here)
    CHECK(digest_of(small_frame(5, 7, 1.0f)) != base);           // one draw field
}

TEST_CASE("M18-D10: the digest is the hash of what --record-frames writes for the frame alone") {
    host::FrameRecord record;   // no start state, a zero identity
    record.frame = small_frame(9);
    std::string err;
    const std::vector<uint8_t> file = host::serialize_frame_record(record, err);
    REQUIRE_MESSAGE(!file.empty(), err);
    const std::vector<uint8_t> alone = host::serialize_frame_alone(record.frame, err);
    CHECK(alone == file);
    CHECK(digest_of(record.frame) == rhi::gxm::m17::hash_bytes(file));
}

TEST_CASE("M18-D10: the digest log writes one line a frame, and refuses a folder that does not exist") {
    test_support::TempDir dir("frame_digest");
    host::FrameDigestLog log;
    std::string err;
    CHECK_FALSE(log.open(dir.path() / "no_such_dir" / "digests.txt", err));
    CHECK_FALSE(err.empty());

    REQUIRE_MESSAGE(log.open(dir.path() / "digests.txt", err), err);
    const rhi::FrameList one = small_frame(1), two = small_frame(2);
    log.add(one);
    log.add(two);
    log.close();
    const std::string expected = host::format_frame_digest_line(1, digest_of(one)) +
                                 host::format_frame_digest_line(2, digest_of(two));
    CHECK(read_text(dir.path() / "digests.txt") == expected);
}

TEST_CASE("M18-D10: a digest line is the frame number and sixteen hex digits") {
    CHECK(host::format_frame_digest_line(42, 0x0123456789ABCDEFull) == "frame 42 0123456789abcdef\n");
    CHECK(host::format_frame_digest_line(1, 0) == "frame 1 0000000000000000\n");
}
