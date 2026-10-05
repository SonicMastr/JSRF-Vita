// The frame probe's statistics and log line (spec M3b §4.7, M3b-D10), as pure functions.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include <vector>

TEST_CASE("probe_image counts pixels that differ from the clear colour, and distinct colours") {
    const float black[4] = {0, 0, 0, 1};
    // Four pixels: black, black (alpha 7, which is not compared), red, and blue 1.
    const uint8_t pixels[16] = {0, 0, 0, 255, 0, 0, 0, 7, 255, 0, 0, 255, 0, 0, 1, 255};
    const rhi::ProbeResult r = rhi::probe_image(pixels, 2, 2, black);
    CHECK(r.differs_percent == 50.0);   // 2 of 4
    CHECK(r.colours == 3);              // black, red, (0, 0, 1)
    CHECK(rhi::format_probe_line(12, r, black) == "probe frame 12: 50.0% differs from clear 000000, 3 colours");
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
    CHECK(rhi::format_probe_line(2700, r, clear) == "probe frame 2700: 0.0% differs from clear 4080c0, 1 colours");
}

TEST_CASE("format_probe_line clamps the clear colour and prints one decimal") {
    const float out_of_range[4] = {2.0f, -1.0f, 1.0f, 1.0f};
    rhi::ProbeResult r{};
    r.differs_percent = 100.0 / 3.0;   // 33.333...
    r.colours = 812;
    CHECK(rhi::format_probe_line(1, r, out_of_range) == "probe frame 1: 33.3% differs from clear ff00ff, 812 colours");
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
