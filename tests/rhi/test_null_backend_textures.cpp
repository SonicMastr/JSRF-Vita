// The null backend's M3b statistics and its texture checks across frames (spec M3b §4.2, §5.1).
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include "rhi_test_helpers.h"

namespace {

const rhi::TextureDesc kTwoByTwo{rhi::TextureFormat::RGBA8, 2, 2, 2};   // levels: 2x2 (16 bytes) and 1x1 (4 bytes)

// One frame: `record` adds commands between BeginFrame and the pass, `draw` adds commands inside the pass.
template <typename Record, typename Draw>
rhi::FrameList frame(uint64_t n, Record record, Draw draw) {
    rhi::FrameList f;
    f.begin_frame(n);
    record(f);
    f.begin_pass(rhi::Target::Backbuffer, {});
    draw(f);
    f.end_pass();
    f.present();
    return f;
}

void nothing(rhi::FrameList&) {}

}  // namespace

TEST_CASE("the null backend counts draws, clears, uploads and live textures") {
    auto backend = rhi::create_null_backend();
    std::string err;
    const uint8_t level0[16] = {}, level1[4] = {};
    rhi::FrameList first = frame(
        1,
        [&](rhi::FrameList& f) {
            f.create_texture(1, kTwoByTwo);
            f.update_texture(1, 0, f.append(level0, sizeof level0));
            f.update_texture(1, 1, f.append(level1, sizeof level1));
            f.create_texture(2, kTwoByTwo);
        },
        [](rhi::FrameList& f) {
            f.clear(rhi::ClearOp{});
            rhi::DrawCall d = rhi_test::color_draw(f, rhi_test::full_screen_triangle(0, 1, 0, 1));
            d.textures[0].texture = 1;   // bound but unread: allowed, and it must exist
            f.draw(d);
            f.draw(rhi_test::color_draw(f, rhi_test::full_screen_triangle(0, 0, 1, 1)));
        });
    REQUIRE_MESSAGE(backend->execute(first, err), err);
    CHECK(backend->stats().draws == 2);
    CHECK(backend->stats().clears == 1);
    CHECK(backend->stats().texture_uploads == 2);
    CHECK(backend->stats().textures_alive == 2);
    REQUIRE(backend->stats().last_draws.size() == 2);
    CHECK(backend->stats().last_draws[0].textures[0].texture == 1);

    rhi::FrameList second = frame(2, [](rhi::FrameList& f) { f.destroy_texture(2); }, nothing);
    REQUIRE_MESSAGE(backend->execute(second, err), err);
    CHECK(backend->stats().draws == 2);   // totals over every frame
    CHECK(backend->stats().textures_alive == 1);
    CHECK(backend->stats().last_draws.empty());
}

TEST_CASE("the null backend refuses texture commands that do not match earlier frames") {
    auto backend = rhi::create_null_backend();
    std::string err;
    const uint8_t level0[16] = {};
    REQUIRE(backend->execute(frame(1, [](rhi::FrameList& f) { f.create_texture(1, kTwoByTwo); }, nothing), err));

    SUBCASE("create an existing id") {
        CHECK_FALSE(backend->execute(frame(2, [](rhi::FrameList& f) { f.create_texture(1, kTwoByTwo); }, nothing), err));
        CHECK(err == "CreateTexture of texture 1, which already exists");
    }
    SUBCASE("update an unknown id") {
        CHECK_FALSE(backend->execute(
            frame(2, [&](rhi::FrameList& f) { f.update_texture(9, 0, f.append(level0, sizeof level0)); }, nothing), err));
        CHECK(err == "UpdateTexture of texture 9, which does not exist");
    }
    SUBCASE("update a level that does not exist") {
        CHECK_FALSE(backend->execute(
            frame(2, [&](rhi::FrameList& f) { f.update_texture(1, 2, f.append(level0, sizeof level0)); }, nothing), err));
        CHECK(err == "UpdateTexture of texture 1: no mip level 2");
    }
    SUBCASE("update with the wrong size") {
        CHECK_FALSE(backend->execute(
            frame(2, [&](rhi::FrameList& f) { f.update_texture(1, 1, f.append(level0, sizeof level0)); }, nothing), err));
        CHECK(err == "UpdateTexture of texture 1 mip 1: 16 bytes, expected 4");
    }
    SUBCASE("draw with an unknown texture") {
        CHECK_FALSE(backend->execute(frame(2, nothing,
                                           [](rhi::FrameList& f) {
                                               rhi::DrawCall d =
                                                   rhi_test::color_draw(f, rhi_test::full_screen_triangle(1, 1, 1, 1));
                                               d.textures[1].texture = 8;
                                               f.draw(d);
                                           }),
                                     err));
        CHECK(err == "Draw binds texture 8, which does not exist");
    }
    SUBCASE("destroy twice, then create the id again") {
        REQUIRE(backend->execute(frame(2, [](rhi::FrameList& f) { f.destroy_texture(1); }, nothing), err));
        CHECK_FALSE(backend->execute(frame(3, [](rhi::FrameList& f) { f.destroy_texture(1); }, nothing), err));
        CHECK(err == "DestroyTexture of texture 1, which does not exist");
        CHECK_FALSE(backend->execute(frame(4, [](rhi::FrameList& f) { f.create_texture(1, kTwoByTwo); }, nothing), err));
        CHECK(err == "CreateTexture of texture 1, which was destroyed (ids are never reused)");
    }
    SUBCASE("a refused frame changes nothing") {
        // The create of 5 comes before the bad update, but the whole frame is refused, so 5 does not exist after it.
        CHECK_FALSE(backend->execute(frame(2,
                                           [&](rhi::FrameList& f) {
                                               f.create_texture(5, kTwoByTwo);
                                               f.update_texture(9, 0, f.append(level0, sizeof level0));
                                           },
                                           nothing),
                                     err));
        CHECK(backend->stats().textures_alive == 1);
        CHECK(backend->execute(frame(3, [](rhi::FrameList& f) { f.create_texture(5, kTwoByTwo); }, nothing), err));
    }
}
