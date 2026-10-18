#include "raster_offset_checks.h"

#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <rhi/vertex_payload.h>
#include <xshader/xshader.h>

#include "microcode_builder.h"   // tests/xshader: NV2A microcode from field values (facts note §3)
#include "smoke_log.h"

// Two draw paths reach the rasterizer differently: an NV2A program leaves window coordinates, which the renderer's tail
// turns into clip space for a full-target viewport (spec M17 "Viewport and orientation"); a pre-transformed draw
// carries clip coordinates through DrawCall::viewport. GL's conventions are the reference for both (the GLES2 path and
// the CPU references follow them): pixel (i, j) is covered when its centre (i + 0.5, j + 0.5), in window coordinates
// with row 0 at the top, lies inside the primitive, and a point-sampled texture returns the texel under the sample's
// texture coordinate. The cases keep every centre a quarter pixel from an edge and every coordinate a quarter texel
// from a texel border, so no tie-breaking rule is involved and a half-pixel offset in either renderer path shows as a
// whole pixel or a whole texel.

namespace {
using namespace rhi;
namespace xt = xshader_test;
using Color = std::array<uint8_t, 4>;

constexpr TextureId kTexture = 960000;   // apart from the other families' textures
constexpr unsigned kSize = 64;           // the texture: 64x64 RGBA8, one level
// Texel (x, y) of the texture: unique red and green, so a texel off by one in either axis shows.
Color texel_colour(unsigned x, unsigned y) { return {uint8_t(x * 4), uint8_t(y * 4), 128, 255}; }

// The NV2A program: mov oPos, v0 (window coordinates); mov oD0, c[-96] (white); mov oT0, v1 (END). Output registers:
// oPos 0, oD0 3, oT0 9 (facts note §3).
std::vector<uint32_t> nv2a_words() {
    xt::Fields position;
    position.mac = xt::kMacMov; position.a_mux = xt::kMuxInput; position.input = 0;
    position.out_mask = 15; position.out_address = xt::output_address(0);
    xt::Fields colour;
    colour.mac = xt::kMacMov; colour.a_mux = xt::kMuxConstant; colour.constant = 0;   // c[-96]
    colour.out_mask = 15; colour.out_address = xt::output_address(3);
    xt::Fields uv;
    uv.mac = xt::kMacMov; uv.a_mux = xt::kMuxInput; uv.input = 1;
    uv.out_mask = 15; uv.out_address = xt::output_address(9); uv.final = 1;
    return xt::program({xt::encode(position), xt::encode(colour), xt::encode(uv)});
}

// One quad: window-coordinate corners (x0, y0)-(x1, y1), texture coordinates (0, 0)-(1, 1), as a triangle strip.
struct Quad { float x0, y0, x1, y1; };

// The three ways a draw's position reaches the rasterizer.
enum class Path { Nv2a, PreTransformed, FixedFunction };
const char* path_name(Path path) {
    return path == Path::Nv2a ? "NV2A" : path == Path::PreTransformed ? "pre-transformed" : "fixed-function";
}
// A fixed-function draw's viewport starts at the NV2A screen-space offset (xd3d8 draw_state.cpp viewport: the D3D
// viewport (0, 0, 640, 480) plus 0.53125), which the window positions below include.
constexpr float kScreenSpaceOffset = 0.53125f;

bool draw_quad(SmokeRenderer& backend, const Quad& q, Path path, bool textured, unsigned frame_number,
               std::string& err) {
    const bool nv2a = path == Path::Nv2a;
    FrameList frame;
    frame.begin_frame(61000 + frame_number);
    ClearOp clear;
    clear.color = true;   // opaque black
    frame.begin_pass({}, clear);
    DrawCall draw;
    const float xs[4] = {q.x0, q.x1, q.x0, q.x1}, ys[4] = {q.y0, q.y0, q.y1, q.y1};
    const float us[4] = {0, 1, 0, 1}, vs[4] = {0, 0, 1, 1};
    float vertices[4][8];
    for (unsigned i = 0; i < 4; ++i) {
        if (nv2a) {
            vertices[i][0] = xs[i]; vertices[i][1] = ys[i];   // window coordinates
        } else {
            // D3D clip space (y up, row 0 at the top) for the draw's viewport: (0, 0) for a pre-transformed draw, the
            // screen-space offset for a fixed-function one, whose identity matrices pass the position through.
            const float origin = path == Path::FixedFunction ? kScreenSpaceOffset : 0.0f;
            vertices[i][0] = 2.0f * (xs[i] - origin) / 640.0f - 1.0f;
            vertices[i][1] = 1.0f - 2.0f * (ys[i] - origin) / 480.0f;
        }
        vertices[i][2] = 0.5f; vertices[i][3] = 1.0f;
        vertices[i][4] = us[i]; vertices[i][5] = vs[i]; vertices[i][6] = 0.0f; vertices[i][7] = 1.0f;
    }
    draw.vertices = frame.append(vertices, sizeof vertices);
    draw.prim = Prim::TriangleStrip;
    draw.count = 4;
    draw.layout.stride = 32;
    draw.layout.count = 2;
    if (nv2a) {
        // The compact NV2A layout: v0 and v1 (M16-D3).
        draw.program.vertex = VertexMode::Nv2a;
        draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float4, 0};
        draw.layout.attributes[1] = {AttribSlot::Normal, AttribType::Float4, 16};
        xshader::VertexGlslLimits limits;
        limits.constants = 192;
        limits.relative_constants = true;
        limits.arithmetic = xshader::VertexArithmetic::Bounded;
        limits.declared_inputs = 0x0003;
        const std::vector<uint32_t> words = nv2a_words();
        std::string reason;
        auto snapshot = VertexProgramSnapshot::create_microcode(words.data(), words.size(), limits, reason);
        if (!snapshot) { err = "GXM raster offsets: NV2A program refused: " + reason; return false; }
        float constants[192][4] = {};
        for (float& lane : constants[0]) lane = 1.0f;   // c[-96]: white
        // Strict lowering: the draw's bindings are bounded, but the bounded and strict tails place a vertex alike, and
        // the strict program is the one every relative-addressed game program can fall back to.
        draw.vertex_data = VertexDrawData::create(snapshot, constants, 640, 480, 1.0f, reason, false);
        if (!draw.vertex_data) { err = "GXM raster offsets: draw data refused: " + reason; return false; }
    } else {
        draw.program.vertex = path == Path::FixedFunction ? VertexMode::FixedFunction : VertexMode::PreTransformed;
        draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float4, 0};
        draw.layout.attributes[1] = {AttribSlot::Tex0, AttribType::Float4, 16};
        if (path == Path::FixedFunction) {
            // Identity WORLD*VIEW*PROJECTION (the fixed program reads (x, y, z, 1)), no lighting, stage 0 from UV0.
            for (unsigned k = 0; k < 16; ++k) draw.vertex_uniforms.world_view_proj[k] = k % 5 == 0 ? 1.0f : 0.0f;
            draw.viewport = Viewport{kScreenSpaceOffset, kScreenSpaceOffset, 640, 480, 0, 1};
        }
    }
    draw.program.stages[0].color_op = StageOp::SelectArg1;
    draw.program.stages[0].alpha_op = StageOp::SelectArg1;
    const StageArg source = textured ? StageArg::Texture : StageArg::Diffuse;
    draw.program.stages[0].color_arg1 = source;
    draw.program.stages[0].alpha_arg1 = source;
    if (textured) {
        draw.textures[0].texture = kTexture;
        draw.textures[0].sampler.min = draw.textures[0].sampler.mag = Filter::Point;
        draw.textures[0].sampler.mipmaps = false;
        draw.textures[0].sampler.u = draw.textures[0].sampler.v = AddressMode::Clamp;
    }
    frame.draw(draw);
    frame.end_pass();
    frame.present();
    if (!backend.execute(frame, err)) return false;
    std::memset(frame.arena_bytes({0, uint32_t(frame.arena().size())}), 0xA5, frame.arena().size());
    frame.reset();
    return true;
}

