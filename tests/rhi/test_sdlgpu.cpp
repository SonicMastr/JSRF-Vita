// The GPU backends on a real, hidden window: SDL GPU (spec M3a-D3, M3b §4.2, §4.7) and OpenGL ES 2.0 (spec M13 §3,
// M15). Each scene runs on both, as a doctest test-case template over the two, and must draw the same: the GLES2
// backend is the Vita's, and these desktop runs are its check against the reference. A machine without Direct3D 12, or
// without an OpenGL ES 2.0 driver, cannot create that backend (risk M3b-R5); its tests then report why and skip instead
// of failing. The frame probe is how these tests see what was drawn: its log line, and the BMP it saves.
#include <SDL3/SDL.h>
#include <doctest/doctest.h>
#include <rhi/rhi.h>
#include <xplat/xplat.h>
#include <xshader/combiner.h>
#include <rhi/vertex_payload.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

#include "rhi_test_helpers.h"
#include "sdlgpu/frame_upload.h"

namespace {

// A probe line without its ", dhash <h>" ending (spec M5-D6). These tests are about what is drawn; the dHash has its
// own tests (test_probe.cpp) and is checked here only where a test asks for it.
std::string without_dhash(const std::string& line) {
    const size_t at = line.find(", dhash ");
    return at == std::string::npos ? line : line.substr(0, at);
}

// The backends a scene runs on, as the types of doctest's TEST_CASE_TEMPLATE.
enum class BackendKind { SdlGpu, Gles2 };
struct SdlGpuApi {
    static constexpr BackendKind kind = BackendKind::SdlGpu;
};
struct Gles2Api {
    static constexpr BackendKind kind = BackendKind::Gles2;
};

const char* backend_label(BackendKind kind) {
    return kind == BackendKind::SdlGpu ? "SDL GPU" : "GLES2";
}

// What a backend logs for a scene whose first draw is PreTransformed and whose probes log `probes`. Spec M16-D2a lets
// only FixedFunction draws admit a specialized GLES2 stage program; a PreTransformed draw with a key none admitted
// draws with the generic stage shader (the same pixels) and the backend names that policy once, at the first such
// draw, ahead of that frame's probe. SDL GPU has no specialized programs and logs the probes alone.
std::vector<std::string> pretransformed_lines(BackendKind kind, std::vector<std::string> probes) {
    if (kind == BackendKind::Gles2)
        probes.insert(probes.begin(), "GLES2 stage fallback: stage admission reserved for fixed-function draws (total 1)");
    return probes;
}

// A hidden window and a GPU backend on it. `lines` collects what the backend logs (the probe lines) without their
// dHash, which `dhashes` keeps (16 hex digits each).
struct GpuFixture {
    xplat_window* window = nullptr;
    std::unique_ptr<rhi::Backend> backend;
    std::vector<std::string> lines;
    std::vector<std::string> dhashes;

    explicit GpuFixture(BackendKind kind, rhi::GpuOptions options = {}) {
        // The GLES2 backend needs a window made for an OpenGL ES context (xplat_window_create_ex).
        uint32_t flags = XPLAT_WINDOW_HIDDEN;
        if (kind == BackendKind::Gles2) flags |= XPLAT_WINDOW_OPENGL_ES;
        window = xplat_window_create_ex("jsrf gpu test", 64, 64, flags);
        REQUIRE_MESSAGE(window, xplat_last_error());
        options.log = [this](const std::string& line) {
            lines.push_back(without_dhash(line));
            const size_t at = line.find(", dhash ");
            if (at != std::string::npos) dhashes.push_back(line.substr(at + 8));
        };
        std::string err;
        backend = kind == BackendKind::SdlGpu ? rhi::create_sdlgpu_backend(window, options, err)
                                              : rhi::create_gles2_backend(window, options, err);
        if (backend) return;
        if (kind == BackendKind::Gles2 && !rhi_test::gles2_unavailable(err)) {
            FAIL_CHECK("the GLES2 backend failed on a working driver: " << err);   // our programs, not the machine
        } else {
            const std::string why = std::string(backend_label(kind)) + " unavailable, skipping: " + err;
            MESSAGE(why);
        }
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

// Names for the template's types in doctest's report: "<test name><SDL GPU>" and "<test name><GLES2>".
TYPE_TO_STRING_AS("SDL GPU", SdlGpuApi);
TYPE_TO_STRING_AS("GLES2", Gles2Api);

TEST_CASE("GLES2 queued NV2A draws preserve subsequent frame arena bindings") {
    TempDir dir("jsrf_native_vertex_backend");
    rhi::GpuOptions options;
    options.probe_frames = {1}; options.probe_dir = dir.path.string();
    // GLES2 NV2A draws run on the GPU only (2026-10-14 GPU-only design, README --gpu-vertices); the backend without GPU
    // vertex execution rejects them (next test), so there is no owned CPU fallback subcase.
    bool combiners = false;
    SUBCASE("linked GPU vertex pair") {}
    SUBCASE("linked GPU vertex and direct combiner pair") { combiners = true; }
    options.experimental_gpu_vertices = true;
    GpuFixture gpu(BackendKind::Gles2, options);
    if (!gpu.backend) return;
    xshader::Program program;
    xshader::Instruction position;
    position.mac = xshader::MacOp::Mov; position.a.type = xshader::RegType::Input;
    position.input_index = 0; position.output = xshader::Output::Pos; position.output_mask = 15;
    auto color = position;
    color.input_index = 1; color.output = xshader::Output::D0; color.final = true;
    program.code = {position, color};
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create(program, {}, reason);
    REQUIRE_MESSAGE(shader, reason);
    float constants[192][4]{};
    auto data = rhi::VertexDrawData::create(shader, constants, 640, 480, 1, reason);
    REQUIRE_MESSAGE(data, reason);
    struct RawVertex { float window[4], color[4]; };
    const RawVertex raw[] = {
        {{0,480,0.5f,1},{1,0,0,1}}, {{0,0,0.5f,1},{1,0,0,1}}, {{320,480,0.5f,1},{1,0,0,1}},
        {{320,480,0.5f,1},{1,0,0,1}}, {{0,0,0.5f,1},{1,0,0,1}}, {{320,0,0.5f,1},{1,0,0,1}}
    };
    gpu.run(frame(1, color_clear(0,0,0), nothing, [&](rhi::FrameList& f) {
        rhi::DrawCall draw;
        draw.program.vertex = rhi::VertexMode::Nv2a; draw.vertex_data = data;
        // Both fragment paths should link with the generated vertex source.
        draw.program.combiners = combiners;
        if (combiners) {
            // M5 register combiner: V0 times inverted ZERO, into R0.
            draw.combiner.stage_count = 1;
            draw.combiner.rgb_inputs[0] = 0x04200000;
            draw.combiner.rgb_outputs[0] = 0x00000C00;
            draw.combiner.alpha_inputs[0] = 0x14200000;
            draw.combiner.alpha_outputs[0] = 0x00000C00;
        }
        draw.layout.stride = sizeof(RawVertex); draw.layout.count = 2;
        draw.layout.attributes[0] = {rhi::AttribSlot(0),rhi::AttribType::Float4,0};
        draw.layout.attributes[1] = {rhi::AttribSlot(1),rhi::AttribType::Float4,16};
        draw.vertices = f.append(raw, sizeof raw); draw.count = 6;
        f.draw(draw);
        using rhi_test::ColorVertex;
        const std::vector<ColorVertex> right = {
            {{0,-1,0.5f,1},{0,1,0,1}}, {{0,1,0.5f,1},{0,1,0,1}}, {{1,-1,0.5f,1},{0,1,0,1}},
            {{1,-1,0.5f,1},{0,1,0,1}}, {{0,1,0.5f,1},{0,1,0,1}}, {{1,1,0.5f,1},{0,1,0,1}}
        };
        f.draw(rhi_test::color_draw(f, right));
    }));
    const auto left = bmp_pixel(dir.path / "frame_1.bmp",160,240);
    CHECK(left.r == 255); CHECK(left.g == 0);
    const auto right = bmp_pixel(dir.path / "frame_1.bmp",480,240);
    CHECK(right.r == 0); CHECK(right.g == 255);
    CHECK(std::find(gpu.lines.begin(),gpu.lines.end(),"GLES2 NV2A GPU draw admitted") != gpu.lines.end());
}

// The GPU-only design (docs/superpowers/notes/2026-10-14-m16-gpu-only-result.md) removed the automatic CPU vertex
// fallback: a GLES2 backend made without GPU vertex execution reports an NV2A draw as an error instead of running its
// program on the CPU. The backend stays usable for the next frame.
TEST_CASE("GLES2 without GPU vertex execution rejects NV2A draws instead of running them on the CPU") {
    GpuFixture gpu(BackendKind::Gles2);
    if (!gpu.backend) return;
    CHECK_FALSE(gpu.backend->supports_nv2a_vertices());
    xshader::Program program;
    xshader::Instruction position;
    position.mac = xshader::MacOp::Mov; position.a.type = xshader::RegType::Input;
    position.input_index = 0; position.output = xshader::Output::Pos; position.output_mask = 15;
    position.final = true;
    program.code = {position};
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create(program, {}, reason);
    REQUIRE_MESSAGE(shader, reason);
    float constants[192][4]{};
    auto data = rhi::VertexDrawData::create(shader, constants, 640, 480, 1, reason);
    REQUIRE_MESSAGE(data, reason);
    const float raw[3][4] = {{0, 480, 0.5f, 1}, {0, 0, 0.5f, 1}, {640, 480, 0.5f, 1}};
    const rhi::FrameList nv2a = frame(1, color_clear(0, 0, 0), nothing, [&](rhi::FrameList& f) {
        rhi::DrawCall draw;
        draw.program.vertex = rhi::VertexMode::Nv2a; draw.vertex_data = data;
        draw.layout.stride = sizeof raw[0]; draw.layout.count = 1;
        draw.layout.attributes[0] = {rhi::AttribSlot(0), rhi::AttribType::Float4, 0};
        draw.vertices = f.append(raw, sizeof raw); draw.count = 3;
        f.draw(draw);
    });
    std::string err;
    CHECK_FALSE(gpu.backend->execute(nv2a, err));
    CHECK(err == "NV2A draw requires GPU vertex execution");
    gpu.run(frame(2, color_clear(0, 0, 0), nothing, nothing));
}

// An NV2A pair whose combiner the direct emitter refuses links the generic interpreter (~260 USSE cycles a pixel on
// the Vita, spec M16-D2b). The backend names the reason once per pair and counts every such draw.
TEST_CASE("GLES2 NV2A pairs on the generic combiner interpreter are logged once and counted") {
    rhi::GpuOptions options;
    options.experimental_gpu_vertices = true;
    GpuFixture gpu(BackendKind::Gles2, options);
    if (!gpu.backend) return;
    xshader::Program program;
    xshader::Instruction position;
    position.mac = xshader::MacOp::Mov; position.a.type = xshader::RegType::Input;
    position.input_index = 0; position.output = xshader::Output::Pos; position.output_mask = 15;
    auto color = position;
    color.input_index = 1; color.output = xshader::Output::D0; color.final = true;
    program.code = {position, color};
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create(program, {}, reason);
    REQUIRE_MESSAGE(shader, reason);
    float constants[192][4]{};
    auto data = rhi::VertexDrawData::create(shader, constants, 640, 480, 1, reason);
    REQUIRE_MESSAGE(data, reason);
    struct RawVertex { float window[4], color[4]; };
    const RawVertex raw[] = {
        {{0,480,0.5f,1},{1,0,0,1}}, {{0,0,0.5f,1},{1,0,0,1}}, {{320,480,0.5f,1},{1,0,0,1}},
        {{320,480,0.5f,1},{1,0,0,1}}, {{0,0,0.5f,1},{1,0,0,1}}, {{320,0,0.5f,1},{1,0,0,1}}
    };
    for (uint64_t n = 1; n <= 2; ++n) {
        gpu.run(frame(n, color_clear(0,0,0), nothing, [&](rhi::FrameList& f) {
            rhi::DrawCall draw;
            draw.program.vertex = rhi::VertexMode::Nv2a; draw.vertex_data = data;
            draw.program.combiners = true;
            draw.combiner.stage_count = 1;
            draw.combiner.rgb_inputs[0] = 0x04200000;
            draw.combiner.rgb_outputs[0] = 0x00000C00;
            // CUBEMAP (3): the direct emitter has no such mode, the generic interpreter reads it as (0,0,0,1).
            draw.combiner.texture_modes[0] = 3;
            draw.layout.stride = sizeof(RawVertex); draw.layout.count = 2;
            draw.layout.attributes[0] = {rhi::AttribSlot(0),rhi::AttribType::Float4,0};
            draw.layout.attributes[1] = {rhi::AttribSlot(1),rhi::AttribType::Float4,16};
            draw.vertices = f.append(raw, sizeof raw); draw.count = 6;
            f.draw(draw);
        }));
    }
    gpu.backend->report_statistics();
    CHECK(std::count(gpu.lines.begin(), gpu.lines.end(),
                     "GLES2 generic combiner fallback: unsupported texture mode 3") == 1);
    CHECK(std::count(gpu.lines.begin(), gpu.lines.end(),
                     "GLES2 generic fragment draws: 2 of 2 (NV2A pairs 2), 12 vertices") == 1);
}

// Non-dependent reads (spec M16-D2b) on an NV2A combiner pair: the program writes only oT0.xy, so oT0.w keeps its
// initial 1.0 and PROJECT2D may sample frag_uv0.xy directly; the texture has one level of a 2x2 chain, so the
// stage's LOD bias of -0.8 cannot change a texel and the bias goes too. Both settings must draw the same texels.
TEST_CASE("GLES2 NV2A combiner pairs sample the same texels in both read settings") {
    for (const bool direct_reads : {false, true}) {
        CAPTURE(direct_reads);
        TempDir dir("jsrf_direct_reads_nv2a");
        rhi::GpuOptions options;
        options.experimental_gpu_vertices = true;
        options.probe_frames = {1};
        options.probe_dir = dir.path.string();
        options.gles2_nondependent_reads = direct_reads;
        GpuFixture gpu(BackendKind::Gles2, options);
        if (!gpu.backend) return;
        xshader::Program program;
        xshader::Instruction position;
        position.mac = xshader::MacOp::Mov; position.a.type = xshader::RegType::Input;
        position.input_index = 0; position.output = xshader::Output::Pos; position.output_mask = 15;
        auto uv = position;
        uv.input_index = 1; uv.output = xshader::Output::T0; uv.output_mask = 8 | 4; uv.final = true;   // xy only
        program.code = {position, uv};
        std::string reason;
        auto shader = rhi::VertexProgramSnapshot::create(program, {}, reason);
        REQUIRE_MESSAGE(shader, reason);
        float constants[192][4]{};
        auto data = rhi::VertexDrawData::create(shader, constants, 640, 480, 1, reason);
        REQUIRE_MESSAGE(data, reason);
        // Window coordinates over the whole target, UVs (0,0) at its top left to (1,1) at its bottom right.
        struct RawVertex { float window[4], uv[4]; };
        const RawVertex raw[] = {
            {{0,0,0.5f,1},{0,0,0,1}}, {{0,480,0.5f,1},{0,1,0,1}}, {{640,0,0.5f,1},{1,0,0,1}},
            {{640,0,0.5f,1},{1,0,0,1}}, {{0,480,0.5f,1},{0,1,0,1}}, {{640,480,0.5f,1},{1,1,0,1}}
        };
        // A 2x2 texture: red, green on the top row; blue, white below.
        const uint8_t texels[16] = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255};
        gpu.run(frame(1, color_clear(0,0,0),
            [&](rhi::FrameList& f) {
                f.create_texture(1, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 2, 2, 1});
                f.update_texture(1, 0, f.append(texels, sizeof texels));
            },
            [&](rhi::FrameList& f) {
                rhi::DrawCall draw;
                draw.program.vertex = rhi::VertexMode::Nv2a; draw.vertex_data = data;
                draw.program.combiners = true;
                draw.program.combiner_textures = 1;
                draw.combiner.texture_modes[0] = 1;   // PROJECT2D
                // R0 = T0 times inverted ZERO (= 1), for colour and alpha.
                draw.combiner.stage_count = 1;
                draw.combiner.rgb_inputs[0] = 0x08200000;
                draw.combiner.rgb_outputs[0] = 0x00000C00;
                draw.combiner.alpha_inputs[0] = 0x18200000;
                draw.combiner.alpha_outputs[0] = 0x00000C00;
                draw.textures[0].texture = 1;
                auto& sampler = draw.textures[0].sampler;
                sampler.min = sampler.mag = rhi::Filter::Point;
                sampler.u = sampler.v = rhi::AddressMode::Clamp;
                sampler.lod_bias = -0.8f;   // the game's stage 0 bias (facts §8)
                draw.layout.stride = sizeof(RawVertex); draw.layout.count = 2;
                draw.layout.attributes[0] = {rhi::AttribSlot(0),rhi::AttribType::Float4,0};
                draw.layout.attributes[1] = {rhi::AttribSlot(1),rhi::AttribType::Float4,16};
                draw.vertices = f.append(raw, sizeof raw); draw.count = 6;
                f.draw(draw);
            }));
        const auto file = dir.path / "frame_1.bmp";
        const Rgb expected[4] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 255}};
        const int xs[4] = {160, 480, 160, 480}, ys[4] = {120, 120, 360, 360};
        for (int i = 0; i < 4; ++i) {
            const Rgb got = bmp_pixel(file, xs[i], ys[i]);
            INFO("quadrant " << i);
            CHECK(got.r == expected[i].r);
            CHECK(got.g == expected[i].g);
            CHECK(got.b == expected[i].b);
        }
    }
}

