// The SDL GPU backend (spec M3a-D3, M3b §4.2, §4.7) on a real, hidden window. A machine without Direct3D 12 cannot
// create the device (risk M3b-R5); each test then reports why and skips instead of failing. The frame probe is how
// these tests see what was drawn: its log line, and the BMP it saves.
#include <SDL3/SDL.h>
#include <doctest/doctest.h>
#include <rhi/rhi.h>
#include <xplat/xplat.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "rhi_test_helpers.h"

namespace {

// A hidden window and the SDL GPU backend on it. `lines` collects what the backend logs (the probe lines).
struct GpuFixture {
    xplat_window* window = nullptr;
    std::unique_ptr<rhi::Backend> backend;
    std::vector<std::string> lines;

    explicit GpuFixture(rhi::SdlGpuOptions options = {}) {
        window = xplat_window_create("jsrf sdlgpu test", 64, 64, 1);
        REQUIRE_MESSAGE(window, xplat_last_error());
        options.log = [this](const std::string& line) { lines.push_back(line); };
        std::string err;
        backend = rhi::create_sdlgpu_backend(window, options, err);
        if (!backend) MESSAGE("SDL GPU unavailable, skipping: " << err);
    }
    ~GpuFixture() {
        backend.reset();
        xplat_window_destroy(window);
    }
    GpuFixture(const GpuFixture&) = delete;
    GpuFixture& operator=(const GpuFixture&) = delete;

