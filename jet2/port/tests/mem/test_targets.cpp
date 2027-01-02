// Surface layouts of colour and depth targets, their lifetime in the target pool, and the read-back copy.
#include <doctest.h>

#include <cstring>
#include <string>
#include <vector>

#include "fake_memory.h"
#include "msaa.h"
#include "targets.h"

using namespace jet2gxm;
using jet2gxm::test::FakeMemory;

TEST_CASE("a colour target is linear with a stride of eight pixels") {
    CHECK(colour_layout(640, 480).stride_pixels == 640);
    CHECK(colour_layout(640, 480).bytes == 1228800);
    CHECK(colour_layout(960, 544).bytes == 2088960);
    CHECK(colour_layout(725, 544).stride_pixels == 728);   // the picture without widescreen (device.cpp)
    CHECK(colour_layout(725, 544).bytes == 1584128);
    CHECK(colour_layout(1, 1).stride_pixels == 8);
    CHECK(colour_layout(1, 1).bytes == 256);
}

TEST_CASE("a depth target has 32-sample tiles: a float depth plane, then a stencil plane") {
    const DepthLayout vga = depth_layout(640, 480);
    CHECK(vga.stride_samples == 640);
    CHECK(vga.rows == 480);
    CHECK(vga.stencil_offset == 1228800);
    CHECK(vga.bytes == 1536000);
    const DepthLayout picture = depth_layout(725, 544);
    CHECK(picture.stride_samples == 736);
    CHECK(picture.stencil_offset == 1601536);
    CHECK(picture.bytes == 2001920);
    CHECK(depth_layout(1, 1).bytes == 5120);
    CHECK(picture.stencil_offset % 16 == 0);
}

namespace {
struct Fixture {
    FakeMemory memory;
    GpuArena arena;
    TargetPool pool;
    std::string err;
    Fixture() : arena(memory, spec()), pool(arena) { REQUIRE(arena.init(err)); }
    static ArenaSpec spec() {
        ArenaSpec s;
        s.name = "targets";
        s.primary_bytes = 4u << 20;
        s.granule = 256;
        s.access = MemoryAccess::ReadWrite;
        return s;
    }
};
gpu::TextureDesc target_desc(uint32_t width, uint32_t height, gpu::Format format = gpu::FORMAT_BGRA8) {
    gpu::TextureDesc d;
    d.width = width;
    d.height = height;
    d.format = format;
    d.target = true;
    return d;
}
}  // namespace

TEST_CASE("the pool makes colour and depth targets and frees them after their last frame") {
    Fixture f;
    Target* colour = f.pool.create(target_desc(640, 480), f.err);
    REQUIRE_MESSAGE(colour != nullptr, f.err);
    Target* depth = f.pool.create(target_desc(640, 480, gpu::FORMAT_DEPTH), f.err);
    REQUIRE_MESSAGE(depth != nullptr, f.err);
    CHECK(colour->kind == TargetKind::Colour);
    CHECK(depth->kind == TargetKind::Depth);
    CHECK(depth->depth_msaa.rows == 0);
    CHECK(f.arena.stats().live_bytes == 1228800 + 1536000);

    f.pool.note_use(*colour, 4);
    f.pool.release(colour);
    f.pool.release(depth);   // never used: freed at once
    f.pool.retire(3);
    CHECK(f.arena.stats().live_bytes == 1228800);
    CHECK(f.pool.live_count() == 1);
    f.pool.retire(4);
    CHECK(f.arena.stats().live_bytes == 0);
    CHECK(f.pool.live_count() == 0);
}

// SDK sample api_libgxm/basic/main.c: with 4x the samples double in X and Y, with 2x in Y only.
TEST_CASE("a multisampled depth buffer holds a value a sample") {
    const DepthLayout one = depth_layout(960, 544), two = depth_layout(960, 544, 2), four = depth_layout(960, 544, 4);
    CHECK(one.stride_samples == 960);
    CHECK(one.rows == 544);
    CHECK(two.stride_samples == 960);
    CHECK(two.rows == 1088);
    CHECK(four.stride_samples == 1920);
    CHECK(four.rows == 1088);
    CHECK(four.stencil_offset == 1920 * 1088 * 4);
    CHECK(four.bytes == 4 * one.bytes);
    const DepthLayout boost = depth_layout(770, 580, 4);   // whole tiles of pixels, then doubled
    CHECK(boost.stride_samples == 1600);
    CHECK(boost.rows == 1216);
}

