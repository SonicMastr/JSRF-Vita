// Backend::read_color_image (M17-D18, FrameList recording): the colour a backend holds, read back between frames.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include <string>
#include <vector>

#include "rhi_test_helpers.h"

namespace {

using rhi::ColorImage;

const rhi::TextureDesc kTarget{rhi::TextureFormat::RGBA8, 64, 32, 1, rhi::TextureUsage::ColorTarget};

// The pixel (x, y) of an image as four bytes.
std::vector<int> pixel(const ColorImage& image, uint32_t x, uint32_t y) {
    const uint8_t* p = image.rgba.data() + (size_t(y) * image.width + x) * 4;
    return {p[0], p[1], p[2], p[3]};
}

// A frame whose first pass clears the 64x32 target 10 to (0, 0, 1, 1) and covers its upper-left half with a red
// triangle (clip space: top-left, top-right and bottom-left corners; D3D's row 0 is the top), then clears the back
// buffer to (0, 1, 0, 1).
rhi::FrameList frame_with_target(uint64_t number, bool create) {
    rhi::FrameList f;
    f.begin_frame(number);
    if (create) f.create_texture(10, kTarget);
    rhi::ClearOp blue;
    blue.color = true; blue.rgba[0] = 0; blue.rgba[1] = 0; blue.rgba[2] = 1; blue.rgba[3] = 1;
    f.begin_pass(rhi::Target{10, 0}, blue);
    rhi::DrawCall d = rhi_test::color_draw(f, {{{-1, 1, 0.5f, 1}, {1, 0, 0, 1}}, {{1, 1, 0.5f, 1}, {1, 0, 0, 1}},
                                              {{-1, -1, 0.5f, 1}, {1, 0, 0, 1}}});
    d.viewport = {0, 0, 64, 32, 0, 1};
    f.draw(d);
    f.end_pass();
    rhi::ClearOp green;
    green.color = true; green.rgba[0] = 0; green.rgba[1] = 1; green.rgba[2] = 0; green.rgba[3] = 1;
    f.begin_pass(rhi::Target::Backbuffer, green);
    f.end_pass();
    f.present();
    return f;
}

}  // namespace

TEST_CASE("a backend that keeps no readable colour refuses, naming itself, and leaves the image alone") {
    rhi::NullBackend backend;
    ColorImage image;
    image.width = 7;
    std::string err;
    CHECK_FALSE(backend.read_color_image(0, image, err));
    CHECK(err == "the null renderer cannot read back colour");
    CHECK(image.width == 7);
    CHECK(image.rgba.empty());
}

TEST_CASE("GLES2 reads back the back buffer and a colour target, rows top first") {
    rhi_test::Gles2Session session;
    if (!session.available()) return;
    rhi::Backend& backend = session.backend();
    std::string err;
    REQUIRE_MESSAGE(backend.execute(frame_with_target(1, true), err), err);

    ColorImage screen;
    REQUIRE_MESSAGE(backend.read_color_image(0, screen, err), err);
    CHECK(screen.width == 640);
    CHECK(screen.height == 480);
    REQUIRE(screen.rgba.size() == size_t(640) * 480 * 4);
    CHECK(pixel(screen, 0, 0) == std::vector<int>{0, 255, 0, 255});
    CHECK(pixel(screen, 639, 479) == std::vector<int>{0, 255, 0, 255});

    ColorImage target;
    REQUIRE_MESSAGE(backend.read_color_image(10, target, err), err);
    CHECK(target.width == 64);
    CHECK(target.height == 32);
    REQUIRE(target.rgba.size() == size_t(64) * 32 * 4);
    CHECK(pixel(target, 2, 2) == std::vector<int>{255, 0, 0, 255});     // inside the triangle: the top row's left
    CHECK(pixel(target, 61, 29) == std::vector<int>{0, 0, 255, 255});   // outside it: the clear colour, bottom right

    // The reads changed nothing: the next frame draws as if they had not happened.
    REQUIRE_MESSAGE(backend.execute(frame_with_target(2, false), err), err);
    ColorImage again;
    REQUIRE_MESSAGE(backend.read_color_image(10, again, err), err);
    CHECK(again.rgba == target.rgba);
}

TEST_CASE("GLES2 refuses a texture that is not a live colour target") {
    rhi_test::Gles2Session session;
    if (!session.available()) return;
    rhi::Backend& backend = session.backend();
    std::string err;
    ColorImage image;
    CHECK_FALSE(backend.read_color_image(99, image, err));
    CHECK(err == "texture 99 is not a live colour target");
    rhi::FrameList f;
    f.begin_frame(1);
    f.create_texture(5, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 4, 4, 1});
    f.begin_pass(rhi::Target::Backbuffer, rhi::ClearOp{});
    f.end_pass();
    f.present();
    REQUIRE_MESSAGE(backend.execute(f, err), err);
    CHECK_FALSE(backend.read_color_image(5, image, err));
    CHECK(err == "texture 5 is not a live colour target");
    CHECK(image.rgba.empty());
}