// GL's coverage rule for a pixel and a quad (no centre lies on an edge in these cases).
bool covered(const Quad& q, unsigned i, unsigned j) {
    const float cx = float(i) + 0.5f, cy = float(j) + 0.5f;
    return cx >= q.x0 && cx < q.x1 && cy >= q.y0 && cy < q.y1;
}

// Reads pixel (i, j) and compares it with `expected`. A differing pixel is logged and counted in `wrong` (the first one
// kept in `first`), and the family goes on, so one run shows the whole pattern; false only when the read fails.
bool check(SmokeRenderer& backend, unsigned i, unsigned j, const Color& expected, const std::string& what,
           unsigned& wrong, std::string& first, std::string& err) {
    uint8_t actual[4]{};
    if (!backend.read_pixel(i, j, actual, err)) return false;
    if (!backend.compares()) return true;   // collecting: nothing was drawn (smoke_renderer.h)
    if (std::memcmp(actual, expected.data(), 4) == 0) return true;
    const std::string line = "GXM raster offsets: " + what + " pixel " + std::to_string(i) + "," + std::to_string(j) +
        " expected " + std::to_string(expected[0]) + "," + std::to_string(expected[1]) + "," +
        std::to_string(expected[2]) + "," + std::to_string(expected[3]) + " got " + std::to_string(actual[0]) + "," +
        std::to_string(actual[1]) + "," + std::to_string(actual[2]) + "," + std::to_string(actual[3]);
    smoke_log("%s\n", line.c_str());
    if (!wrong++) first = line;
    return true;
}

}  // namespace