    void run(const rhi::FrameList& frame) {
        std::string err;
        CHECK_MESSAGE(backend->execute(frame, err), err);
    }
};

rhi::ClearOp color_clear(float r, float g, float b) {
    rhi::ClearOp clear;
    clear.color = true;
    clear.rgba[0] = r;
    clear.rgba[1] = g;
    clear.rgba[2] = b;
    clear.depth = true;
    clear.stencil = true;
    return clear;
}

// A frame: `before` records ahead of the pass (texture commands), `inside` within a pass that begins with `clear`.
template <typename Before, typename Inside>
rhi::FrameList frame(uint64_t n, const rhi::ClearOp& clear, Before before, Inside inside) {
    rhi::FrameList f;
    f.begin_frame(n);
    before(f);
    f.begin_pass(rhi::Target::Backbuffer, clear);
    inside(f);
    f.end_pass();
    f.present();
    return f;
}

void nothing(rhi::FrameList&) {}

// A fresh folder for saved probe images, removed when the test ends.
struct TempDir {
    std::filesystem::path path;
    explicit TempDir(const char* name) {
        path = std::filesystem::temp_directory_path() / (std::string(name) + "_" + std::to_string(SDL_GetTicksNS()));
        std::filesystem::create_directories(path);
    }
    ~TempDir() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

// The RGB of pixel (x, y) of a saved probe image.
struct Rgb {
    int r, g, b;
};
Rgb bmp_pixel(const std::filesystem::path& file, int x, int y) {
    SDL_Surface* surface = SDL_LoadBMP(file.string().c_str());
    REQUIRE_MESSAGE(surface, SDL_GetError());
    Uint8 r = 0, g = 0, b = 0, a = 0;
    CHECK(SDL_ReadSurfacePixel(surface, x, y, &r, &g, &b, &a));
    SDL_DestroySurface(surface);
    return Rgb{r, g, b};
}

}  // namespace

TEST_CASE("the SDL GPU backend clears and presents frames to a window, on Direct3D 12") {
    GpuFixture gpu;
    if (!gpu.backend) return;
    CHECK(std::string(gpu.backend->name()) == "direct3d12");   // DXBC only pins Direct3D 12 (spec M3b-D3)
    for (uint64_t n = 1; n <= 3; ++n) gpu.run(frame(n, color_clear(0, 0.25f * float(n), 0), nothing, nothing));
    rhi::FrameList bad;
    bad.present();
    std::string err;
    CHECK_FALSE(gpu.backend->execute(bad, err));   // validation runs before the GPU sees anything
    CHECK(err == "a frame must start with BeginFrame");
}

TEST_CASE("a frame that only clears probes as 0% different from its clear colour") {
    rhi::SdlGpuOptions options;
    options.probe_frames = {2};
    GpuFixture gpu(options);
    if (!gpu.backend) return;
    // 64/255, 128/255, 192/255: exact bytes 0x40, 0x80, 0xC0, so no rounding question.
    const rhi::ClearOp clear = color_clear(64 / 255.0f, 128 / 255.0f, 192 / 255.0f);
    gpu.run(frame(1, clear, nothing, nothing));
    gpu.run(frame(2, clear, nothing, nothing));
    CHECK(gpu.lines == std::vector<std::string>{"probe frame 2: 0.0% differs from clear 4080c0, 1 colours"});
}

TEST_CASE("a probe listed for a frame that never arrives runs at the next executed frame") {
    rhi::SdlGpuOptions options;
    options.probe_frames = {5};
    GpuFixture gpu(options);
    if (!gpu.backend) return;
    gpu.run(frame(3, color_clear(0, 0, 0), nothing, nothing));
    gpu.run(frame(7, color_clear(0, 0, 0), nothing, nothing));
    gpu.run(frame(8, color_clear(0, 0, 0), nothing, nothing));
    CHECK(gpu.lines == std::vector<std::string>{"probe frame 7: 0.0% differs from clear 000000, 1 colours"});
}

TEST_CASE("a textured pre-transformed triangle shows its texture, and the probe saves the image") {
    TempDir dir("jsrf_probe_test");
    rhi::SdlGpuOptions options;
    options.probe_frames = {1};
    options.probe_dir = dir.path.string();
    GpuFixture gpu(options);
    if (!gpu.backend) return;

    // A 2x2 texture: red, green on the top row; blue, white below.
    const uint8_t texels[16] = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255};
    // A full-screen triangle whose UVs map the [-1, 1] square onto [0, 1]: u = (x + 1) / 2, v = (1 - y) / 2.
    struct TexturedVertex {
        float position[4];
        float uv[2];
    };
    const TexturedVertex vertices[3] = {{{-1, -1, 0.5f, 1}, {0, 1}}, {{-1, 3, 0.5f, 1}, {0, -1}}, {{3, -1, 0.5f, 1}, {2, 1}}};
    gpu.run(frame(
        1, color_clear(0, 0, 0),
        [&](rhi::FrameList& f) {
            f.create_texture(1, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 2, 2, 1});
            f.update_texture(1, 0, f.append(texels, sizeof texels));
        },
        [&](rhi::FrameList& f) {
            rhi::DrawCall d;
            d.program.vertex = rhi::VertexMode::PreTransformed;
            d.program.stages[0] = {rhi::StageOp::SelectArg1, rhi::StageArg::Texture, rhi::StageArg::Current,
                                   rhi::StageOp::SelectArg1, rhi::StageArg::Texture, rhi::StageArg::Current};
            d.layout.stride = sizeof(TexturedVertex);
            d.layout.count = 2;
            d.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
            d.layout.attributes[1] = {rhi::AttribSlot::Tex0, rhi::AttribType::Float2, 16};
            d.textures[0].texture = 1;
            d.textures[0].sampler.min = d.textures[0].sampler.mag = rhi::Filter::Point;
            d.textures[0].sampler.u = d.textures[0].sampler.v = rhi::AddressMode::Clamp;
            d.vertices = f.append(vertices, sizeof vertices);
            d.count = 3;
            f.draw(d);
        }));
    CHECK(gpu.lines == std::vector<std::string>{"probe frame 1: 100.0% differs from clear 000000, 4 colours"});
    const std::filesystem::path bmp = dir.path / "frame_1.bmp";
    REQUIRE(std::filesystem::exists(bmp));
    const Rgb top_left = bmp_pixel(bmp, 160, 120);
    CHECK(top_left.r == 255);
    CHECK(top_left.g == 0);
    CHECK(top_left.b == 0);
    const Rgb bottom_left = bmp_pixel(bmp, 160, 360);
    CHECK(bottom_left.b == 255);
    CHECK(bottom_left.r == 0);

    // The texture lives on into later frames until a frame destroys it.
    gpu.run(frame(2, color_clear(0, 0, 0), [](rhi::FrameList& f) { f.destroy_texture(1); }, nothing));
    rhi::FrameList uses_destroyed = frame(3, color_clear(0, 0, 0), nothing, [](rhi::FrameList& f) {
        rhi::DrawCall d = rhi_test::color_draw(f, rhi_test::full_screen_triangle(1, 1, 1, 1));
        d.textures[0].texture = 1;
        f.draw(d);
    });
    std::string err;
    CHECK_FALSE(gpu.backend->execute(uses_destroyed, err));
    CHECK(err == "Draw binds texture 1, which does not exist");
}

