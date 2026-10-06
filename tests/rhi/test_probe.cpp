// The frame probe's statistics and log line (spec M3b §4.7, M3b-D10; the dHash, spec M5-D6), as pure functions.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include <cstdint>
#include <vector>

TEST_CASE("probe_image counts pixels that differ from the clear colour, and distinct colours") {
    const float black[4] = {0, 0, 0, 1};
    // Four pixels: black, black (alpha 7, which is not compared), red, and blue 1.
    const uint8_t pixels[16] = {0, 0, 0, 255, 0, 0, 0, 7, 255, 0, 0, 255, 0, 0, 1, 255};
    const rhi::ProbeResult r = rhi::probe_image(pixels, 2, 2, black);
    CHECK(r.differs_percent == 50.0);   // 2 of 4
    CHECK(r.colours == 3);              // black, red, (0, 0, 1)
    CHECK(rhi::format_probe_line(12, r, black) ==
          "probe frame 12: 50.0% differs from clear 000000, 3 colours, dhash 0000000000000000");
}

TEST_CASE("probe_image tells apart colours that differ in any one bit of any channel") {
    const float black[4] = {0, 0, 0, 1};
    // RGB 000000, 00003F, 000040, 00007F, 000080, 010000, 800000, FFFFFF, FFFFFE, then 000040 again: 9 colours. Blue
    // 3F/40 and 7F/80 sit on either side of 64- and 128-colour boundaries, red on the top bits.
    const uint8_t rgb[10][3] = {{0, 0, 0},    {0, 0, 0x3F}, {0, 0, 0x40},    {0, 0, 0x7F},    {0, 0, 0x80},
                                {1, 0, 0},    {0x80, 0, 0}, {255, 255, 255}, {255, 255, 254}, {0, 0, 0x40}};
    std::vector<uint8_t> pixels;
    for (const auto& p : rgb) pixels.insert(pixels.end(), {p[0], p[1], p[2], 255});
    const rhi::ProbeResult r = rhi::probe_image(pixels.data(), 10, 1, black);
    CHECK(r.colours == 9);
    CHECK(r.differs_percent == 90.0);   // all but the first
}

TEST_CASE("probe_image rounds the clear colour to the bytes the target stores") {
    // 64/255, 128/255 and 192/255 are stored as the bytes 0x40, 0x80 and 0xC0.
    const float clear[4] = {64 / 255.0f, 128 / 255.0f, 192 / 255.0f, 1};
    std::vector<uint8_t> image(4 * 6, 0);   // 3 x 2 pixels
    for (size_t i = 0; i < image.size(); i += 4) {
        image[i] = 0x40;
        image[i + 1] = 0x80;
        image[i + 2] = 0xC0;
    }
    const rhi::ProbeResult r = rhi::probe_image(image.data(), 3, 2, clear);
    CHECK(r.differs_percent == 0.0);
    CHECK(r.colours == 1);
    CHECK(rhi::format_probe_line(2700, r, clear) ==
          "probe frame 2700: 0.0% differs from clear 4080c0, 1 colours, dhash 0000000000000000");
}

TEST_CASE("format_probe_line clamps the clear colour and prints one decimal") {
    const float out_of_range[4] = {2.0f, -1.0f, 1.0f, 1.0f};
    rhi::ProbeResult r{};
    r.differs_percent = 100.0 / 3.0;   // 33.333...
    r.colours = 812;
    r.dhash = 0x0123456789ABCDEFull;
    CHECK(rhi::format_probe_line(1, r, out_of_range) ==
          "probe frame 1: 33.3% differs from clear ff00ff, 812 colours, dhash 0123456789abcdef");
}

namespace {

// A width x height RGBA8 image of one grey level per pixel, from `level(x, y)`.
template <typename Level>
std::vector<uint8_t> grey_image(uint32_t width, uint32_t height, Level level) {
    std::vector<uint8_t> image;
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            const uint8_t g = level(x, y);
            image.insert(image.end(), {g, g, g, 255});
        }
    }
    return image;
}

}  // namespace