// A frame that creates texture `texture` and draws one pre-transformed green point at the centre whose explicit
// PointSize is `size` pixels.
rhi::FrameList point_size_frame(uint64_t n, rhi::TextureId texture, float size) {
    rhi::FrameList f; f.begin_frame(n);
    f.create_texture(texture,{rhi::TextureFormat::RGBA8,1,1,1});
    f.begin_pass(rhi::Target::Backbuffer,color_clear(0,0,0));
    const float vertex[]={0,0,.5f,1,0,1,0,1,size};
    rhi::DrawCall draw; draw.prim=rhi::Prim::PointList; draw.count=1;
    draw.program.stages[0] = {rhi::StageOp::SelectArg1, rhi::StageArg::Diffuse, rhi::StageArg::Current,
                              rhi::StageOp::SelectArg1, rhi::StageArg::Diffuse, rhi::StageArg::Current};
    draw.layout.stride=36; draw.layout.count=3;
    draw.layout.attributes[0]={rhi::AttribSlot::Position,rhi::AttribType::Float4,0};
    draw.layout.attributes[1]={rhi::AttribSlot::Diffuse,rhi::AttribType::Float4,16};
    draw.layout.attributes[2]={rhi::AttribSlot::PointSize,rhi::AttribType::Float1,32};
    draw.vertices=f.append(vertex,sizeof vertex); f.draw(draw);
    f.end_pass(); f.present();
    return f;
}

// A point-size frame a backend refuses must fail before it changes any resource: the next frame may create the same
// texture. SDL GPU has no fixed point-size entry and refuses every such layout. GLES2 draws explicit fixed sizes since
// the M16 point work (docs/superpowers/notes/2026-10-11-m16-gles2-points.md: "negative/nonfinite sizes fail before
// resource commands"), so it refuses only an invalid size, and draws a valid one at that size.
TEST_CASE_TEMPLATE("unqualified fixed point-size layouts reject before desktop resource changes", Api, SdlGpuApi, Gles2Api) {
    TempDir dir("jsrf_point_size_test");
    rhi::SdlGpuOptions options;
    options.probe_frames = {3};
    options.probe_dir = dir.path.string();
    GpuFixture gpu(Api::kind, options);
    if (!gpu.backend) return;
    const bool draws_point_sizes = Api::kind == BackendKind::Gles2;
    std::string err;
    CHECK_FALSE(gpu.backend->execute(point_size_frame(1, 842351, draws_point_sizes ? -1.0f : 7.0f),err));
    CHECK(err==(draws_point_sizes ? "point size must be finite and nonnegative" :
                                    "per-vertex fixed point sizes are unavailable on this backend"));
    rhi::FrameList valid; valid.begin_frame(2);
    valid.create_texture(842351,{rhi::TextureFormat::RGBA8,1,1,1});
    valid.begin_pass({},{}); valid.end_pass(); valid.present();
    CHECK_MESSAGE(gpu.backend->execute(valid,err),err);
    if (!draws_point_sizes) return;
    // GL rasterizes a 7-pixel point as the 7x7 square around its window position (320, 240), x and y in 316.5..323.5.
    // Pixels well inside that square on both axes are green; pixels a few beyond its edges keep the black clear. The
    // pixels on the square's edges are left out: which of them a driver covers is not part of this test.
    CHECK_MESSAGE(gpu.backend->execute(point_size_frame(3, 842352, 7.0f),err),err);
    const std::filesystem::path bmp = dir.path / "frame_3.bmp";
    REQUIRE(std::filesystem::exists(bmp));
    for (const int at : {318, 320, 322}) {
        CAPTURE(at);
        const Rgb across = bmp_pixel(bmp, at, 240), down = bmp_pixel(bmp, 320, at - 80);
        CHECK(across.r == 0); CHECK(across.g == 255); CHECK(across.b == 0);
        CHECK(down.r == 0); CHECK(down.g == 255); CHECK(down.b == 0);
    }
    for (const int at : {313, 327}) {
        CAPTURE(at);
        CHECK(bmp_pixel(bmp, at, 240).g == 0);
        CHECK(bmp_pixel(bmp, 320, at - 80).g == 0);
    }
}