bool raster_offset_checks(SmokeRenderer& backend, unsigned& frames, std::string& err) {
    frames = 0;
    // The texture: texel (x, y) = (4x, 4y, 128, 255).
    {
        std::vector<uint8_t> texels(size_t(kSize) * kSize * 4);
        for (unsigned y = 0; y < kSize; ++y)
            for (unsigned x = 0; x < kSize; ++x) {
                const Color c = texel_colour(x, y);
                std::memcpy(&texels[(size_t(y) * kSize + x) * 4], c.data(), 4);
            }
        FrameList resources;
        resources.begin_frame(61000 + frames++);
        resources.create_texture(kTexture, {TextureFormat::RGBA8, kSize, kSize, 1});
        resources.update_texture(kTexture, 0, texels.data(), texels.size());
        resources.present();
        if (!backend.execute(resources, err)) return false;
    }
    unsigned checked = 0, wrong = 0;
    std::string first;
    for (Path draw_path : {Path::Nv2a, Path::PreTransformed, Path::FixedFunction}) {
        const char* path = path_name(draw_path);
        // Coverage: edges a quarter pixel past a centre, then a quarter pixel before one.
        for (const Quad& q : {Quad{100.25f, 50.25f, 200.75f, 60.75f}, Quad{100.75f, 50.75f, 200.25f, 60.25f}}) {
            if (!draw_quad(backend, q, draw_path, false, frames++, err)) return false;
            const std::string what = std::string(path) + " coverage";
            for (unsigned i : {99u, 100u, 101u, 199u, 200u, 201u}) {
                const Color expected = covered(q, i, 55) ? Color{255, 255, 255, 255} : Color{0, 0, 0, 255};
                if (!check(backend, i, 55, expected, what, wrong, first, err)) return false;
                ++checked;
            }
            for (unsigned j : {49u, 50u, 51u, 59u, 60u, 61u}) {
                const Color expected = covered(q, 150, j) ? Color{255, 255, 255, 255} : Color{0, 0, 0, 255};
                if (!check(backend, 150, j, expected, what, wrong, first, err)) return false;
                ++checked;
            }
        }
        // Sampling: the 64x64 texture on a 64x64-pixel quad a quarter pixel right of and below (100, 100), so the
        // centre of pixel (100 + k, 100 + l) has texture coordinate ((k + 0.25) / 64, (l + 0.25) / 64): texel (k, l).
        const Quad q{100.25f, 100.25f, 164.25f, 164.25f};
        if (!draw_quad(backend, q, draw_path, true, frames++, err)) return false;
        const std::string what = std::string(path) + " point sampling";
        for (unsigned k = 0; k < kSize; k += 7)
            for (unsigned l = 0; l < kSize; l += 9) {
                if (!check(backend, 100 + k, 100 + l, texel_colour(k, l), what, wrong, first, err)) return false;
                ++checked;
            }
    }
    FrameList release;
    release.begin_frame(61000 + frames++);
    release.destroy_texture(kTexture);
    release.present();
    if (!backend.execute(release, err)) return false;
    if (wrong) {
        err = std::to_string(wrong) + " of " + std::to_string(checked) + " raster offset pixels differ; first: " + first;
        return false;
    }
    smoke_log("GXM raster offsets PASS: %u pixels of quarter-pixel edges and one-texel-a-pixel point sampling, NV2A, "
              "pre-transformed and fixed-function (viewport at the screen-space offset), at GL's pixel and texel "
              "centres; %u frames\n", checked, frames);
    return true;
}