TEST_CASE("the dHash sets bit 8 * row + column when that cell is brighter than its right neighbour (spec M5-D6)") {
    const float black[4] = {0, 0, 0, 1};
    // A 9x8 image is its own grid: one pixel per cell.
    const std::vector<uint8_t> flat = grey_image(9, 8, [](uint32_t, uint32_t) { return uint8_t(100); });
    CHECK(rhi::probe_image(flat.data(), 9, 8, black).dhash == 0);   // equal neighbours set no bit
    const std::vector<uint8_t> first = grey_image(9, 8, [](uint32_t x, uint32_t y) {
        return uint8_t(x == 0 && y == 0 ? 200 : 100);   // row 0: cell 0 brighter than cell 1
    });
    CHECK(rhi::probe_image(first.data(), 9, 8, black).dhash == 1);
    const std::vector<uint8_t> last = grey_image(9, 8, [](uint32_t x, uint32_t y) {
        return uint8_t(x == 8 && y == 7 ? 0 : 100);     // row 7: cell 7 brighter than the dark cell 8
    });
    CHECK(rhi::probe_image(last.data(), 9, 8, black).dhash == (uint64_t(1) << 63));
    const std::vector<uint8_t> darker = grey_image(9, 8, [](uint32_t x, uint32_t) { return uint8_t(250 - 20 * x); });
    CHECK(rhi::probe_image(darker.data(), 9, 8, black).dhash == ~uint64_t(0));
    const std::vector<uint8_t> brighter = grey_image(9, 8, [](uint32_t x, uint32_t) { return uint8_t(20 * x); });
    CHECK(rhi::probe_image(brighter.data(), 9, 8, black).dhash == 0);
}

TEST_CASE("the dHash averages the luminance of each cell of a 640x480 frame") {
    const float black[4] = {0, 0, 0, 1};
    // Cell column c covers x in [c * 640 / 9, (c + 1) * 640 / 9): column 0 is x 0-70, column 1 is x 71-141. Only x 70 is
    // bright, so column 0 averages brighter than column 1 in every row, and no other cell differs from its neighbour.
    const std::vector<uint8_t> line = grey_image(640, 480, [](uint32_t x, uint32_t) { return uint8_t(x == 70 ? 255 : 0); });
    CHECK(rhi::probe_image(line.data(), 640, 480, black).dhash == 0x0101010101010101ull);
    // Luminance weighs green most: pure green (587) beats pure red (299) and blue (114), so green-left-of-red sets the
    // bits and red-left-of-green does not.
    const std::vector<uint8_t> green_red = [] {
        std::vector<uint8_t> image;
        for (uint32_t y = 0; y < 8; ++y) {
            for (uint32_t x = 0; x < 9; ++x) {
                if (x % 2 == 0) image.insert(image.end(), {0, 255, 0, 255});
                else image.insert(image.end(), {255, 0, 0, 255});
            }
        }
        return image;
    }();
    CHECK(rhi::probe_image(green_red.data(), 9, 8, black).dhash == 0x5555555555555555ull);
}

TEST_CASE("last_color_clear finds the frame's last colour clear in command order") {
    rhi::FrameList f;
    f.begin_frame(1);
    rhi::ClearOp red;
    red.color = true;
    red.rgba[0] = 1;
    red.rgba[1] = red.rgba[2] = 0;
    f.begin_pass(rhi::Target::Backbuffer, red);
    rhi::ClearOp green = red;
    green.rgba[0] = 0;
    green.rgba[1] = 1;
    f.clear(green);
    rhi::ClearOp depth_only;
    depth_only.depth = true;
    f.clear(depth_only);   // clears no colour, so green stays the last colour clear
    f.end_pass();
    f.present();
    float rgba[4] = {};
    rhi::last_color_clear(f, rgba);
    CHECK(rgba[0] == 0.0f);
    CHECK(rgba[1] == 1.0f);
    CHECK(rgba[2] == 0.0f);

    rhi::FrameList none;
    none.begin_frame(2);
    none.begin_pass(rhi::Target::Backbuffer, depth_only);
    none.end_pass();
    none.present();
    rhi::last_color_clear(none, rgba);
    CHECK(rgba[0] == 0.0f);   // opaque black when the frame clears no colour
    CHECK(rgba[1] == 0.0f);
    CHECK(rgba[2] == 0.0f);
    CHECK(rgba[3] == 1.0f);
}