TEST_CASE("the SDL GPU backend clears and presents frames to a window, on Direct3D 12") {
    GpuFixture gpu(BackendKind::SdlGpu);
    if (!gpu.backend) return;
    CHECK(std::string(gpu.backend->name()) == "direct3d12");   // DXBC only pins Direct3D 12 (spec M3b-D3)
    for (uint64_t n = 1; n <= 3; ++n) gpu.run(frame(n, color_clear(0, 0.25f * float(n), 0), nothing, nothing));
    rhi::FrameList bad;
    bad.present();
    std::string err;
    CHECK_FALSE(gpu.backend->execute(bad, err));   // validation runs before the GPU sees anything
    CHECK(err == "a frame must start with BeginFrame");
}

TEST_CASE("the GLES2 backend clears and presents frames to a window, on an OpenGL ES 2.0 context") {
    GpuFixture gpu(BackendKind::Gles2);
    if (!gpu.backend) return;
    CHECK(std::string(gpu.backend->name()) == "opengles2");
    for (uint64_t n = 1; n <= 3; ++n) gpu.run(frame(n, color_clear(0, 0.25f * float(n), 0), nothing, nothing));
    rhi::FrameList bad;
    bad.present();
    std::string err;
    CHECK_FALSE(gpu.backend->execute(bad, err));   // validation runs before the GPU sees anything
    CHECK(err == "a frame must start with BeginFrame");
}

TEST_CASE_TEMPLATE("a frame that only clears probes as 0% different from its clear colour", Api, SdlGpuApi, Gles2Api) {
    rhi::SdlGpuOptions options;
    options.probe_frames = {2};
    GpuFixture gpu(Api::kind, options);
    if (!gpu.backend) return;
    // 64/255, 128/255, 192/255: exact bytes 0x40, 0x80, 0xC0, so no rounding question.
    const rhi::ClearOp clear = color_clear(64 / 255.0f, 128 / 255.0f, 192 / 255.0f);
    gpu.run(frame(1, clear, nothing, nothing));
    gpu.run(frame(2, clear, nothing, nothing));
    CHECK(gpu.lines == std::vector<std::string>{"probe frame 2: 0.0% differs from clear 4080c0, 1 colours"});
}

TEST_CASE_TEMPLATE("a probe listed for a frame that never arrives runs at the next executed frame", Api, SdlGpuApi, Gles2Api) {
    rhi::SdlGpuOptions options;
    options.probe_frames = {5};
    GpuFixture gpu(Api::kind, options);
    if (!gpu.backend) return;
    gpu.run(frame(3, color_clear(0, 0, 0), nothing, nothing));
    gpu.run(frame(7, color_clear(0, 0, 0), nothing, nothing));
    gpu.run(frame(8, color_clear(0, 0, 0), nothing, nothing));
    CHECK(gpu.lines == std::vector<std::string>{"probe frame 7: 0.0% differs from clear 000000, 1 colours"});
}

TEST_CASE_TEMPLATE("a textured pre-transformed triangle shows its texture, and the probe saves the image", Api, SdlGpuApi, Gles2Api) {
    TempDir dir("jsrf_probe_test");
    rhi::SdlGpuOptions options;
    options.probe_frames = {1};
    options.probe_dir = dir.path.string();
    GpuFixture gpu(Api::kind, options);
    if (!gpu.backend) return;

    // A 2x2 texture: red, green on the top row; blue, white below.
    const uint8_t texels[16] = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255};
    bool owned_upload = false;
    SUBCASE("arena upload in the draw frame") {}
    SUBCASE("owned upload in a texture-only frame") {
        owned_upload = true;
        rhi::FrameList upload;
        upload.begin_frame(0);
        upload.create_texture(1, {rhi::TextureFormat::RGBA8, 2, 2, 1});
        upload.update_texture(1, 0, texels, sizeof texels);
        upload.present();
        REQUIRE(upload.arena().empty());
        gpu.run(upload);
    }
    // A full-screen triangle whose UVs map the [-1, 1] square onto [0, 1]: u = (x + 1) / 2, v = (1 - y) / 2.
    struct TexturedVertex {
        float position[4];
        float uv[2];
    };
    const TexturedVertex vertices[3] = {{{-1, -1, 0.5f, 1}, {0, 1}}, {{-1, 3, 0.5f, 1}, {0, -1}}, {{3, -1, 0.5f, 1}, {2, 1}}};
    gpu.run(frame(
        1, color_clear(0, 0, 0),
        [&](rhi::FrameList& f) {
            if (!owned_upload) {
                f.create_texture(1, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 2, 2, 1});
                f.update_texture(1, 0, f.append(texels, sizeof texels));
            }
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
    CHECK(gpu.lines == pretransformed_lines(Api::kind, {"probe frame 1: 100.0% differs from clear 000000, 4 colours"}));
    // Red left of green on top and blue left of white below: luminance rises left to right, so no dHash bit is set.
    CHECK(gpu.dhashes == std::vector<std::string>{"0000000000000000"});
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

TEST_CASE("the frame upload buffers start large enough for the title's texture-load frame") {
    // That frame's arena is 17,826,268 bytes (facts §10.1); growing to it mid-title cost ~5 ms of the title-start stall.
    // The window brings SDL's video subsystem up, which the GPU device needs; the device itself claims no window.
    xplat_window* window = xplat_window_create("jsrf upload test", 64, 64, 1);
    REQUIRE_MESSAGE(window, xplat_last_error());
    SDL_GPUDevice* device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXBC, false, nullptr);
    if (!device) {
        MESSAGE("SDL GPU unavailable, skipping: " << std::string(SDL_GetError()));
    } else {
        {
            rhi::detail::FrameUpload upload(device);
            std::string err;
            CHECK_MESSAGE(upload.initialize(err), err);
            CHECK(upload.capacity() == rhi::detail::FrameUpload::kInitialCapacity);
            CHECK(rhi::detail::FrameUpload::kInitialCapacity >= 17'826'268u);
        }
        SDL_DestroyGPUDevice(device);
    }
    xplat_window_destroy(window);
}

TEST_CASE_TEMPLATE("draws whose vertices lie on both sides of a texture's bytes in the arena both draw", Api, SdlGpuApi, Gles2Api) {
    // The vertex and index buffer receives only the ranges draws read (frame_upload.h); a texture level between them
    // goes only to its texture. Draw a covers the left half red, draw b the right half green; a 64x64 RGBA8 level
    // (16 KiB) sits between their vertices.
    TempDir dir("jsrf_probe_test");
    rhi::SdlGpuOptions options;
    options.probe_frames = {1};
    options.probe_dir = dir.path.string();
    GpuFixture gpu(Api::kind, options);
    if (!gpu.backend) return;
    const std::vector<uint8_t> level(64 * 64 * 4, 0x80);
    using rhi_test::ColorVertex;
    const auto half = [](float x0, float x1, float r, float g) {
        return std::vector<ColorVertex>{{{x0, -1, 0.5f, 1}, {r, g, 0, 1}}, {{x0, 1, 0.5f, 1}, {r, g, 0, 1}},
                                        {{x1, -1, 0.5f, 1}, {r, g, 0, 1}}, {{x1, -1, 0.5f, 1}, {r, g, 0, 1}},
                                        {{x0, 1, 0.5f, 1}, {r, g, 0, 1}},  {{x1, 1, 0.5f, 1}, {r, g, 0, 1}}};
    };
    gpu.run(frame(
        1, color_clear(0, 0, 0),
        [](rhi::FrameList& f) { f.create_texture(1, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 64, 64, 1}); },
        [&](rhi::FrameList& f) {
            const rhi::DrawCall a = rhi_test::color_draw(f, half(-1, 0, 1, 0));
            f.update_texture(1, 0, f.append(level.data(), level.size()));
            const rhi::DrawCall b = rhi_test::color_draw(f, half(0, 1, 0, 1));
            f.draw(a);
            f.draw(b);
        }));
    CHECK(gpu.lines == pretransformed_lines(Api::kind, {"probe frame 1: 100.0% differs from clear 000000, 2 colours"}));
    const Rgb left = bmp_pixel(dir.path / "frame_1.bmp", 160, 240);
    CHECK(left.r == 255);
    CHECK(left.g == 0);
    const Rgb right = bmp_pixel(dir.path / "frame_1.bmp", 480, 240);
    CHECK(right.r == 0);
    CHECK(right.g == 255);
}

