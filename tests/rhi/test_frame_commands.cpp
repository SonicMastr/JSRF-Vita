// rhi::FrameList's M3b commands: the arena, texture commands, clears, draws and absorb_resources (spec M3b §4.2,
// plan rulings R1 and R4).
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include <cstring>

#include "rhi_test_helpers.h"

TEST_CASE("FrameList::append copies bytes into the arena at 4-byte boundaries") {
    rhi::FrameList f;
    const uint8_t three[3] = {1, 2, 3};
    const uint16_t index = 0xBEEF;
    const rhi::ArenaRange a = f.append(three, 3);
    const rhi::ArenaRange b = f.append(&index, 2);
    CHECK(a.offset == 0);
    CHECK(a.size == 3);
    CHECK(b.offset == 4);   // 3 rounded up to the next multiple of 4
    CHECK(b.size == 2);
    REQUIRE(f.arena().size() == 6);
    CHECK(f.arena()[2] == 3);
    uint16_t read_back = 0;
    std::memcpy(&read_back, f.arena().data() + 4, 2);
    CHECK(read_back == 0xBEEF);
    const rhi::ArenaRange none = f.append(three, 0);
    CHECK(none.offset == 0);
    CHECK(none.size == 0);
    CHECK(f.arena().size() == 6);   // nothing recorded
}

TEST_CASE("FrameList::allocate reserves arena bytes at 4-byte boundaries for the caller to fill in place") {
    rhi::FrameList f;
    const uint8_t three[3] = {1, 2, 3};
    f.append(three, 3);
    const rhi::ArenaRange r = f.allocate(8);
    CHECK(r.offset == 4);   // like append: 3 rounded up to the next multiple of 4
    CHECK(r.size == 8);
    REQUIRE(f.arena().size() == 12);
    uint8_t* bytes = f.arena_bytes(r);
    REQUIRE(bytes == f.arena().data() + 4);
    for (uint8_t i = 0; i < 8; ++i) bytes[i] = uint8_t(0xA0 + i);
    CHECK(f.arena()[4] == 0xA0);
    CHECK(f.arena()[11] == 0xA7);
    const rhi::ArenaRange next = f.append(three, 1);   // later data goes after the filled range
    CHECK(next.offset == 12);
    CHECK(f.arena()[11] == 0xA7);
    const rhi::ArenaRange none = f.allocate(0);
    CHECK(none.size == 0);
    CHECK(f.arena().size() == 13);   // nothing reserved
}

TEST_CASE("FrameList::reserve makes room without recording anything, so filling it does not move the arena") {
    rhi::FrameList f;
    f.reserve(4096, 8);
    CHECK(f.arena().empty());
    CHECK(f.draws().empty());
    CHECK(f.commands().empty());
    const rhi::ArenaRange first = f.allocate(100);
    const uint8_t* where = f.arena_bytes(first);
    f.allocate(3000);   // still inside the reserved room
    CHECK(f.arena_bytes(first) == where);
    for (int i = 0; i < 8; ++i) f.draw(rhi::DrawCall{});
    CHECK(f.draws().capacity() >= 8);
}

TEST_CASE("FrameList records texture commands, clears and draws with their records in order") {
    rhi::FrameList f;
    f.begin_frame(3);
    const uint8_t texels[16] = {};
    f.create_texture(5, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 2, 2, 1});
    f.update_texture(5, 0, f.append(texels, sizeof texels));
    f.begin_pass(rhi::Target::Backbuffer, {});
    rhi::ClearOp depth_only;
    depth_only.depth = true;
    depth_only.z = 0.5f;
    f.clear(depth_only);
    const rhi::DrawCall d = rhi_test::color_draw(f, rhi_test::full_screen_triangle(1, 0, 0, 1));
    f.draw(d);
    f.end_pass();
    f.destroy_texture(5);
    f.present();

    using C = rhi::Command;
    CHECK(f.commands() == std::vector<C>{C::BeginFrame, C::CreateTexture, C::UpdateTexture, C::BeginPass, C::Clear,
                                         C::Draw, C::EndPass, C::DestroyTexture, C::Present});
    REQUIRE(f.texture_creates().size() == 1);
    CHECK(f.texture_creates()[0].id == 5);
    CHECK(f.texture_creates()[0].desc.width == 2);
    REQUIRE(f.texture_updates().size() == 1);
    CHECK(f.texture_updates()[0].data.size == 16);
    CHECK(f.texture_destroys() == std::vector<rhi::TextureId>{5});
    REQUIRE(f.clears().size() == 1);
    CHECK(f.clears()[0].z == 0.5f);
    REQUIRE(f.draws().size() == 1);
    CHECK(f.draws()[0].count == 3);
    CHECK(f.draws()[0].vertices.offset == 16);   // after the 16 texel bytes
    CHECK(rhi::validate(f).empty());
}