TEST_CASE("a fixed-function indexed quad draws its D3DCOLOR diffuse") {
    TempDir dir("jsrf_probe_test");
    rhi::SdlGpuOptions options;
    options.probe_frames = {1};
    options.probe_dir = dir.path.string();
    GpuFixture gpu(options);
    if (!gpu.backend) return;

    // FVF 0x042 (XYZ | DIFFUSE): a float3 position and a D3DCOLOR. 0xFFFF0000 is opaque red, stored B, G, R, A.
    struct FvfVertex {
        float xyz[3];
        uint32_t color;
    };
    const FvfVertex quad[4] = {{{-1, -1, 0.5f}, 0xFFFF0000u}, {{-1, 1, 0.5f}, 0xFFFF0000u},
                               {{1, -1, 0.5f}, 0xFFFF0000u},  {{1, 1, 0.5f}, 0xFFFF0000u}};
    const uint16_t indices[6] = {0, 1, 2, 2, 1, 3};
    gpu.run(frame(1, color_clear(0, 0, 0), nothing, [&](rhi::FrameList& f) {
        rhi::DrawCall d;
        d.program.vertex = rhi::VertexMode::FixedFunction;
        d.program.stages[0] = {rhi::StageOp::SelectArg1, rhi::StageArg::Diffuse, rhi::StageArg::Current,
                               rhi::StageOp::SelectArg1, rhi::StageArg::Diffuse, rhi::StageArg::Current};
        d.layout.stride = sizeof(FvfVertex);
        d.layout.count = 2;
        d.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float3, 0};
        d.layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::UByte4Norm, 12};
        // WORLD·VIEW·PROJECTION = identity: the positions are already clip space.
        const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        std::copy(identity, identity + 16, d.vertex_uniforms.world_view_proj);
        d.vertices = f.append(quad, sizeof quad);
        d.indices = f.append(indices, sizeof indices);
        d.count = 6;
        f.draw(d);
    }));
    CHECK(gpu.lines == std::vector<std::string>{"probe frame 1: 100.0% differs from clear 000000, 1 colours"});
    const Rgb centre = bmp_pixel(dir.path / "frame_1.bmp", 320, 240);
    CHECK(centre.r == 255);   // the shader turned B, G, R, A back into red
    CHECK(centre.g == 0);
    CHECK(centre.b == 0);
}

TEST_CASE("a clear inside a pass replaces earlier draws for what it names and keeps the rest") {
    rhi::SdlGpuOptions options;
    options.probe_frames = {1, 2};
    GpuFixture gpu(options);
    if (!gpu.backend) return;
    // Frame 1: red everywhere, then a colour clear to green: the whole image is green, the last colour clear.
    gpu.run(frame(1, color_clear(0, 0, 0), nothing, [](rhi::FrameList& f) {
        f.draw(rhi_test::color_draw(f, rhi_test::full_screen_triangle(1, 0, 0, 1)));
        f.clear(color_clear(0, 1, 0));
    }));
    // Frame 2: red everywhere, then a depth-and-stencil clear (the title's mid-frame 0x03 clear, survey §1): red stays.
    gpu.run(frame(2, color_clear(0, 0, 0), nothing, [](rhi::FrameList& f) {
        f.draw(rhi_test::color_draw(f, rhi_test::full_screen_triangle(1, 0, 0, 1)));
        rhi::ClearOp depth_stencil;
        depth_stencil.depth = true;
        depth_stencil.stencil = true;
        f.clear(depth_stencil);
    }));
    CHECK(gpu.lines == std::vector<std::string>{"probe frame 1: 0.0% differs from clear 00ff00, 1 colours",
                                                "probe frame 2: 100.0% differs from clear 000000, 1 colours"});
}