TEST_CASE_TEMPLATE("a fixed-function indexed quad draws its D3DCOLOR diffuse", Api, SdlGpuApi, Gles2Api) {
    TempDir dir("jsrf_probe_test");
    rhi::SdlGpuOptions options;
    options.probe_frames = {1};
    options.probe_dir = dir.path.string();
    GpuFixture gpu(Api::kind, options);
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

TEST_CASE_TEMPLATE("a clear inside a pass replaces earlier draws for what it names and keeps the rest", Api, SdlGpuApi, Gles2Api) {
    rhi::SdlGpuOptions options;
    options.probe_frames = {1, 2};
    GpuFixture gpu(Api::kind, options);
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
    // Both frames draw the same PreTransformed key, so GLES2 names the stage policy once, in frame 1.
    CHECK(gpu.lines == pretransformed_lines(Api::kind, {"probe frame 1: 0.0% differs from clear 00ff00, 1 colours",
                                                        "probe frame 2: 100.0% differs from clear 000000, 1 colours"}));
}

namespace {

// One solid-colour mip chain of a block-compressed texture, level by level. A BC1 block is two RGB565 endpoints and 32
// index bits; with index bits 0 every texel decodes to endpoint 0, so a block {c0, c1 = 0, indices 0} is the solid
// colour c0 exactly (565 -> 8-bit expansion maps 31 to 255 and 63 to 255). A BC2 block is 8 bytes of 4-bit alpha
// (0xFF: opaque) followed by the same colour block.
std::vector<uint8_t> solid_block_level(const rhi::TextureDesc& desc, uint32_t mip, uint16_t rgb565) {
    const uint32_t block_bytes = desc.format == rhi::TextureFormat::BC1 ? 8 : 16;
    std::vector<uint8_t> level(rhi::texture_level_size(desc, mip));
    for (uint32_t at = 0; at < level.size(); at += block_bytes) {
        uint8_t* colour = &level[at];
        if (desc.format == rhi::TextureFormat::BC2) {
            for (int i = 0; i < 8; ++i) colour[i] = 0xFF;
            colour += 8;
        }
        colour[0] = uint8_t(rgb565 & 0xFF);
        colour[1] = uint8_t(rgb565 >> 8);
        // colour[2..3] = endpoint 1 = 0 and colour[4..7] = indices 0: already zero from the vector's initialiser.
    }
    return level;
}

}  // namespace

// Task 6's risk: no earlier test uploaded a BC level or any mip > 0, and SDL's Direct3D 12 upload builds the placed
// footprint from the region's size, which Direct3D 12 wants a whole number of 4x4 blocks for block-compressed formats
// (the 2x2 and 1x1 levels of a 16x16 chain are smaller than a block). The title's textures are DXT with 6-8 levels.
TEST_CASE_TEMPLATE("BC1 and BC2 textures with a full mip chain down to 1x1 upload and sample every level", Api, SdlGpuApi, Gles2Api) {
    TempDir dir("jsrf_bc_mips_test");
    rhi::SdlGpuOptions options;
    for (uint64_t n = 1; n <= 10; ++n) options.probe_frames.push_back(n);
    options.probe_dir = dir.path.string();
    GpuFixture gpu(Api::kind, options);
    if (!gpu.backend) return;

    // Level 0..4 = 16x16, 8x8, 4x4, 2x2, 1x1 in red, green, blue, white, yellow.
    const uint16_t colours565[5] = {0xF800, 0x07E0, 0x001F, 0xFFFF, 0xFFE0};
    const Rgb expected[5] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 255}, {255, 255, 0}};
    const rhi::TextureDesc bc1{rhi::TextureFormat::BC1, 16, 16, 5};
    const rhi::TextureDesc bc2{rhi::TextureFormat::BC2, 16, 16, 5};
    // A full-screen triangle with 1 texel per pixel at level 0 (40 x 30 repeats of the 16x16 texture over 640x480), so
    // the sampler's own level of detail is 0 and lod_bias alone picks the level drawn.
    struct TexturedVertex {
        float position[4];
        float uv[2];
    };
    const TexturedVertex vertices[3] = {{{-1, -1, 0.5f, 1}, {0, 30}}, {{-1, 3, 0.5f, 1}, {0, -30}},
                                        {{3, -1, 0.5f, 1}, {80, 30}}};

    for (uint64_t n = 1; n <= 10; ++n) {
        const rhi::TextureId id = n <= 5 ? 1 : 2;
        const uint32_t level = uint32_t((n - 1) % 5);
        gpu.run(frame(
            n, color_clear(0, 0, 0),
            [&](rhi::FrameList& f) {
                if (n != 1) return;
                for (rhi::TextureId t : {rhi::TextureId(1), rhi::TextureId(2)}) {
                    const rhi::TextureDesc& desc = t == 1 ? bc1 : bc2;
                    f.create_texture(t, desc);
                    for (uint32_t mip = 0; mip < 5; ++mip) {
                        const std::vector<uint8_t> data = solid_block_level(desc, mip, colours565[mip]);
                        f.update_texture(t, mip, data.data(), data.size());
                    }
                }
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
                d.textures[0].texture = id;
                d.textures[0].sampler.min = d.textures[0].sampler.mag = d.textures[0].sampler.mip = rhi::Filter::Point;
                d.textures[0].sampler.lod_bias = float(level);
                d.vertices = f.append(vertices, sizeof vertices);
                d.count = 3;
                f.draw(d);
            }));
        const Rgb got = bmp_pixel(dir.path / ("frame_" + std::to_string(n) + ".bmp"), 320, 240);
        INFO("texture " << id << " level " << level);
        CHECK(got.r == expected[level].r);
        CHECK(got.g == expected[level].g);
        CHECK(got.b == expected[level].b);
    }
}

// Non-dependent reads (spec M16-D2b): a direct stage program may drop its LOD-bias argument only where the bias cannot
// change a texel, and that fact is part of its key. The fixed-function draws below share one structural stage key, so
// a program built without the bias for the first draw must not serve the second, whose bias picks the level. Both
// settings of JSRF_GLES2_NONDEPENDENT_READS must draw the same.
TEST_CASE("GLES2 direct stage programs keep every LOD bias that can change a texel, in both read settings") {
    for (const bool direct_reads : {false, true}) {
        CAPTURE(direct_reads);
        TempDir dir("jsrf_direct_reads_test");
        rhi::GpuOptions options;
        options.probe_frames = {1, 2, 3};
        options.probe_dir = dir.path.string();
        options.gles2_nondependent_reads = direct_reads;
        GpuFixture gpu(BackendKind::Gles2, options);
        if (!gpu.backend) return;
        // Level 0..4 = 16x16 ... 1x1 in red, green, blue, white, yellow; one texel per pixel at level 0, as above.
        const uint16_t colours565[5] = {0xF800, 0x07E0, 0x001F, 0xFFFF, 0xFFE0};
        const rhi::TextureDesc desc{rhi::TextureFormat::BC1, 16, 16, 5};
        struct FixedVertex {
            float xyz[3];
            float uv[2];
        };
        const FixedVertex vertices[3] = {{{-1, -1, 0.5f}, {0, 30}}, {{-1, 3, 0.5f}, {0, -30}}, {{3, -1, 0.5f}, {80, 30}}};
        // Frame 1: bias 0 draws level 0. Frame 2: bias 2 draws level 2. Frame 3: bias 2 with MIPFILTER NONE samples
        // level 0 only, so the bias cannot matter there.
        const float biases[3] = {0.0f, 2.0f, 2.0f};
        const bool mipmaps[3] = {true, true, false};
        const Rgb expected[3] = {{255, 0, 0}, {0, 0, 255}, {255, 0, 0}};
        for (uint64_t n = 1; n <= 3; ++n) {
            gpu.run(frame(
                n, color_clear(0, 0, 0),
                [&](rhi::FrameList& f) {
                    if (n != 1) return;
                    f.create_texture(1, desc);
                    for (uint32_t mip = 0; mip < 5; ++mip) {
                        const std::vector<uint8_t> data = solid_block_level(desc, mip, colours565[mip]);
                        f.update_texture(1, mip, data.data(), data.size());
                    }
                },
                [&](rhi::FrameList& f) {
                    rhi::DrawCall d;
                    d.program.vertex = rhi::VertexMode::FixedFunction;
                    d.program.stages[0] = {rhi::StageOp::SelectArg1, rhi::StageArg::Texture, rhi::StageArg::Current,
                                           rhi::StageOp::SelectArg1, rhi::StageArg::Texture, rhi::StageArg::Current};
                    d.layout.stride = sizeof(FixedVertex);
                    d.layout.count = 2;
                    d.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float3, 0};
                    d.layout.attributes[1] = {rhi::AttribSlot::Tex0, rhi::AttribType::Float2, 12};
                    // WORLD·VIEW·PROJECTION = identity: the positions are already clip space.
                    const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
                    std::copy(identity, identity + 16, d.vertex_uniforms.world_view_proj);
                    d.textures[0].texture = 1;
                    auto& sampler = d.textures[0].sampler;
                    sampler.min = sampler.mag = sampler.mip = rhi::Filter::Point;
                    sampler.mipmaps = mipmaps[n - 1];
                    sampler.lod_bias = biases[n - 1];
                    d.vertices = f.append(vertices, sizeof vertices);
                    d.count = 3;
                    f.draw(d);
                }));
            const Rgb got = bmp_pixel(dir.path / ("frame_" + std::to_string(n) + ".bmp"), 320, 240);
            INFO("frame " << n);
            CHECK(got.r == expected[n - 1].r);
            CHECK(got.g == expected[n - 1].g);
            CHECK(got.b == expected[n - 1].b);
        }
    }
}

namespace {

// The vertex every pre-transformed draw hands the backend: xd3d8's ClipVertex (plan ruling R5), 64 bytes. The
// backend sees no other pre-transformed layout in practice, so the test uses the same one.
struct TestClipVertex {
    float position[4];   // clip space
    float diffuse[4];
    float specular[4];
    float uv0[2];
    float uv1[2];
};
static_assert(sizeof(TestClipVertex) == 64, "the layout below assumes 64-byte vertices");

rhi::VertexLayout clip_vertex_layout() {
    rhi::VertexLayout l;
    l.stride = sizeof(TestClipVertex);
    l.count = 5;
    l.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
    l.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::Float4, 16};
    l.attributes[2] = {rhi::AttribSlot::Specular, rhi::AttribType::Float4, 32};
    l.attributes[3] = {rhi::AttribSlot::Tex0, rhi::AttribType::Float2, 48};
    l.attributes[4] = {rhi::AttribSlot::Tex1, rhi::AttribType::Float2, 56};
    return l;
}

// Untextured: the pixel is the vertex diffuse colour (stage 0 SELECTARG1(DIFFUSE) for colour and alpha).
rhi::ProgramKey diffuse_only_program() {
    rhi::ProgramKey k;
    k.vertex = rhi::VertexMode::PreTransformed;
    k.stages[0].color_op = rhi::StageOp::SelectArg1;
    k.stages[0].color_arg1 = rhi::StageArg::Diffuse;
    k.stages[0].alpha_op = rhi::StageOp::SelectArg1;
    k.stages[0].alpha_arg1 = rhi::StageArg::Diffuse;
    return k;
}

// A full-height quad from clip x0 to x1 as a 4-vertex strip, in the default 640x480 viewport. x = -1 is the target's
// left edge, -0.5 column 160, 0 column 320 and 1 its right edge, so every edge falls between pixel centres and the
// covered area is exact: 320 * (x1 - x0) whole columns of 480 pixels.
void draw_quad(rhi::FrameList& f, float x0, float x1, const float rgba[4], const rhi::PipelineState& pipeline) {
    TestClipVertex v[4] = {};
    const float xs[4] = {x0, x1, x0, x1};
    const float ys[4] = {1.0f, 1.0f, -1.0f, -1.0f};
    for (int i = 0; i < 4; ++i) {
        v[i].position[0] = xs[i];
        v[i].position[1] = ys[i];
        v[i].position[2] = 0.5f;
        v[i].position[3] = 1.0f;
        for (int c = 0; c < 4; ++c) v[i].diffuse[c] = rgba[c];
    }
    rhi::DrawCall call;
    call.pipeline = pipeline;
    call.program = diffuse_only_program();
    call.layout = clip_vertex_layout();
    call.vertices = f.append(v, sizeof v);
    call.prim = rhi::Prim::TriangleStrip;
    call.first = 0;
    call.count = 4;
    f.draw(call);
}

constexpr float kWhite[4] = {1.0f, 1.0f, 1.0f, 1.0f};

// No depth test, no blending: draws everywhere it covers.
rhi::PipelineState plain_pipeline() {
    rhi::PipelineState p;
    p.depth_enable = false;
    p.depth_write = false;
    return p;
}