TEST_CASE("FrameList::update_texture with a shared buffer uploads those bytes without copying them") {
    // A replay restores a heavy frame's sampled levels (about 15 MiB) before the frame and before each cut of it; the
    // frames share the recording's buffers instead of each holding a copy (host_native/frame_replay.cpp).
    auto level = std::make_shared<const std::vector<uint8_t>>(std::vector<uint8_t>{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
                                                                                 12, 13, 14, 15, 16});
    rhi::FrameList f;
    f.begin_frame(1);
    f.create_texture(5, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 2, 2, 1});
    f.update_texture(5, 0, level);
    f.present();
    REQUIRE(f.texture_updates().size() == 1);
    const rhi::TextureUpdate& update = f.texture_updates()[0];
    CHECK(update.id == 5);
    CHECK(update.mip == 0);
    CHECK(update.data.offset == 0);
    CHECK(update.data.size == 16);
    CHECK(f.texture_bytes(update) == level->data());   // the same storage
    CHECK(level.use_count() == 2);
    CHECK(f.arena().empty());
    CHECK(rhi::validate(f).empty());
}

TEST_CASE("absorb_resources moves a dropped frame's texture commands and their bytes to the front (ruling R4)") {
    rhi::FrameList dropped;
    dropped.begin_frame(1);
    const uint8_t texels[16] = {9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 1, 2, 3, 4, 5, 6};
    dropped.create_texture(7, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 2, 2, 1});
    dropped.update_texture(7, 0, dropped.append(texels, sizeof texels));
    dropped.begin_pass(rhi::Target::Backbuffer, {});
    dropped.draw(rhi_test::color_draw(dropped, rhi_test::full_screen_triangle(1, 1, 1, 1)));
    dropped.end_pass();
    dropped.destroy_texture(3);
    dropped.present();

    rhi::FrameList next;
    next.begin_frame(2);
    const uint8_t eight[8] = {};
    next.update_texture(9, 0, next.append(eight, sizeof eight));
    next.begin_pass(rhi::Target::Backbuffer, {});
    next.end_pass();
    next.present();

    next.absorb_resources(std::move(dropped));
    using C = rhi::Command;
    CHECK(next.commands() == std::vector<C>{C::BeginFrame, C::CreateTexture, C::UpdateTexture, C::DestroyTexture,
                                            C::UpdateTexture, C::BeginPass, C::EndPass, C::Present});
    CHECK(next.frame_number() == 2);
    REQUIRE(next.texture_creates().size() == 1);
    CHECK(next.texture_creates()[0].id == 7);
    REQUIRE(next.texture_updates().size() == 2);
    CHECK(next.texture_updates()[0].id == 7);         // the moved update comes first ...
    CHECK(next.texture_updates()[0].data.offset == 8);   // ... and its bytes follow next's own 8
    CHECK(next.texture_updates()[0].data.size == 16);
    CHECK(next.texture_updates()[1].id == 9);
    CHECK(std::memcmp(next.arena().data() + 8, texels, sizeof texels) == 0);
    CHECK(next.texture_destroys() == std::vector<rhi::TextureId>{3});
    CHECK(next.draws().empty());   // the dropped frame's draw is not moved
    CHECK(rhi::validate(next).empty());
}

TEST_CASE("absorb_resources of a frame without texture commands changes nothing") {
    rhi::FrameList dropped;
    dropped.begin_frame(1);
    dropped.present();
    rhi::FrameList next;
    next.begin_frame(2);
    next.present();
    next.absorb_resources(std::move(dropped));
    CHECK(next.commands() == std::vector<rhi::Command>{rhi::Command::BeginFrame, rhi::Command::Present});
    CHECK(next.arena().empty());
}