TEST_CASE("a depth buffer asked for with samples is large enough for scenes with them and without") {
    for (const uint32_t samples : {2u, 4u}) {
        Fixture f;
        gpu::TextureDesc desc = target_desc(320, 240, gpu::FORMAT_DEPTH);
        desc.samples = samples;
        Target* depth = f.pool.create(desc, f.err);
        REQUIRE_MESSAGE(depth != nullptr, f.err);
        CHECK(depth->samples == samples);
        CHECK(depth->depth.rows == 256);
        CHECK(depth->depth_msaa.rows == 512);
        CHECK(depth->depth_msaa.stride_samples == (samples == 4 ? 640 : 320));
        CHECK(f.arena.stats().live_bytes == depth_layout(320, 240, samples).bytes);
    }
}

// The sizes device.cpp gives the scene's pictures on a screen of 960x544 (HostSizeOf): the screen's own, a boost's
// (the game's 512x512), its halvings', and the graffiti menu's (the game's 1024x1024).
TEST_CASE("the screen's and a boost's picture have the setting's samples; smaller ones and the graffiti menu's not") {
    CHECK(picture_has_samples(960, 544, 960, 544));
    CHECK(picture_has_samples(768, 580, 960, 544));
    CHECK_FALSE(picture_has_samples(384, 290, 960, 544));
    CHECK_FALSE(picture_has_samples(192, 145, 960, 544));
    CHECK_FALSE(picture_has_samples(1536, 1160, 960, 544));
    // what it would take: more than the 24 MB of video memory that all the targets share
    CHECK(depth_layout(1536, 1160, 4).bytes > 24u * 1024 * 1024);

    CHECK(picture_has_samples(1280, 725, 1280, 725));   // a television's
    CHECK(picture_has_samples(1024, 773, 1280, 725));
    CHECK_FALSE(picture_has_samples(2048, 1546, 1280, 725));
}

TEST_CASE("a colour target is one colour a pixel, whatever samples it asks for") {
    Fixture f;
    gpu::TextureDesc d = target_desc(64, 64);
    d.samples = 4;
    Target* target = f.pool.create(d, f.err);
    REQUIRE(target != nullptr);
    CHECK(target->memory.bytes == colour_layout(64, 64).bytes);
}

TEST_CASE("targets that are not BGRA8 or depth, or not 2D, or too large are refused") {
    Fixture f;
    CHECK(f.pool.create(target_desc(64, 64, gpu::FORMAT_FLOAT16), f.err) == nullptr);
    CHECK(f.err.find("HDR") != std::string::npos);
    CHECK(f.pool.create(target_desc(64, 64, gpu::FORMAT_BC1), f.err) == nullptr);
    CHECK(f.pool.create(target_desc(4097, 4, gpu::FORMAT_BGRA8), f.err) == nullptr);
    CHECK(f.pool.create(target_desc(0, 4), f.err) == nullptr);
    gpu::TextureDesc cube = target_desc(64, 64);
    cube.kind = gpu::KIND_CUBE;
    CHECK(f.pool.create(cube, f.err) == nullptr);
    gpu::TextureDesc sampled = target_desc(64, 64);
    sampled.target = false;
    CHECK(f.pool.create(sampled, f.err) == nullptr);
    CHECK(f.pool.create(target_desc(2048, 2048), f.err) == nullptr);   // 16 MiB does not fit
    CHECK(f.pool.live_count() == 0);
}

TEST_CASE("reading a colour target drops the stride and keeps the top row first") {
    const ColourLayout layout = colour_layout(3, 2);
    std::vector<uint8_t> surface(layout.bytes, 0xFF);
    for (uint32_t y = 0; y < 2; ++y)
        for (uint32_t x = 0; x < 3; ++x) {
            const uint32_t value = y * 10 + x;
            std::memcpy(&surface[(y * layout.stride_pixels + x) * 4], &value, 4);
        }
    std::vector<uint8_t> out;
    read_colour(layout, surface.data(), out);
    REQUIRE(out.size() == 24);
    uint32_t pixels[6];
    std::memcpy(pixels, out.data(), 24);
    CHECK(std::vector<uint32_t>(pixels, pixels + 6) == std::vector<uint32_t>{0, 1, 2, 10, 11, 12});
}