// Writes only stencil, the way the game's shadow passes do (facts note §11): ZERO/ONE blending keeps the colour
// (src * 0 + dst * 1), and `op` runs on every covered pixel (func ALWAYS, ref 1 for REPLACE).
rhi::PipelineState stencil_write(rhi::StencilOp op) {
    rhi::PipelineState p = plain_pipeline();
    p.blend_enable = true;
    p.src = rhi::BlendFactor::Zero;
    p.dst = rhi::BlendFactor::One;
    p.stencil.enable = true;
    p.stencil.func = rhi::CompareFunc::Always;
    p.stencil.ref = 1;
    p.stencil.pass = op;
    return p;
}

// Draws only where `ref func stencil` holds, and leaves the stencil alone.
rhi::PipelineState stencil_test(rhi::CompareFunc func, uint8_t ref) {
    rhi::PipelineState p = plain_pipeline();
    p.stencil.enable = true;
    p.stencil.func = func;
    p.stencil.ref = ref;
    return p;
}

// What xd3d8 records: the pass begins without a clear, then the game's Clear(0xF3, colour 0 opaque, Z 1, stencil 0)
// is a clear command inside it.
void begin_test_frame(rhi::FrameList& f, uint64_t number) {
    f.begin_frame(number);
    f.begin_pass(rhi::Target::Backbuffer, rhi::ClearOp{});
    rhi::ClearOp all;
    all.color = true;   // rgba defaults to opaque black
    all.depth = true;
    all.z = 1.0f;
    all.stencil = true;
    all.s = 0;
    f.clear(all);
}

// The game's mid-frame Clear(0x03): depth and stencil, no colour (survey §2.2).
void clear_depth_stencil(rhi::FrameList& f) {
    rhi::ClearOp ds;
    ds.depth = true;
    ds.z = 1.0f;
    ds.stencil = true;
    ds.s = 0;
    f.clear(ds);
}

void end_test_frame(rhi::FrameList& f) {
    f.end_pass();
    f.present();
}

}  // namespace

TEST_CASE_TEMPLATE("the GPU backends apply stencil masks and keep colour across a mid-frame depth-stencil clear",
                   Api, SdlGpuApi, Gles2Api) {
    rhi::GpuOptions options;
    options.probe_frames = {1, 2, 3};
    GpuFixture gpu(Api::kind, options);
    if (!gpu.backend) return;

    // Frame 1, the shadow-volume technique on a black screen. Stencil after the three stencil-only quads:
    //   columns   0-159: +1 then -1 = 0;  columns 160-319: +1 = 1;  columns 320-639: -1 clamped at 0 = 0.
    // The white quad with LEQUAL ref 1 passes where 1 <= stencil: columns 160-319 only, 160 * 480 = 76,800 of 307,200
    // pixels = 25.0%, 2 colours. A wrapping decrement would leave 255 on the right half (75.0%); colour written by the
    // ZERO/ONE quads would show white everywhere (100.0%).
    rhi::FrameList shadow;
    begin_test_frame(shadow, 1);
    draw_quad(shadow, 0.0f, 1.0f, kWhite, stencil_write(rhi::StencilOp::DecrementClamp));
    draw_quad(shadow, -1.0f, 0.0f, kWhite, stencil_write(rhi::StencilOp::IncrementClamp));
    draw_quad(shadow, -1.0f, -0.5f, kWhite, stencil_write(rhi::StencilOp::DecrementClamp));
    draw_quad(shadow, -1.0f, 1.0f, kWhite, stencil_test(rhi::CompareFunc::LessEqual, 1));
    end_test_frame(shadow);
    gpu.run(shadow);

    // Frame 2: the left half white, then a depth+stencil clear. The colour must survive: 50.0%, 2 colours (a clear
    // that also cleared colour would give 0.0%, 1 colour). The probe's reference stays the frame's last *colour*
    // clear, the black at the start.
    rhi::FrameList keep_colour;
    begin_test_frame(keep_colour, 2);
    draw_quad(keep_colour, -1.0f, 0.0f, kWhite, plain_pipeline());
    clear_depth_stencil(keep_colour);
    end_test_frame(keep_colour);
    gpu.run(keep_colour);

    // Frame 3: stencil 1 on the left half (invisible), a depth+stencil clear to 0, then a white quad over everything
    // that passes where the stencil equals 0. With the clear applied that is every pixel: 100.0%, 1 colour. Without it
    // only the right half: 50.0%, 2 colours.
    rhi::FrameList reset_stencil;
    begin_test_frame(reset_stencil, 3);
    draw_quad(reset_stencil, -1.0f, 0.0f, kWhite, stencil_write(rhi::StencilOp::Replace));
    clear_depth_stencil(reset_stencil);
    draw_quad(reset_stencil, -1.0f, 1.0f, kWhite, stencil_test(rhi::CompareFunc::Equal, 0));
    end_test_frame(reset_stencil);
    gpu.run(reset_stencil);

    // One frame that is not probed, then the backend goes: whether a probe is reported in its own execute() or later,
    // every line has arrived by now.
    rhi::FrameList idle;
    begin_test_frame(idle, 4);
    end_test_frame(idle);
    gpu.run(idle);
    gpu.backend.reset();

    const std::vector<std::string>& lines = gpu.lines;
    std::string all;
    for (const std::string& line : lines) all += line + "\n";
    INFO("lines the backend logged:\n", all);
    const auto logged = [&](const char* line) { return std::find(lines.begin(), lines.end(), line) != lines.end(); };
    CHECK(logged("probe frame 1: 25.0% differs from clear 000000, 2 colours"));
    CHECK(logged("probe frame 2: 50.0% differs from clear 000000, 2 colours"));
    CHECK(logged("probe frame 3: 100.0% differs from clear 000000, 1 colours"));
    CHECK(std::count_if(lines.begin(), lines.end(),
                        [](const std::string& l) { return l.rfind("probe frame ", 0) == 0; }) == 3);   // not frame 4
}

// ---- Depth, culling and min/max blending: what the GLES2 backend converts (gles2_backend.cpp, gl_formats.h) ----
namespace {

// A full-height quad from clip x0 to x1 at D3D depth z / w, its corners given as (x w, y w, z, w): a w other than 1
// checks that the depth GL stores is z / w (shaders/fixed.vert.glsl, to_gl_clip_space's 2z - w).
void draw_depth_quad(rhi::FrameList& f, float x0, float x1, float z, float w, const float rgba[4],
                     const rhi::PipelineState& pipeline, const rhi::Viewport& viewport) {
    TestClipVertex v[4] = {};
    const float xs[4] = {x0, x1, x0, x1};
    const float ys[4] = {1.0f, 1.0f, -1.0f, -1.0f};
    for (int i = 0; i < 4; ++i) {
        v[i].position[0] = xs[i] * w;
        v[i].position[1] = ys[i] * w;
        v[i].position[2] = z;
        v[i].position[3] = w;
        for (int c = 0; c < 4; ++c) v[i].diffuse[c] = rgba[c];
    }
    rhi::DrawCall call;
    call.pipeline = pipeline;
    call.program = diffuse_only_program();
    call.layout = clip_vertex_layout();
    call.viewport = viewport;
    call.vertices = f.append(v, sizeof v);
    call.prim = rhi::Prim::TriangleStrip;
    call.count = 4;
    f.draw(call);
}

rhi::PipelineState depth_less_equal() {
    rhi::PipelineState p;
    p.depth_enable = true;
    p.depth_func = rhi::CompareFunc::LessEqual;
    p.depth_write = true;
    return p;
}

}  // namespace

TEST_CASE_TEMPLATE("depth goes through the viewport's min_z and max_z, and the nearer of two quads shows", Api,
                   SdlGpuApi, Gles2Api) {
    TempDir dir("jsrf_depth_test");
    rhi::GpuOptions options;
    options.probe_frames = {1};
    options.probe_dir = dir.path.string();
    GpuFixture gpu(Api::kind, options);
    if (!gpu.backend) return;

    // Window depth = min_z + (z / w) (max_z - min_z) = 0.5 + 0.5 z / w with this viewport; depth is cleared to 0.75.
    const rhi::Viewport viewport{0, 0, 640, 480, 0.5f, 1.0f};
    const float red[4] = {1, 0, 0, 1}, green[4] = {0, 1, 0, 1}, blue[4] = {0, 0, 1, 1};
    rhi::ClearOp clear = color_clear(0, 0, 0);
    clear.z = 0.75f;
    gpu.run(frame(1, clear, nothing, [&](rhi::FrameList& f) {
        // Everywhere at z 0.6: depth 0.8 fails against the clear's 0.75. Were min_z and max_z ignored it would be 0.6
        // and pass, showing red on the right.
        draw_depth_quad(f, -1, 1, 0.6f, 1, red, depth_less_equal(), viewport);
        // The left half at z / w = 0.8 / 2 = 0.4: depth 0.7 passes. With z / w taken as GL's clip-space depth (no
        // 2z - w) it would be 0.85, and with 2z - 1 instead (w ignored) 0.825: both fail, leaving the left black.
        draw_depth_quad(f, -1, 0, 0.8f, 2, green, depth_less_equal(), viewport);
        // The left half again at z 0.46: depth 0.73 is behind the green quad's 0.7, so green stays.
        draw_depth_quad(f, -1, 0, 0.46f, 1, blue, depth_less_equal(), viewport);
    }));
    const std::filesystem::path bmp = dir.path / "frame_1.bmp";
    REQUIRE(std::filesystem::exists(bmp));
    const Rgb left = bmp_pixel(bmp, 160, 240), right = bmp_pixel(bmp, 480, 240);
    CHECK(left.r == 0);
    CHECK(left.g == 255);
    CHECK(left.b == 0);
    CHECK(right.r == 0);
    CHECK(right.g == 0);
    CHECK(right.b == 0);
}

TEST_CASE_TEMPLATE("culling removes the faces D3D's winding rule names", Api, SdlGpuApi, Gles2Api) {
    TempDir dir("jsrf_cull_test");
    rhi::GpuOptions options;
    options.probe_frames = {1, 2};
    options.probe_dir = dir.path.string();
    GpuFixture gpu(Api::kind, options);
    if (!gpu.backend) return;

    // The left triangle runs bottom-left, top, bottom-right: clockwise as D3D sees it on the screen. The right one has
    // the same shape listed the other way round: counter-clockwise. Their centroids are pixels (160, 280) and (480, 280).
    const std::vector<rhi_test::ColorVertex> clockwise = {
        {{-0.9f, -0.5f, 0.5f, 1}, {1, 0, 0, 1}}, {{-0.5f, 0.5f, 0.5f, 1}, {1, 0, 0, 1}}, {{-0.1f, -0.5f, 0.5f, 1}, {1, 0, 0, 1}}};
    const std::vector<rhi_test::ColorVertex> counter_clockwise = {
        {{0.9f, -0.5f, 0.5f, 1}, {0, 1, 0, 1}}, {{0.5f, 0.5f, 0.5f, 1}, {0, 1, 0, 1}}, {{0.1f, -0.5f, 0.5f, 1}, {0, 1, 0, 1}}};
    const auto both = [&](rhi::CullMode cull) {
        return [&, cull](rhi::FrameList& f) {
            for (const auto* triangle : {&clockwise, &counter_clockwise}) {
                rhi::DrawCall d = rhi_test::color_draw(f, *triangle);
                d.pipeline.cull = cull;
                d.pipeline.front_face = rhi::FrontFace::Clockwise;   // D3D's default: clockwise faces the viewer
                f.draw(d);
            }
        };
    };
    gpu.run(frame(1, color_clear(0, 0, 0), nothing, both(rhi::CullMode::Back)));    // keeps the clockwise one
    gpu.run(frame(2, color_clear(0, 0, 0), nothing, both(rhi::CullMode::Front)));   // keeps the counter-clockwise one
    const Rgb back_left = bmp_pixel(dir.path / "frame_1.bmp", 160, 280);
    const Rgb back_right = bmp_pixel(dir.path / "frame_1.bmp", 480, 280);
    CHECK(back_left.r == 255);
    CHECK(back_right.g == 0);
    const Rgb front_left = bmp_pixel(dir.path / "frame_2.bmp", 160, 280);
    const Rgb front_right = bmp_pixel(dir.path / "frame_2.bmp", 480, 280);
    CHECK(front_left.r == 0);
    CHECK(front_right.g == 255);
}

TEST_CASE_TEMPLATE("Min and Max blending keep the smaller and the larger channel", Api, SdlGpuApi, Gles2Api) {
    TempDir dir("jsrf_minmax_test");
    rhi::GpuOptions options;
    options.probe_frames = {1};
    options.probe_dir = dir.path.string();
    GpuFixture gpu(Api::kind, options);
    if (!gpu.backend) return;

    // The clear is (64, 128, 192) and the source (128, 96, 160), so each channel picks a different side. The blend
    // factors are ignored by both equations (D3DBLENDOP_MIN/MAX, EXT_blend_minmax); One/One would add if they were not.
    const float source[4] = {128 / 255.0f, 96 / 255.0f, 160 / 255.0f, 1.0f};
    const auto blend = [](rhi::BlendOp op) {
        rhi::PipelineState p = plain_pipeline();
        p.blend_enable = true;
        p.src = rhi::BlendFactor::One;
        p.dst = rhi::BlendFactor::One;
        p.blend_op = op;
        return p;
    };
    gpu.run(frame(1, color_clear(64 / 255.0f, 128 / 255.0f, 192 / 255.0f), nothing, [&](rhi::FrameList& f) {
        draw_quad(f, -1, 0, source, blend(rhi::BlendOp::Min));
        draw_quad(f, 0, 1, source, blend(rhi::BlendOp::Max));
    }));
    const Rgb smaller = bmp_pixel(dir.path / "frame_1.bmp", 160, 240);
    const Rgb larger = bmp_pixel(dir.path / "frame_1.bmp", 480, 240);
    CHECK(smaller.r == 64);
    CHECK(smaller.g == 96);
    CHECK(smaller.b == 160);
    CHECK(larger.r == 128);
    CHECK(larger.g == 128);
    CHECK(larger.b == 192);
}

// ---- The register-combiner path (spec M5-D1) against the CPU reference xshader::combiner (spec M5 §3) ----
namespace {

namespace cmb = xshader::combiner;

void put(float out[4], const cmb::Vec4& v) {
    out[0] = v.r;
    out[1] = v.g;
    out[2] = v.b;
    out[3] = v.a;
}

// The same conversion xd3d8 makes for a draw: the reference's Config as the backend's uniform block.
rhi::CombinerUniforms combiner_uniforms(const cmb::Config& c) {
    rhi::CombinerUniforms u;
    for (int i = 0; i < 8; ++i) {
        u.rgb_inputs[i] = c.rgb_inputs[i];
        u.rgb_outputs[i] = c.rgb_outputs[i];
        u.alpha_inputs[i] = c.alpha_inputs[i];
        u.alpha_outputs[i] = c.alpha_outputs[i];
        put(u.c0[i], c.c0[i]);
        put(u.c1[i], c.c1[i]);
    }
    put(u.final_c0, c.final_c0);
    put(u.final_c1, c.final_c1);
    put(u.fog_color, c.fog_color);
    u.final_abcd = c.final_abcd;
    u.final_efg = c.final_efg;
    u.stage_count = c.stage_count;
    u.flags = (c.mux_msb ? rhi::kCombinerMuxMsb : 0u) | (c.unique_c0 ? rhi::kCombinerUniqueC0 : 0u) |
              (c.unique_c1 ? rhi::kCombinerUniqueC1 : 0u) | (c.specular_enable ? rhi::kCombinerSpecular : 0u) |
              (c.input_texture & 0x00FF0000u);
    for (int s = 0; s < 4; ++s) {
        u.texture_modes[s] = cmb::texture_mode(c.texture_modes, s);
        for (int k = 0; k < 4; ++k) u.bump[s][k] = c.bump[s][k];
    }
    return u;
}

cmb::Vec4 color(float r, float g, float b, float a) {
    cmb::Vec4 v;
    v.r = r;
    v.g = g;
    v.b = b;
    v.a = a;
    return v;
}

uint8_t byte_of(float x) {
    return uint8_t(std::lround(std::min(1.0f, std::max(0.0f, x)) * 255.0f));
}

// Combiner configurations covering each rule (stage products, dot products, mux, sum, output mappings, constants,
// blue-to-alpha, the final combiner with E*F and V1+R0, the fixed-function default with specular).
std::vector<cmb::Config> combiner_cases() {
    std::vector<cmb::Config> cases;
    cmb::Config cel;   // the game's 5-stage cel-shading chain (spec M5 §1 census, test_combiner.cpp)
    cel.stage_count = 5;
    cel.mux_msb = cel.unique_c0 = cel.unique_c1 = true;
    cel.texture_modes = 0x8421;
    const uint32_t rgb_in[5] = {0xC4C80000, 0xC1CA0000, 0x1DCACC3D, 0xC1CB0000, 0x1DCBCC3D};
    const uint32_t rgb_out[5] = {0x000000C0, 0x000000D0, 0x00000C00, 0x000000D0, 0x00000C00};
    const uint32_t alpha_in[5] = {0xD4D81010, 0xD1DA1010, 0, 0xD1DB1010, 0};
    const uint32_t alpha_out[5] = {0x000000C0, 0x000000D0, 0, 0x000000D0, 0};
    for (int s = 0; s < 5; ++s) {
        cel.rgb_inputs[s] = rgb_in[s];
        cel.rgb_outputs[s] = rgb_out[s];
        cel.alpha_inputs[s] = alpha_in[s];
        cel.alpha_outputs[s] = alpha_out[s];
    }
    cel.c0[1] = color(1, 1, 1, 1);
    cel.c0[3] = color(0.5f, 0.5f, 0.5f, 0.5f);
    cases.push_back(cel);

    cmb::Config dot_mux;   // R1 = dot(T0, V0) with blue-to-alpha; R0 = mux(T1, T2) by R0.a (T0.a); final R0 * (1 - R1)
    dot_mux.stage_count = 2;
    dot_mux.mux_msb = true;
    dot_mux.texture_modes = 0x8421;
    dot_mux.rgb_inputs[0] = 0xC8C40000;
    dot_mux.rgb_outputs[0] = (0x82u << 12) | (0xDu << 4);   // AB dot, AB blue-to-alpha -> R1
    dot_mux.rgb_inputs[1] = 0x09200A20;                     // T1 * 1, T2 * 1 (unsigned identity, inverted ZERO)
    dot_mux.rgb_outputs[1] = (0x04u << 12) | (0xCu << 8);   // mux -> R0
    dot_mux.final_abcd = 0x0D000C00;                        // A = R1, B = 0, C = R0, D = 0
    dot_mux.final_efg = 0x00001D00;                         // G = R1.a
    cases.push_back(dot_mux);

    cmb::Config final_extra;   // R0 = T3 * C0 shifted left 1; final D = E*F (T0*V0), C = V1+R0 with COMPLEMENT_R0
    final_extra.stage_count = 1;
    final_extra.texture_modes = 0x8421;
    final_extra.rgb_inputs[0] = 0x0B010000;
    final_extra.rgb_outputs[0] = (0x10u << 12) | (0xCu << 4);
    final_extra.c0[0] = color(0.25f, 0.5f, 0.75f, 1.0f);
    final_extra.final_abcd = 0x00000E0F;
    final_extra.final_efg = 0x08043420u;                    // E = T0, F = V0, G = 1 - V0.a, COMPLEMENT_R0
    cases.push_back(final_extra);

    cmb::Config specular = final_extra;   // no final combiner: the fixed-function default, with specular added
    specular.final_abcd = specular.final_efg = 0;
    specular.specular_enable = true;
    cases.push_back(specular);
    return cases;
}

}  // namespace

TEST_CASE_TEMPLATE("the combiner path draws what xshader::combiner computes, within 2/255", Api, SdlGpuApi, Gles2Api) {
    TempDir dir("jsrf_combiner_test");
    const std::vector<cmb::Config> cases = combiner_cases();
    rhi::SdlGpuOptions options;
    for (size_t i = 0; i < cases.size(); ++i) options.probe_frames.push_back(i + 1);
    options.probe_dir = dir.path.string();
    GpuFixture gpu(Api::kind, options);
    if (!gpu.backend) return;

    // Four 1x1 textures and the vertex colours every case uses.
    const cmb::Vec4 texel[4] = {color(0.6f, 0.4f, 0.2f, 0.8f), color(0.1f, 0.9f, 0.3f, 0.5f),
                                color(0.7f, 0.2f, 0.5f, 0.6f), color(0.3f, 0.3f, 0.9f, 0.25f)};
    const cmb::Vec4 diffuse = color(0.8f, 0.6f, 0.4f, 1.0f);
    const cmb::Vec4 specular_color = color(0.1f, 0.2f, 0.3f, 0.0f);
    struct Vertex {
        float position[4];
        float diffuse[4];
        float specular[4];
        float uv[4][4];
    };
    std::vector<Vertex> triangle(3);
    const float corners[3][2] = {{-1, -1}, {-1, 3}, {3, -1}};
    for (int v = 0; v < 3; ++v) {
        Vertex& x = triangle[v];
        x.position[0] = corners[v][0];
        x.position[1] = corners[v][1];
        x.position[2] = 0.5f;
        x.position[3] = 1.0f;
        put(x.diffuse, diffuse);
        put(x.specular, specular_color);
        for (int s = 0; s < 4; ++s) {
            x.uv[s][0] = x.uv[s][1] = 0.5f;
            x.uv[s][2] = 0.0f;
            x.uv[s][3] = 1.0f;
        }
    }
    for (size_t i = 0; i < cases.size(); ++i) {
        gpu.run(frame(
            i + 1, color_clear(0, 0, 0),
            [&](rhi::FrameList& f) {
                if (i != 0) return;
                for (int s = 0; s < 4; ++s) {
                    const uint8_t rgba[4] = {byte_of(texel[s].r), byte_of(texel[s].g), byte_of(texel[s].b),
                                             byte_of(texel[s].a)};
                    f.create_texture(rhi::TextureId(s + 1), rhi::TextureDesc{rhi::TextureFormat::RGBA8, 1, 1, 1});
                    f.update_texture(rhi::TextureId(s + 1), 0, rgba, sizeof rgba);
                }
            },
            [&](rhi::FrameList& f) {
                rhi::DrawCall d;
                d.program.vertex = rhi::VertexMode::PreTransformed;
                d.program.combiners = true;
                d.program.combiner_textures = 0xF;
                d.combiner = combiner_uniforms(cases[i]);
                d.layout.stride = sizeof(Vertex);
                d.layout.count = 7;
                d.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
                d.layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::Float4, 16};
                d.layout.attributes[2] = {rhi::AttribSlot::Specular, rhi::AttribType::Float4, 32};
                d.layout.attributes[3] = {rhi::AttribSlot::Tex0, rhi::AttribType::Float4, 48};
                d.layout.attributes[4] = {rhi::AttribSlot::Tex1, rhi::AttribType::Float4, 64};
                d.layout.attributes[5] = {rhi::AttribSlot::Tex2, rhi::AttribType::Float4, 80};
                d.layout.attributes[6] = {rhi::AttribSlot::Tex3, rhi::AttribType::Float4, 96};
                for (int s = 0; s < 4; ++s) {
                    d.textures[s].texture = rhi::TextureId(s + 1);
                    d.textures[s].sampler.min = d.textures[s].sampler.mag = rhi::Filter::Point;
                }
                d.vertices = f.append(triangle.data(), triangle.size() * sizeof(Vertex));
                d.count = 3;
                f.draw(d);
            }));
    }
    gpu.backend.reset();   // every probe has been written by now
    for (size_t i = 0; i < cases.size(); ++i) {
        cmb::Inputs in;
        for (int s = 0; s < 4; ++s) {
            // The texel as the GPU sees it: the stored byte.
            in.t[s] = color(byte_of(texel[s].r) / 255.0f, byte_of(texel[s].g) / 255.0f, byte_of(texel[s].b) / 255.0f,
                            byte_of(texel[s].a) / 255.0f);
        }
        in.v0 = diffuse;
        in.v1 = specular_color;
        const cmb::Vec4 want = cmb::run(cases[i], in);
        const std::filesystem::path bmp = dir.path / ("frame_" + std::to_string(i + 1) + ".bmp");
        REQUIRE(std::filesystem::exists(bmp));
        const Rgb got = bmp_pixel(bmp, 320, 240);
        INFO("case ", i, ": want ", int(byte_of(want.r)), ",", int(byte_of(want.g)), ",", int(byte_of(want.b)),
             " got ", got.r, ",", got.g, ",", got.b);
        CHECK(std::abs(got.r - int(byte_of(want.r))) <= 2);
        CHECK(std::abs(got.g - int(byte_of(want.g))) <= 2);
        CHECK(std::abs(got.b - int(byte_of(want.b))) <= 2);
    }
}

// ---- The texture stages, the mux and the alpha halves on the GPU (spec M5 §2.1, §3; final review I3) ----
namespace {

// A stage texture of the stage-mode test: RGBA8 bytes, row by row.
struct StageTexture {
    uint32_t width, height;
    std::vector<uint8_t> rgba;
};

// The test's four textures. Stage 0's single texel reads as the signed offsets s = 64/127 (blue) and t = -56/127
// (green), and its alpha 0x41 is odd but below one half (LSB and MSB mux disagree). The others have distinct texels.
std::vector<StageTexture> stage_textures() {
    return {
        {1, 1, {30, 200, 64, 0x41}},
        {2, 2, {200, 100, 100, 200, 0, 220, 30, 100, 40, 40, 240, 50, 250, 250, 10, 255}},
        {2, 1, {240, 120, 0, 180, 0, 120, 240, 60}},
        {2, 2, {60, 60, 60, 30, 255, 0, 128, 90, 128, 255, 0, 150, 0, 128, 255, 210}},
    };
}

// Point sampling with clamped addressing, as the test's samplers are set: the CPU side of the comparison.
cmb::Vec4 point_sample(const StageTexture& t, float u, float v) {
    const auto texel = [](float c, uint32_t size) {
        const int i = int(std::floor(c * float(size)));
        return uint32_t(std::min(std::max(i, 0), int(size) - 1));
    };
    const uint8_t* p = &t.rgba[(texel(v, t.height) * t.width + texel(u, t.width)) * 4];
    return color(p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f, p[3] / 255.0f);
}

uint32_t stage_modes(uint32_t m0, uint32_t m1, uint32_t m2, uint32_t m3) {
    return m0 | (m1 << 5) | (m2 << 10) | (m3 << 15);
}

// One general stage that copies `reg` (its alpha in all three channels when `alpha`) into R0, which the default final
// combiner outputs: A = reg, B = 1 (ZERO, UNSIGNED_INVERT), AB -> R0.
cmb::Config show(uint32_t reg, bool alpha, uint32_t modes) {
    cmb::Config c;
    c.stage_count = 1;
    c.texture_modes = modes;
    c.rgb_inputs[0] = ((reg | (alpha ? 0x10u : 0u)) << 24) | (0x20u << 16);
    c.rgb_outputs[0] = cmb::kR0 << 4;
    return c;
}

struct StageCase {
    const char* name;
    cmb::Config config;
    float uv[4][4];
};

std::vector<StageCase> stage_cases() {
    using namespace cmb;
    const uint32_t none_pass_2d = stage_modes(kModeNone, kModePassThru, kModeProject2D, kModeProject2D);
    const float plain[4][4] = {
        {0.5f, 0.5f, 0, 1}, {0.25f, 0.75f, 1.5f, 0.3f}, {0.7f, 0.5f, 0, 2}, {0.25f, 0.25f, 0, 1}};
    std::vector<StageCase> cases;
    const auto add = [&cases](const char* name, const cmb::Config& c, const float uv[4][4]) {
        StageCase k{name, c, {}};
        for (int s = 0; s < 4; ++s)
            for (int i = 0; i < 4; ++i) k.uv[s][i] = uv[s][i];
        cases.push_back(k);
    };
    add("NONE reads (0, 0, 0)", show(kT0, false, none_pass_2d), plain);
    add("NONE reads alpha 1", show(kT0, true, none_pass_2d), plain);
    add("PASSTHRU reads its saturated coordinates", show(kT1, false, none_pass_2d), plain);
    add("PROJECT2D divides by w = 2", show(kT2, false, none_pass_2d), plain);

    // BUMPENVMAP on stage 1 from stage 0, with a matrix that is not symmetric (M00, M01, M10, M11).
    cmb::Config bump1 = show(kT1, false, stage_modes(kModeProject2D, kModeBumpEnvMap, kModeNone, kModeNone));
    const float m1[4] = {0.1f, 0.6f, 0.5f, -0.1f};
    for (int k = 0; k < 4; ++k) bump1.bump[1][k] = m1[k];
    const float bump1_uv[4][4] = {{0.5f, 0.5f, 0, 1}, {0.6f, 0.25f, 0, 1}, {0, 0, 0, 1}, {0, 0, 0, 1}};
    add("BUMPENVMAP on stage 1 offsets by M x (s, t)", bump1, bump1_uv);

    // BUMPENVMAP on stage 3 from the stage PSInputTexture names: stage 1.
    cmb::Config bump3 = show(kT3, false, stage_modes(kModeProject2D, kModeProject2D, kModeProject2D, kModeBumpEnvMap));
    bump3.input_texture = 0x00100000;
    bump3.bump[3][0] = bump3.bump[3][3] = 0.5f;
    const float bump3_uv[4][4] = {{0.5f, 0.5f, 0, 1}, {0.25f, 0.25f, 0, 1}, {0.25f, 0.5f, 0, 1}, {0.25f, 0.25f, 0, 1}};
    add("BUMPENVMAP on stage 3 reads the stage PSInputTexture names", bump3, bump3_uv);

    // The mux, AB = T1 and CD = T2, on R0.a = T0.a = 0x41: odd (LSB picks CD) but below one half (MSB picks AB).
    cmb::Config mux;
    mux.stage_count = 1;
    mux.texture_modes = stage_modes(kModeProject2D, kModeProject2D, kModeProject2D, kModeNone);
    mux.rgb_inputs[0] = (kT1 << 24) | (0x20u << 16) | (kT2 << 8) | 0x20u;
    mux.rgb_outputs[0] = (0x04u << 12) | (kR0 << 8);   // mux -> R0
    const float mux_uv[4][4] = {{0.5f, 0.5f, 0, 1}, {0.25f, 0.25f, 0, 1}, {0.25f, 0.5f, 0, 1}, {0, 0, 0, 1}};
    add("LSB mux", mux, mux_uv);
    mux.mux_msb = true;
    add("MSB mux", mux, mux_uv);

    // The alpha half: R1.a = T1.a * T2.a; the final combiner shows it in RGB (C = R1.a, A = B = D = 0) and as G.
    cmb::Config alpha;
    alpha.stage_count = 1;
    alpha.texture_modes = stage_modes(kModeProject2D, kModeProject2D, kModeProject2D, kModeProject2D);
    alpha.alpha_inputs[0] = ((kT1 | 0x10u) << 24) | ((kT2 | 0x10u) << 16);
    alpha.alpha_outputs[0] = kR1 << 4;
    alpha.final_abcd = (kR1 | 0x10u) << 8;
    alpha.final_efg = (kR1 | 0x10u) << 8;
    add("the alpha half, routed into RGB by the final combiner", alpha, mux_uv);
    return cases;
}

}  // namespace

TEST_CASE_TEMPLATE("the combiner path's texture modes, mux and alpha halves match xshader::combiner, within 2/255", Api, SdlGpuApi, Gles2Api) {
    TempDir dir("jsrf_combiner_stage_test");
    const std::vector<StageCase> cases = stage_cases();
    const std::vector<StageTexture> textures = stage_textures();
    rhi::SdlGpuOptions options;
    for (size_t i = 0; i < cases.size(); ++i) options.probe_frames.push_back(i + 1);
    options.probe_dir = dir.path.string();
    GpuFixture gpu(Api::kind, options);
    if (!gpu.backend) return;

    const cmb::Vec4 diffuse = color(0.8f, 0.6f, 0.4f, 1.0f);
    struct Vertex {
        float position[4];
        float diffuse[4];
        float specular[4];
        float uv[4][4];
    };
    const float corners[3][2] = {{-1, -1}, {-1, 3}, {3, -1}};
    for (size_t i = 0; i < cases.size(); ++i) {
        std::vector<Vertex> triangle(3);
        for (int v = 0; v < 3; ++v) {
            Vertex& x = triangle[v];
            x.position[0] = corners[v][0];
            x.position[1] = corners[v][1];
            x.position[2] = 0.5f;
            x.position[3] = 1.0f;
            put(x.diffuse, diffuse);
            put(x.specular, color(0, 0, 0, 0));
            for (int s = 0; s < 4; ++s)
                for (int k = 0; k < 4; ++k) x.uv[s][k] = cases[i].uv[s][k];   // the same at every corner
        }
        gpu.run(frame(
            i + 1, color_clear(0, 0, 0),
            [&](rhi::FrameList& f) {
                if (i != 0) return;
                for (int s = 0; s < 4; ++s) {
                    const StageTexture& t = textures[size_t(s)];
                    f.create_texture(rhi::TextureId(s + 1),
                                     rhi::TextureDesc{rhi::TextureFormat::RGBA8, t.width, t.height, 1});
                    f.update_texture(rhi::TextureId(s + 1), 0, t.rgba.data(), t.rgba.size());
                }
            },
            [&](rhi::FrameList& f) {
                rhi::DrawCall d;
                d.program.vertex = rhi::VertexMode::PreTransformed;
                d.program.combiners = true;
                d.program.combiner_textures = 0xF;
                d.program.tex_source[1] = rhi::TexSource::UV1;   // as xd3d8 keys pre-transformed draws
                d.combiner = combiner_uniforms(cases[i].config);
                d.layout.stride = sizeof(Vertex);
                d.layout.count = 7;
                d.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
                d.layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::Float4, 16};
                d.layout.attributes[2] = {rhi::AttribSlot::Specular, rhi::AttribType::Float4, 32};
                d.layout.attributes[3] = {rhi::AttribSlot::Tex0, rhi::AttribType::Float4, 48};
                d.layout.attributes[4] = {rhi::AttribSlot::Tex1, rhi::AttribType::Float4, 64};
                d.layout.attributes[5] = {rhi::AttribSlot::Tex2, rhi::AttribType::Float4, 80};
                d.layout.attributes[6] = {rhi::AttribSlot::Tex3, rhi::AttribType::Float4, 96};
                for (int s = 0; s < 4; ++s) {
                    d.textures[s].texture = rhi::TextureId(s + 1);
                    d.textures[s].sampler.min = d.textures[s].sampler.mag = rhi::Filter::Point;
                    d.textures[s].sampler.u = d.textures[s].sampler.v = rhi::AddressMode::Clamp;
                }
                d.vertices = f.append(triangle.data(), triangle.size() * sizeof(Vertex));
                d.count = 3;
                f.draw(d);
            }));
    }
    gpu.backend.reset();   // every probe has been written by now
    for (size_t i = 0; i < cases.size(); ++i) {
        const cmb::Sampler sample = [&textures](int stage, float u, float v) {
            return point_sample(textures[size_t(stage)], u, v);
        };
        cmb::Inputs in;
        cmb::stage_values(cases[i].config, cases[i].uv, sample, in.t);
        in.v0 = diffuse;
        in.v1 = color(0, 0, 0, 0);
        const cmb::Vec4 want = cmb::run(cases[i].config, in);
        const std::filesystem::path bmp = dir.path / ("frame_" + std::to_string(i + 1) + ".bmp");
        REQUIRE(std::filesystem::exists(bmp));
        const Rgb got = bmp_pixel(bmp, 320, 240);
        INFO(std::string(cases[i].name), ": want ", int(byte_of(want.r)), ",", int(byte_of(want.g)), ",",
             int(byte_of(want.b)), " got ", got.r, ",", got.g, ",", got.b);
        CHECK(std::abs(got.r - int(byte_of(want.r))) <= 2);
        CHECK(std::abs(got.g - int(byte_of(want.g))) <= 2);
        CHECK(std::abs(got.b - int(byte_of(want.b))) <= 2);
    }
}

TEST_CASE_TEMPLATE("a pass draws into a target texture, and the back buffer samples it the right way up (spec M8-D3)", Api, SdlGpuApi, Gles2Api) {
    TempDir dir("jsrf_target_test");
    rhi::SdlGpuOptions options;
    options.probe_frames = {1, 2};
    options.probe_dir = dir.path.string();
    GpuFixture gpu(Api::kind, options);
    if (!gpu.backend) return;

    // The target's top-left quadrant is red, the rest green (cleared). Clip space: x right, y up.
    const std::vector<rhi_test::ColorVertex> top_left = {{{-1, 0, 0.5f, 1}, {1, 0, 0, 1}}, {{-1, 1, 0.5f, 1}, {1, 0, 0, 1}},
                                                         {{0, 0, 0.5f, 1}, {1, 0, 0, 1}}, {{0, 0, 0.5f, 1}, {1, 0, 0, 1}},
                                                         {{-1, 1, 0.5f, 1}, {1, 0, 0, 1}}, {{0, 1, 0.5f, 1}, {1, 0, 0, 1}}};
    // A full-screen triangle whose UVs map the [-1, 1] square onto [0, 1]: u = (x + 1) / 2, v = (1 - y) / 2.
    struct TexturedVertex {
        float position[4];
        float uv[2];
    };
    const TexturedVertex screen[3] = {{{-1, -1, 0.5f, 1}, {0, 1}}, {{-1, 3, 0.5f, 1}, {0, -1}}, {{3, -1, 0.5f, 1}, {2, 1}}};
    const auto sample_target = [&](rhi::FrameList& f) {
        rhi::DrawCall d;
        d.program.vertex = rhi::VertexMode::PreTransformed;
        d.program.stages[0] = {rhi::StageOp::SelectArg1, rhi::StageArg::Texture, rhi::StageArg::Current,
                               rhi::StageOp::SelectArg1, rhi::StageArg::Texture, rhi::StageArg::Current};
        d.layout.stride = sizeof(TexturedVertex);
        d.layout.count = 2;
        d.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
        d.layout.attributes[1] = {rhi::AttribSlot::Tex0, rhi::AttribType::Float2, 16};
        d.textures[0].texture = 10;
        d.textures[0].sampler.min = d.textures[0].sampler.mag = rhi::Filter::Point;
        d.textures[0].sampler.u = d.textures[0].sampler.v = rhi::AddressMode::Clamp;
        d.vertices = f.append(screen, sizeof screen);
        d.count = 3;
        f.draw(d);
    };
    rhi::FrameList f;
    f.begin_frame(1);
    f.create_texture(10, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 64, 64, 1, rhi::TextureUsage::ColorTarget});
    f.create_texture(11, rhi::TextureDesc{rhi::TextureFormat::D24S8, 64, 64, 1, rhi::TextureUsage::DepthTarget});
    f.begin_pass(rhi::Target{10, 11}, color_clear(0, 1, 0));
    rhi::DrawCall quad = rhi_test::color_draw(f, top_left);
    quad.viewport = rhi::Viewport{0, 0, 64, 64, 0, 1};   // in pixels of the pass's target
    f.draw(quad);
    f.end_pass();
    f.begin_pass(rhi::Target::Backbuffer, color_clear(0, 0, 0));
    sample_target(f);
    f.end_pass();
    f.present();
    gpu.run(f);
    const std::filesystem::path bmp = dir.path / "frame_1.bmp";
    REQUIRE(std::filesystem::exists(bmp));
    const Rgb upper_left = bmp_pixel(bmp, 160, 120), lower_left = bmp_pixel(bmp, 160, 360);
    const Rgb upper_right = bmp_pixel(bmp, 480, 120);
    CHECK(upper_left.r == 255);
    CHECK(upper_left.g == 0);
    CHECK(lower_left.g == 255);
    CHECK(lower_left.r == 0);
    CHECK(upper_right.g == 255);

    // The target keeps what it holds into later frames: frame 2 only samples it.
    rhi::FrameList again;
    again.begin_frame(2);
    again.begin_pass(rhi::Target::Backbuffer, color_clear(0, 0, 0));
    sample_target(again);
    again.end_pass();
    again.present();
    gpu.run(again);
    const Rgb kept = bmp_pixel(dir.path / "frame_2.bmp", 160, 120);
    CHECK(kept.r == 255);
    CHECK(kept.g == 0);
}

TEST_CASE_TEMPLATE("a target keeps its image when a later pass draws to it without its depth texture (spec M8-D3)", Api, SdlGpuApi, Gles2Api) {
    TempDir dir("jsrf_target_keep_test");
    rhi::SdlGpuOptions options;
    options.probe_frames = {2};
    options.probe_dir = dir.path.string();
    GpuFixture gpu(Api::kind, options);
    if (!gpu.backend) return;
    // Frame 1: the target with its depth texture, cleared red.
    rhi::FrameList first;
    first.begin_frame(1);
    first.create_texture(10, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 64, 64, 1, rhi::TextureUsage::ColorTarget});
    first.create_texture(11, rhi::TextureDesc{rhi::TextureFormat::D24S8, 64, 64, 1, rhi::TextureUsage::DepthTarget});
    first.begin_pass(rhi::Target{10, 11}, color_clear(1, 0, 0));
    first.end_pass();
    first.begin_pass(rhi::Target::Backbuffer, color_clear(0, 0, 0));
    first.end_pass();
    first.present();
    gpu.run(first);
    // Frame 2: a pass on the target with no depth texture (a fresh scratch depth) that clears nothing, then the back
    // buffer samples the target: still red.
    struct TexturedVertex {
        float position[4];
        float uv[2];
    };
    const TexturedVertex screen[3] = {{{-1, -1, 0.5f, 1}, {0, 1}}, {{-1, 3, 0.5f, 1}, {0, -1}}, {{3, -1, 0.5f, 1}, {2, 1}}};
    rhi::FrameList second;
    second.begin_frame(2);
    second.begin_pass(rhi::Target{10, 0}, rhi::ClearOp{});
    second.end_pass();
    second.begin_pass(rhi::Target::Backbuffer, color_clear(0, 0, 0));
    rhi::DrawCall d;
    d.program.vertex = rhi::VertexMode::PreTransformed;
    d.program.stages[0] = {rhi::StageOp::SelectArg1, rhi::StageArg::Texture, rhi::StageArg::Current,
                           rhi::StageOp::SelectArg1, rhi::StageArg::Texture, rhi::StageArg::Current};
    d.layout.stride = sizeof(TexturedVertex);
    d.layout.count = 2;
    d.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
    d.layout.attributes[1] = {rhi::AttribSlot::Tex0, rhi::AttribType::Float2, 16};
    d.textures[0].texture = 10;
    d.vertices = second.append(screen, sizeof screen);
    d.count = 3;
    second.draw(d);
    second.end_pass();
    second.present();
    gpu.run(second);
    const Rgb kept = bmp_pixel(dir.path / "frame_2.bmp", 320, 240);
    CHECK(kept.r == 255);
    CHECK(kept.g == 0);
}
