// The gpu::Device of the GXM renderer, driven with hand-made calls through the real ring into a recording Sink.
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <numeric>
#include <sstream>
#include <thread>

#include "bank_holds.h"
#include "doctest.h"
#include "run_pass.h"
#include "test_platform.h"

#include "packets.h"

#ifndef JET2_GPU_CONSTANT_GENERATIONS
#error "build against the patched gpu.h (run.sh puts it first on the include path)"
#endif

using namespace device_test;

namespace {

// The pieces of a draw as device.cpp makes them: a colour and depth target, a texture, shaders, constants.
struct Scene {
    explicit Scene(Harness& harness, const char* pixel_source = kPixelSource) : harness(harness) {
        gpu::Device& device = *harness.device;
        colour = device.CreateTexture(target_desc(960, 544, gpu::FORMAT_BGRA8), nullptr);
        depth = device.CreateTexture(target_desc(960, 544, gpu::FORMAT_DEPTH), nullptr);
        texture = make_texture(0x40);
        vertex = device.CreateShader(gpu::STAGE_VERTEX, kVertexSource, 1);
        pixel = device.CreateShader(gpu::STAGE_PIXEL, pixel_source, 0);
        constants_v.resize(336);
        std::iota(constants_v.begin(), constants_v.end(), static_cast<uint8_t>(1));
        constants_p.assign(528, 0);
        for (size_t i = 0; i < 336; i++) constants_p[i] = static_cast<uint8_t>(i * 3 + 1);
        vertices = {0, 0, 0, 1, 1, 0, 0, 1, 0, 1, 0, 1};
        indices = {0, 1, 2};
        std::memset(&draw, 0, sizeof draw);
        draw.colour = colour;
        draw.depth = depth;
        draw.textures[0] = texture;
        draw.samplers[0].minLinear = 1;
        draw.vertexShader = vertex;
        draw.pixelShader = pixel;
        draw.viewport[2] = 960;
        draw.viewport[3] = 544;
        draw.scissor = RECT{0, 0, 960, 544};
        draw.vertexConstants = constants_v.data();
        draw.vertexConstantBytes = 336;
        draw.vertexConstantsGeneration = 1;
        draw.pixelConstants = constants_p.data();
        draw.pixelConstantBytes = 528;
        draw.pixelConstantsGeneration = 1;
        draw.vertices = vertices.data();
        draw.stride = 16;
        draw.vertexCount = 3;
        draw.indices = indices.data();
        draw.indexCount = 3;
    }

    gpu::Texture* make_texture(uint8_t value) {
        gpu::TextureDesc desc;
        desc.width = 4;
        desc.height = 4;
        const std::vector<uint8_t> texels(64, value);
        const gpu::SubData data{texels.data(), 16, 64};
        return harness.device->CreateTexture(desc, &data);
    }

    Harness& harness;
    gpu::Texture *colour, *depth, *texture;
    gpu::Shader *vertex, *pixel;
    std::vector<uint8_t> constants_v, constants_p;
    std::vector<float> vertices;
    std::vector<uint32_t> indices;
    gpu::Draw draw;
};

// A cut-out draw of kept geometry: the texture has a texel of alpha 0, but none where the draw's coordinates are.
struct CutoutScene : Scene {
    explicit CutoutScene(Harness& harness) : Scene(harness) {
        draw.vertexShader = harness.device->CreateShader(gpu::STAGE_VERTEX, kCoordinateSource, 1 | 1u << 9);
        draw.pixelShader = harness.device->CreateShader(gpu::STAGE_PIXEL, kCutoutSource, 0);
        // position, then the coordinate set; the coordinates' box is texels 0.4 to 1.2 of 4
        const std::vector<float> corners = {0, 0, 0, 1, 0.1f, 0.1f, 0, 1, 1, 0, 0, 1, 0.3f, 0.1f, 0, 1,
                                            0, 1, 0, 1, 0.1f, 0.3f, 0, 1};
        geometry = harness.device->CreateGeometry(corners.data(), 32, 3, indices.data(), 3);
        draw.geometry = geometry;
        draw.vertices = nullptr;
        draw.indices = nullptr;
        draw.stride = 32;
        texture = make_holed(3, 3);
        draw.textures[0] = texture;
        gpu::Sampler& sampler = draw.samplers[0];
        sampler.minLinear = sampler.magLinear = 1;
        sampler.anisotropic = 1;
        sampler.maxAnisotropy = 16;
        sampler.address[0] = sampler.address[1] = gpu::ADDRESS_CLAMP;
        const float scale[4] = {1, 1, 0, 0};   // textureScale[0]: no scaling, no blur step
        std::memcpy(constants_p.data() + 336, scale, sizeof scale);
        const float reference = 0;             // alphaReference.x
        std::memcpy(constants_p.data() + 320, &reference, sizeof reference);
    }
    // 4x4, opaque but for the texel (x, y).
    gpu::Texture* make_holed(uint32_t x, uint32_t y) {
        gpu::TextureDesc desc;
        desc.width = 4;
        desc.height = 4;
        std::vector<uint8_t> texels(64, 255);
        texels[(y * 4 + x) * 4 + 3] = 0;
        const gpu::SubData data{texels.data(), 16, 64};
        return harness.device->CreateTexture(desc, &data);
    }
    // 64x64 with three levels, opaque but for the texel (x, y) of the third, which is 16x16.
    gpu::Texture* make_holed_third_level(uint32_t x, uint32_t y) {
        gpu::TextureDesc desc;
        desc.width = 64;
        desc.height = 64;
        desc.levels = 3;
        std::vector<uint8_t> first(64 * 64 * 4, 255), second(32 * 32 * 4, 255), third(16 * 16 * 4, 255);
        third[(y * 16 + x) * 4 + 3] = 0;
        const gpu::SubData data[3] = {{first.data(), 256, 16384}, {second.data(), 128, 4096}, {third.data(), 64, 1024}};
        return harness.device->CreateTexture(desc, data);
    }
    // 256x256, opaque but for its bottom right corner, texels 192 to 255 on both axes, whose alpha is `alpha`.
    gpu::Texture* make_corner(uint8_t alpha) {
        gpu::TextureDesc desc;
        desc.width = 256;
        desc.height = 256;
        std::vector<uint8_t> texels(256 * 256 * 4, 255);
        for (uint32_t y = 192; y < 256; ++y)
            for (uint32_t x = 192; x < 256; ++x) texels[(y * 256 + x) * 4 + 3] = alpha;
        const gpu::SubData data{texels.data(), 256 * 4, 256 * 256 * 4};
        return harness.device->CreateTexture(desc, &data);
    }
    // Draws a list of triangles of kept geometry with these coordinates, u and v a corner. The positions are far apart,
    // so only the coordinates can have cells (region.h).
    void use_triangles(const std::vector<float>& uv) {
        std::vector<float> corners;
        std::vector<uint32_t> list;
        for (uint32_t i = 0; i < uv.size() / 2; ++i) {
            const float at = 100.0f * static_cast<float>(i);
            corners.insert(corners.end(), {at, -at, 7, 1, uv[2 * i], uv[2 * i + 1], 0, 1});
            list.push_back(i);
        }
        const uint32_t count = static_cast<uint32_t>(list.size());
        geometry = harness.device->CreateGeometry(corners.data(), 32, count, list.data(), count);
        draw.geometry = geometry;
        draw.vertexCount = count;
        draw.indexCount = count;
        draw.state.topology = gpu::TOPOLOGY_TRIANGLES;
    }
    gpu::Geometry* geometry = nullptr;
};

// A cut-out of kept geometry whose two triangles lie on both sides of the hole in the middle of its 256x256 texture:
// the box of their coordinates holds it, they do not.
struct SurroundedScene : CutoutScene {
    explicit SurroundedScene(Harness& harness) : CutoutScene(harness) {
        texture = make_holed_middle(256);
        draw.textures[0] = texture;
        // a triangle near (0.15, 0.15) and one near (0.85, 0.85)
        use_triangles({0.1f, 0.1f, 0.2f, 0.1f, 0.1f, 0.2f, 0.8f, 0.8f, 0.9f, 0.8f, 0.8f, 0.9f});
    }
    // `size` x `size`, opaque but for the texel in its middle.
    gpu::Texture* make_holed_middle(uint32_t size) {
        gpu::TextureDesc desc;
        desc.width = size;
        desc.height = size;
        std::vector<uint8_t> texels(static_cast<size_t>(size) * size * 4, 255);
        texels[(static_cast<size_t>(size) / 2 * size + size / 2) * 4 + 3] = 0;
        const gpu::SubData data{texels.data(), size * 4, size * size * 4};
        return harness.device->CreateTexture(desc, &data);
    }
};

std::string file_text(const std::string& path) {
    std::ifstream file(path);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

}  // namespace

TEST_CASE("device: what the host asks once is answered without a record") {
    Harness h;
    REQUIRE(h.device);
    h.drain();
    h.render.clear();
    CHECK(std::string(h.device->Name()) == "gxm");
    CHECK(h.device->ShaderCached(gpu::STAGE_PIXEL, "anything"));
    CHECK_FALSE(h.device->SetHdr(true));
    h.device->Resize(100, 100);
    h.drain();
    CHECK(h.render.ops().empty());
    CHECK(h.render.width == 960);
    CHECK(h.render.height == 544);
}

TEST_CASE("device: a draw with new constants records its handles and copies its data") {
    Harness h;
    Scene s(h);
    h.drain();
    h.render.clear();
    const auto constants_v = s.constants_v;
    const auto constants_p = s.constants_p;
    h.device->Submit(s.draw);
    std::fill(s.constants_v.begin(), s.constants_v.end(), 0);
    std::fill(s.vertices.begin(), s.vertices.end(), 0.0f);
    h.drain();
    REQUIRE(h.render.ops() == std::vector<std::string>{"draw"});
    const Call& d = h.render.calls[0];
    CHECK(d.colour == s.colour);
    CHECK(d.depth == s.depth);
    CHECK(d.textures[0] == s.texture);
    CHECK(d.textures[1] == nullptr);
    CHECK(d.samplers[0].minLinear == 1);
    CHECK(d.vertex_shader == s.vertex);
    CHECK(d.pixel_shader == s.pixel);
    CHECK(d.indices == std::vector<uint32_t>{0, 1, 2});
    CHECK(d.stride == 16);
    float first_y;
    std::memcpy(&first_y, d.vertices.data() + 20, 4);
    CHECK(first_y == 0.0f);
    float second_x;
    std::memcpy(&second_x, d.vertices.data() + 16, 4);
    CHECK(second_x == 1.0f);
    // the vertex program reads 400 bytes of uniform buffer 0: the game's 336, then zeros
    std::vector<uint8_t> expected = constants_v;
    expected.resize(400, 0);
    CHECK(d.vertex_constants == expected);
    CHECK(d.pixel_constants == constants_p);
}

TEST_CASE("device: constants of an unchanged generation are not copied again") {
    Harness h;
    Scene s(h);
    h.device->Submit(s.draw);
    const uint64_t first = h.device->stats().slot_bytes;
    h.device->Submit(s.draw);
    const uint64_t second = h.device->stats().slot_bytes;
    s.draw.vertexConstantsGeneration = 2;
    s.constants_v[0] = 99;
    h.device->Submit(s.draw);
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 3);
    CHECK(draws[1].vertex_constants_at == draws[0].vertex_constants_at);
    CHECK(draws[1].pixel_constants_at == draws[0].pixel_constants_at);
    CHECK(second - first == 48 + 16);  // the vertices and indices alone
    CHECK(draws[2].vertex_constants_at != draws[0].vertex_constants_at);
    CHECK(draws[2].vertex_constants[0] == 99);
    CHECK(draws[2].pixel_constants_at == draws[0].pixel_constants_at);
}

TEST_CASE("device: the stats line splits the slot bytes into vertex constants, pixel constants and streams") {
    Harness h;
    Scene s(h);
    h.device->Submit(s.draw);  // 400 of vertex constants (the program's buffer; 448 of slot), 528 of pixel, 64 of streams
    h.device->Submit(s.draw);  // the constants are reused
    const jet2::gxm::Stats stats = h.device->stats();
    CHECK(stats.vertex_constant_blocks == 1);
    CHECK(stats.vertex_constant_bytes == 400);
    CHECK(stats.pixel_constant_blocks == 1);
    CHECK(stats.pixel_constant_bytes == 528);
    CHECK(stats.stream_blocks == 2);
    CHECK(stats.stream_bytes == 128);
    // no frame was presented, so the line's "per frame" numbers are the totals
    const std::string line = jet2::gxm::stats_line(stats, 1000000000u);
    CHECK(line.find("per frame 2.0 draws, 1.1 KB to slots (vertex constants 0.4 KB in 1.0 blocks, pixel constants "
                    "0.5 KB in 1.0, vertices and indices 0.1 KB in 2.0; vertex rows 25.0 a block, 0.0 draws with the whole "
                    "palette), game thread waited") != std::string::npos);
    h.drain();
}

namespace {

constexpr uint32_t kRows = 212, kC = 20;   // of kRowsSource's buffer; c[0]'s row

// kRowsSource over kept geometry: a triangle whose blend indices are `indices_of`, with c[96].x = 3.
struct RowScene : Scene {
    explicit RowScene(Harness& harness) : Scene(harness) {
        rows_vertex = harness.device->CreateShader(gpu::STAGE_VERTEX, kRowsSource, 1 | 1u << 2);
        draw.vertexShader = rows_vertex;
        for (uint32_t word = 0; word < kRows * 4; word++) palette.push_back(word + 1);
        const float three = 3;
        std::memcpy(&palette[(kC + 96) * 4], &three, 4);
        draw.vertexConstants = palette.data();
        draw.vertexConstantBytes = kRows * 16;
        draw.stride = 32;
        draw.vertices = nullptr;
        draw.indices = nullptr;
        draw.geometry = mesh({0, 1, 2});
    }
    gpu::Geometry* mesh(const std::vector<float>& blend) {
        std::vector<float> corners;
        for (const float index : blend)
            for (const float value : {0.f, 0.f, 0.f, 1.f, index, 0.f, 0.f, 0.f}) corners.push_back(value);
        return harness.device->CreateGeometry(corners.data(), 32, static_cast<UINT>(blend.size()), indices.data(), 3);
    }
    // The rows of a recorded block that hold the draw's constants; the others are asserted untouched.
    std::vector<uint32_t> written(const std::vector<uint8_t>& block) const {
        std::vector<uint32_t> rows;
        REQUIRE(block.size() == kRows * 16);
        for (uint32_t row = 0; row < kRows; row++) {
            if (std::memcmp(block.data() + row * 16, palette.data() + row * 4, 16) == 0) rows.push_back(row);
            else CHECK(std::all_of(block.data() + row * 16, block.data() + row * 16 + 16,
                                   [](uint8_t byte) { return byte == 0xCD; }));
        }
        return rows;
    }
    gpu::Shader* rows_vertex = nullptr;
    std::vector<uint32_t> palette;
};

// The fixed rows and, for each address, row c[100 + address].
std::vector<uint32_t> rows_read(std::initializer_list<uint32_t> addresses) {
    std::vector<uint32_t> rows{0, 2, 3, kC + 96};
    for (const uint32_t address : addresses) rows.push_back(kC + 100 + address);
    return rows;
}

// Those rows and the others of their lines: a block is written by lines of the GPU's cache, four rows each.
std::vector<uint32_t> lines_of(const std::vector<uint32_t>& read) {
    std::vector<uint32_t> rows;
    for (uint32_t row = 0; row < kRows; row++)
        if (std::any_of(read.begin(), read.end(), [row](uint32_t one) { return one / 4 == row / 4; }))
            rows.push_back(row);
    return rows;
}

std::vector<uint32_t> every_row_of_c() {
    std::vector<uint32_t> rows{0, 2, 3};
    for (uint32_t row = kC; row < kRows; row++) rows.push_back(row);
    return rows;
}

struct Environment {
    Environment(const char* name, const char* value) : name(name) { setenv(name, value, 1); }
    ~Environment() { unsetenv(name); }
    const char* name;
};

}  // namespace

TEST_CASE("device: of a palette program's constants only the rows its geometry's addresses reach are written") {
    Harness h;
    RowScene s(h);
    h.device->Submit(s.draw);
    h.drain();
    CHECK(h.device->stats().vertex_constant_bytes == 16 * 16);
    CHECK(h.device->stats().whole_palette_draws == 0);
    const std::string line = jet2::gxm::stats_line(h.device->stats(), 1000000000u);
    CHECK(line.find("; vertex rows 16.0 a block, 0.0 draws with the whole palette), game thread waited") !=
          std::string::npos);
    CHECK(s.written(h.render.named("draw").at(0).vertex_constants) == lines_of(rows_read({0, 3, 6})));
}

TEST_CASE("device: another geometry tops the block up with its rows; a draw that brings its vertices takes all of c[]") {
    Harness h;
    RowScene s(h);
    // Drained after each draw: the test's sink copies a whole block as it plays it, rows nothing wrote yet included,
    // which the next draw's top-up writes.
    h.device->Submit(s.draw);
    h.drain();
    s.draw.geometry = s.mesh({4, 4, 5});
    h.device->Submit(s.draw);
    h.drain();
    CHECK(h.device->stats().vertex_constant_blocks == 1);
    CHECK(h.device->stats().vertex_constant_bytes == 20 * 16);
    s.draw.geometry = nullptr;
    s.draw.vertices = s.vertices.data();
    s.draw.indices = s.indices.data();
    h.device->Submit(s.draw);
    h.drain();
    CHECK(h.device->stats().whole_palette_draws == 1);
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 3);
    CHECK(draws[2].vertex_constants_at == draws[0].vertex_constants_at);
    CHECK(s.written(draws[2].vertex_constants) == lines_of(every_row_of_c()));
}

TEST_CASE("device: a draw sampling a target may begin a scene, so it tops up no block") {
    Harness h;
    RowScene s(h);
    h.device->Submit(s.draw);
    s.draw.geometry = s.mesh({4, 4, 4});
    s.draw.textures[0] = h.device->CreateTexture(target_desc(64, 64, gpu::FORMAT_BGRA8), nullptr);
    h.device->Submit(s.draw);
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 2);
    CHECK(draws[1].vertex_constants_at != draws[0].vertex_constants_at);
    CHECK(s.written(draws[1].vertex_constants) == lines_of(rows_read({12})));
}

TEST_CASE("device: another scale constant gives the same geometry other rows") {
    Harness h;
    RowScene s(h);
    h.device->Submit(s.draw);
    const float six = 6;
    std::memcpy(&s.palette[(kC + 96) * 4], &six, 4);
    s.draw.vertexConstantsGeneration = 2;
    h.device->Submit(s.draw);
    h.drain();
    CHECK(s.written(h.render.named("draw").at(1).vertex_constants) == lines_of(rows_read({0, 6, 12})));
}

TEST_CASE("device: JET2_GXM_ROWS=all writes the whole buffer") {
    const Environment rows("JET2_GXM_ROWS", "all");
    Harness h;
    RowScene s(h);
    h.device->Submit(s.draw);
    h.drain();
    CHECK(s.written(h.render.named("draw").at(0).vertex_constants).size() == kRows);
    CHECK(h.device->stats().whole_palette_draws == 0);
}

TEST_CASE("device: with JET2_GXM_ROWS=check a shot frame's draw has a block of NaN but its rows, and a whole one") {
    const Environment rows("JET2_GXM_ROWS", "check");
    const Environment frames("JET2_SHOT_FRAMES", "1");
    Harness h;
    RowScene s(h);
    h.device->Submit(s.draw);
    h.frame();
    h.device->Submit(s.draw);
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 2);
    CHECK(draws[0].vertex_constants_whole.empty());   // frame 0 is not shot
    CHECK(s.written(draws[0].vertex_constants) == lines_of(rows_read({0, 3, 6})));
    REQUIRE(draws[1].vertex_constants_whole.size() == kRows * 16);
    CHECK(std::memcmp(draws[1].vertex_constants_whole.data(), s.palette.data(), kRows * 16) == 0);
    const std::vector<uint32_t> claimed = rows_read({0, 3, 6});
    for (uint32_t row = 0; row < kRows; row++) {
        CAPTURE(row);
        const bool claims = std::find(claimed.begin(), claimed.end(), row) != claimed.end();
        std::vector<uint32_t> words(4);
        std::memcpy(words.data(), draws[1].vertex_constants.data() + row * 16, 16);
        if (claims) CHECK(std::memcmp(words.data(), s.palette.data() + row * 4, 16) == 0);
        else CHECK(words == std::vector<uint32_t>(4, 0x7FC00000u));
    }
}

TEST_CASE("device: a draw of kept geometry carries the handle; the worker has filled its memory") {
    Harness h;
    Scene s(h);
    const std::vector<float> vertices = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    const std::vector<uint32_t> indices = {2, 1, 0, 0, 1, 2};
    gpu::Geometry* geometry = h.device->CreateGeometry(vertices.data(), 16, 3, indices.data(), 6);
    REQUIRE(geometry);
    s.draw.geometry = geometry;
    s.draw.vertices = nullptr;
    s.draw.indices = nullptr;
    s.draw.indexCount = 6;
    h.device->Submit(s.draw);
    h.drain();
    CHECK(h.render.named("create_geometry").size() == 1);
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 1);
    CHECK(draws[0].geometry == geometry);
    CHECK(draws[0].vertices.empty());
    CHECK(draws[0].indices.empty());
    CHECK(geometry->ready.load());
    CHECK_FALSE(geometry->broken.load());
    REQUIRE(geometry->kept);
    CHECK(geometry->kept->plan.index16);
    CHECK(std::memcmp(geometry->kept->vertices(), vertices.data(), 48) == 0);
    const uint16_t expected[6] = {2, 1, 0, 0, 1, 2};
    CHECK(std::memcmp(geometry->kept->indices(), expected, sizeof expected) == 0);
}

namespace {

// The kept mesh the patched Watch makes for attributes 0 (float3) and 3 (colour): 3 vertices of two float4s.
constexpr unsigned kPackedMask = 1u | 1u << 3;
const std::vector<float> kPackedVertices = {1, 2, 3, 1,  1, 0, 0, 1,
                                            4, 5, 6, 1,  0, 1, 0, 0,
                                            7, 8, 9, 1,  0, 0, 1, 1};
const std::vector<uint32_t> kPackedIndices = {2, 1, 0};

// What is handed over before CreateGeometry: the game's type of each attribute.
void hand_over_types() {
    unsigned char types[16] = {};
    types[0] = 0x32;
    types[3] = 0x40;
    jet2_gxm_vertex_types(types, kPackedMask);
}

// The 16 bytes a vertex that kPackedVertices is stored as.
std::vector<uint8_t> stored_vertices() {
    const float positions[3][3] = {{1, 2, 3}, {4, 5, 6}, {7, 8, 9}};
    const uint8_t colours[3][4] = {{255, 0, 0, 255}, {0, 255, 0, 0}, {0, 0, 255, 255}};
    std::vector<uint8_t> out(48);
    for (int i = 0; i < 3; ++i) {
        std::memcpy(&out[16 * i], positions[i], 12);
        std::memcpy(&out[16 * i + 12], colours[i], 4);
    }
    return out;
}

}  // namespace

TEST_CASE("device: a mesh whose types were handed over is kept in the game's formats") {
    Harness h;
    hand_over_types();
    gpu::Geometry* geometry = h.device->CreateGeometry(kPackedVertices.data(), 32, 3, kPackedIndices.data(), 3);
    REQUIRE(geometry);
    h.drain();
    CHECK_FALSE(geometry->broken.load());
    CHECK(geometry->kept->plan.stride == 16);
    const std::vector<uint8_t> stored = stored_vertices();
    CHECK(std::memcmp(geometry->kept->vertices(), stored.data(), stored.size()) == 0);
    const uint16_t expected[3] = {2, 1, 0};
    CHECK(std::memcmp(geometry->kept->indices(), expected, sizeof expected) == 0);
    // what the arena gave: 54 bytes in units of 64
    CHECK(jet2_gxm_geometry_bytes(102) == 64);
    CHECK(jet2_gxm_geometry_bytes(102) == 102);   // said once a mesh; else what the caller counted

    // the types were that mesh's: the next one, with none handed over, stays float4s
    gpu::Geometry* plain = h.device->CreateGeometry(kPackedVertices.data(), 32, 3, kPackedIndices.data(), 3);
    REQUIRE(plain);
    h.drain();
    CHECK(plain->kept->plan.stride == 32);
    CHECK(std::memcmp(plain->kept->vertices(), kPackedVertices.data(), 96) == 0);
    CHECK(jet2_gxm_geometry_bytes(102) == 128);
}

TEST_CASE("device: types of another layout than the vertices' are not used") {
    Harness h;
    hand_over_types();   // two attributes: 32 bytes a vertex
    const std::vector<uint32_t> indices = {0, 1, 0};
    gpu::Geometry* geometry = h.device->CreateGeometry(kPackedVertices.data(), 48, 2, indices.data(), 3);
    REQUIRE(geometry);
    h.drain();
    CHECK(geometry->kept->plan.stride == 48);
}

TEST_CASE("device: JET2_GXM_PACK=0 keeps float4 vertices, the bytes as they came") {
    const Environment pack("JET2_GXM_PACK", "0");
    Harness h;
    CHECK(std::count_if(log_lines().begin(), log_lines().end(), [](const std::string& line) {
              return line.find("JET2_GXM_PACK=0") != std::string::npos;
          }) == 1);
    hand_over_types();
    gpu::Geometry* geometry = h.device->CreateGeometry(kPackedVertices.data(), 32, 3, kPackedIndices.data(), 3);
    REQUIRE(geometry);
    h.drain();
    CHECK(geometry->kept->plan.stride == 32);
    CHECK(std::memcmp(geometry->kept->vertices(), kPackedVertices.data(), 96) == 0);
    CHECK(jet2_gxm_geometry_bytes(102) == 128);
}

TEST_CASE("device: the kept meshes' bytes are logged, packed, as float4s, and by the memory they lie in") {
    Harness h;
    const auto line = [&]() -> std::string {
        log_lines().clear();
        h.device->log_stats();
        for (const std::string& text : log_lines())
            if (text.rfind("gxm: kept meshes", 0) == 0) return text;
        return "";
    };
    CHECK(line().empty());
    hand_over_types();
    gpu::Geometry* small = h.device->CreateGeometry(kPackedVertices.data(), 32, 3, kPackedIndices.data(), 3);
    REQUIRE(small);
    CHECK(line() == "gxm: kept meshes 1, 64 bytes (128 as float4s), 64 in CDRAM, 0 in main memory");
    // two meshes of 6 MB: the second does not fit beside the first in the 8 MiB of CDRAM
    const std::vector<float> many(400000 * 4, 0.5f);
    gpu::Geometry* first = h.device->CreateGeometry(many.data(), 16, 400000, kPackedIndices.data(), 3);
    gpu::Geometry* second = h.device->CreateGeometry(many.data(), 16, 400000, kPackedIndices.data(), 3);
    REQUIRE(first);
    REQUIRE(second);
    CHECK(line() ==
          "gxm: kept meshes 3, 12800192 bytes (12800256 as float4s), 6400128 in CDRAM, 6400064 in main memory");
    h.device->Release(second);
    h.device->Release(small);
    CHECK(line() == "gxm: kept meshes 1, 6400064 bytes (6400064 as float4s), 6400064 in CDRAM, 0 in main memory");
    h.device->Release(first);
    CHECK(line().empty());
}

TEST_CASE("device: an index that names no vertex marks the geometry as not to be drawn") {
    Harness h;
    const std::vector<float> vertices(12, 1.0f);
    const std::vector<uint32_t> indices = {0, 1, 3};
    gpu::Geometry* geometry = h.device->CreateGeometry(vertices.data(), 16, 3, indices.data(), 3);
    REQUIRE(geometry);
    h.drain();
    CHECK(geometry->ready.load());
    CHECK(geometry->broken.load());
}

TEST_CASE("device: a texture is filled by the worker before the draws that sample it") {
    Harness h;
    Scene s(h);
    h.device->Submit(s.draw);
    gpu::Texture* replaced = s.make_texture(0x77);
    h.device->Release(s.texture);
    s.draw.textures[0] = replaced;
    h.device->Submit(s.draw);
    h.drain();
    const auto ops = h.render.ops();
    // after the scene's own creations: draw, create, release, draw
    REQUIRE(ops.size() >= 4);
    CHECK(std::vector<std::string>(ops.end() - 4, ops.end()) ==
          std::vector<std::string>{"draw", "create_texture", "release_texture", "draw"});
    CHECK(replaced->stored->converted.load());
    CHECK(replaced->stored->data()[0] == 0x77);
    const auto creations = h.render.named("create_texture");
    CHECK(creations.back().data == std::vector<uint8_t>(64, 0x77));
}

TEST_CASE("device: a released texture's memory is kept until the GPU has finished the frame") {
    Harness h;
    Scene s(h);
    h.render.complete_on_present = false;
    h.device->Submit(s.draw);
    uint8_t* const memory = s.texture->stored->data();
    h.device->Release(s.texture);
    h.frame();
    h.drain();
    // the frame is not done: the same memory must not be handed out again
    gpu::Texture* second = s.make_texture(1);
    REQUIRE(second);
    CHECK(second->stored->data() != memory);
    h.render.progress->complete(0);
    h.frame();  // frees what frame 0 released
    gpu::Texture* third = s.make_texture(2);
    REQUIRE(third);
    CHECK(third->stored->data() == memory);
}

TEST_CASE("device: a target can have 1, 2 or 4 samples a pixel, and a depth buffer has room for what it asks") {
    Harness h;
    CHECK(h.device->Samples(0) == 1);
    CHECK(h.device->Samples(1) == 1);
    CHECK(h.device->Samples(2) == 2);
    CHECK(h.device->Samples(3) == 2);
    CHECK(h.device->Samples(8) == 4);
    for (const UINT samples : {1u, 2u, 4u}) {
        gpu::TextureDesc desc = target_desc(960, 544, gpu::FORMAT_DEPTH);
        desc.samples = samples;
        gpu::Texture* depth = h.device->CreateTexture(desc, nullptr);
        REQUIRE(depth);
        CHECK(depth->target->samples == samples);
        CHECK(depth->target->depth_msaa.rows == (samples > 1 ? 1088u : 0u));
        h.device->Release(depth);
    }
}

TEST_CASE("device: releasing null or releasing geometry is recorded in order") {
    Harness h;
    const std::vector<float> vertices(12, 1.0f);
    const std::vector<uint32_t> indices = {0, 1, 2};
    gpu::Geometry* geometry = h.device->CreateGeometry(vertices.data(), 16, 3, indices.data(), 3);
    h.drain();
    h.render.clear();
    h.device->Release(static_cast<gpu::Texture*>(nullptr));
    h.device->Release(static_cast<gpu::Geometry*>(nullptr));
    h.device->Release(geometry);
    h.drain();
    REQUIRE(h.render.ops() == std::vector<std::string>{"release_geometry"});
    CHECK(h.render.calls[0].geometry == geometry);
}

TEST_CASE("device: clears, target switches and copies are recorded in order") {
    Harness h;
    Scene s(h);
    gpu::Texture* other = h.device->CreateTexture(target_desc(128, 128, gpu::FORMAT_BGRA8), nullptr);
    REQUIRE(other);
    h.drain();
    h.render.clear();
    const float black[4] = {};
    h.device->ClearColour(s.colour, black, nullptr, 0);
    h.device->ClearDepth(s.depth, true, true, 0.0f, 0);
    h.device->Submit(s.draw);
    s.draw.colour = other;
    s.draw.depth = nullptr;
    h.device->Submit(s.draw);
    h.device->Copy(s.colour, other);
    h.device->SetVSync(true);
    h.drain();
    CHECK(h.render.ops() == std::vector<std::string>{"clear_colour", "clear_depth", "draw", "draw", "copy", "set_vsync"});
    CHECK(h.render.calls[3].colour == other);
    CHECK(h.render.calls[3].depth == nullptr);
    CHECK(h.render.calls[4].texture == s.colour);
    CHECK(h.render.calls[4].source == other);
}

TEST_CASE("device: read drains the ring and returns the render thread's pixels") {
    Harness h;
    Scene s(h);
    h.render.clear();
    h.device->Submit(s.draw);
    std::vector<uint8_t> pixels;
    UINT width = 0, height = 0;
    CHECK(h.device->Read(s.colour, pixels, width, height));
    CHECK(h.render.ops().back() == "read");
    CHECK(h.render.named("draw").size() == 1);
    CHECK(width == 2);
    CHECK(height == 1);
    CHECK(pixels == std::vector<uint8_t>{1, 2, 3, 4, 5, 6, 7, 8});
    CHECK_FALSE(h.device->Read(nullptr, pixels, width, height));
}

TEST_CASE("device: present lets the game run one frame ahead of the render thread, no more") {
    Harness h;
    h.render.hold_present = true;
    h.frame();  // frame 0: the render thread is stuck inside its present
    std::atomic<int> presented{1};
    std::thread game([&] {
        h.frame();  // frame 1 may be recorded while frame 0 is played
        presented = 2;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(presented == 1);
    h.render.hold_present = false;
    game.join();
    CHECK(presented == 2);
    h.drain();
    const auto ends = h.render.named("end_frame");
    REQUIRE(ends.size() == 2);
    CHECK(ends[0].frame == 0);
    CHECK(ends[1].frame == 1);
    CHECK(h.device->stats().frames == 2);
    CHECK(h.device->stats().render_waits >= 1);
}

TEST_CASE("device: a source the bank lacks gets the fallback and one line of the miss file") {
    Harness h;
    const char* unknown = "float4 main() : SV_Target { return 2; }";
    gpu::Shader* first = h.device->CreateShader(gpu::STAGE_PIXEL, unknown, 0);
    gpu::Shader* second = h.device->CreateShader(gpu::STAGE_PIXEL, unknown, 0);
    REQUIRE(first);
    REQUIRE(second);
    CHECK(first->ref.fallback);
    CHECK(first->samplers == 1);  // the fallback samples unit 0
    CHECK(h.device->stats().bank_misses == 2);
    const std::string misses = file_text(h.miss_path);
    CHECK(misses.find("miss ") == 0);
    CHECK(misses.find("miss ", 1) == std::string::npos);
    CHECK(misses.find(unknown) != std::string::npos);
    CHECK_FALSE(h.device->CreateShader(gpu::STAGE_PIXEL, kPixelSource, 0)->ref.fallback);
    CHECK(h.device->stats().bank_hits == 1);
}

TEST_CASE("device: whether the bank has a source's program, for a shortcut that must not draw with a fallback") {
    Harness h;
    const char* unknown = "float4 main() : SV_Target { return 3; }";
    CHECK(jet2::gxm::bank_holds(*h.device, gpu::STAGE_PIXEL, kPixelSource));
    CHECK_FALSE(jet2::gxm::bank_holds(*h.device, gpu::STAGE_PIXEL, unknown));
    CHECK(file_text(h.miss_path).find(unknown) != std::string::npos);
}

TEST_CASE("device: a shader takes its buffer size and sampled units from both variants in the bank") {
    Harness h;
    gpu::Shader* pixel = h.device->CreateShader(gpu::STAGE_PIXEL, kPixelSource, 0);
    CHECK(pixel->buffer_bytes == 528);
    CHECK(pixel->samplers == 1);
    CHECK(pixel->ref.noblur >= 0);
    gpu::Shader* cube = h.device->CreateShader(gpu::STAGE_PIXEL, kCubeSource, 0);
    CHECK(cube->samplers == 2);
    CHECK(cube->cubes == 2);
}

TEST_CASE("device: with a reference bank a shader also gets the reference programs that differ") {
    const std::string reference = write_reference_bank(JET2_TEST_FOLDER "/reference.jet2gxm");
    Harness h(1u << 20, JET2_TEST_FOLDER, reference);
    gpu::Shader* pixel = h.device->CreateShader(gpu::STAGE_PIXEL, kPixelSource, 0);
    CHECK(pixel->reference.full > pixel->ref.full);   // numbered after the main bank's entries
    CHECK(pixel->reference.noblur == pixel->ref.noblur);
    gpu::Shader* plain = h.device->CreateShader(gpu::STAGE_PIXEL, kPlainSource, 0);
    CHECK(plain->reference.full == plain->ref.full);
}

TEST_CASE("device: a unit the program samples gets a white texture of its kind when the game has none") {
    Harness h;
    Scene s(h);
    s.draw.textures[0] = nullptr;
    h.device->Submit(s.draw);
    Scene cube_scene(h, kCubeSource);
    cube_scene.draw.textures[1] = cube_scene.texture;  // a flat texture where the program wants a cube
    h.device->Submit(cube_scene.draw);
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 2);
    gpu::Texture* const white = draws[0].textures[0];
    REQUIRE(white);
    CHECK(white->desc.kind == gpu::KIND_2D);
    CHECK(white->stored->data()[0] == 0xFF);
    CHECK(draws[0].samplers[0].minLinear == 1);
    CHECK(draws[0].textures[1] == nullptr);
    gpu::Texture* const white_cube = draws[1].textures[1];
    REQUIRE(white_cube);
    CHECK(white_cube->desc.kind == gpu::KIND_CUBE);
    CHECK(draws[1].textures[0] == cube_scene.texture);  // unit 0 is not sampled: left as it was
}

TEST_CASE("device: the blur taps are skipped when every sampled stage has no blur step") {
    Harness h;
    Scene s(h);
    h.device->Submit(s.draw);  // textureScale[0].z is zero
    const float step = 0.25f;
    std::memcpy(&s.constants_p[336 + 8], &step, 4);
    s.draw.pixelConstantsGeneration = 2;
    h.device->Submit(s.draw);
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 2);
    CHECK(draws[0].without_blur);
    CHECK_FALSE(draws[1].without_blur);
}

TEST_CASE("device: a draw without blur reads without the scale only when every sampled stage's scale is one") {
    Harness h;
    Scene s(h);
    h.device->Submit(s.draw);  // textureScale is all zero
    const float one[2] = {1.0f, 1.0f};
    std::memcpy(&s.constants_p[336], one, sizeof one);
    s.draw.pixelConstantsGeneration = 2;
    h.device->Submit(s.draw);
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 2);
    CHECK_FALSE(draws[0].without_scale);
    CHECK(draws[1].without_scale);
}

TEST_CASE("device: a full slot continues in the next without losing a draw") {
    Harness h(8192);
    Scene s(h);
    for (uint32_t i = 0; i < 30; i++) {
        s.draw.vertexConstantsGeneration = 10 + i;
        s.constants_v[0] = static_cast<uint8_t>(i);
        h.device->Submit(s.draw);
    }
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 30);
    for (uint32_t i = 0; i < 30; i++) CHECK(draws[i].vertex_constants[0] == i);
    CHECK(h.device->stats().slot_overflows >= 1);
    CHECK(h.device->stats().dropped_draws == 0);
}

TEST_CASE("device: what the Vita cannot hold is refused at once, and nothing is recorded") {
    Harness h;
    h.drain();
    h.render.clear();
    CHECK(h.device->CreateTexture(target_desc(64, 64, gpu::FORMAT_FLOAT16), nullptr) == nullptr);
    gpu::TextureDesc huge;
    huge.width = 8192;
    huge.height = 8;
    CHECK(h.device->CreateTexture(huge, nullptr) == nullptr);
    CHECK(h.device->CreateGeometry(nullptr, 16, 0, nullptr, 0) == nullptr);
    h.drain();
    CHECK(h.render.ops().empty());
    CHECK(h.device->stats().failed_creations == 3);
}

TEST_CASE("device: a creation that finds the memory full waits for releases to come free") {
    Harness h;
    std::vector<gpu::Texture*> targets;
    // 4096x1024 BGRA8 is 16 MiB: one fits the target arena's 24 MiB block, and each of its two overflow segments takes
    // one more (memory.h target_arena_spec)
    for (int i = 0; i < 3; i++) {
        targets.push_back(h.device->CreateTexture(target_desc(4096, 1024, gpu::FORMAT_BGRA8), nullptr));
        REQUIRE(targets.back());
    }
    CHECK(h.device->CreateTexture(target_desc(4096, 1024, gpu::FORMAT_BGRA8), nullptr) == nullptr);
    h.device->Release(targets[0]);
    h.frame();
    CHECK(h.device->CreateTexture(target_desc(4096, 1024, gpu::FORMAT_BGRA8), nullptr) != nullptr);
}

// What the creations cost by part: a line each second that made a texture from data, and none in a second without.
TEST_CASE("device: texture creations are timed by part, and a second without any says nothing") {
    Harness h;
    jet2_gxm_log_stats();   // the device's own stand-in textures
    log_lines().clear();
    const std::vector<uint8_t> texels(64 * 64 * 4, 100);
    gpu::TextureDesc desc;
    desc.width = desc.height = 64;
    const gpu::SubData data{texels.data(), 64 * 4, 64 * 64 * 4};
    gpu::Texture* const texture = h.device->CreateTexture(desc, &data);
    REQUIRE(texture != nullptr);
    h.frame();
    jet2_gxm_log_stats();
    std::vector<std::string> created;
    for (const std::string& line : log_lines())
        if (line.find("gxm: textures created ") == 0) created.push_back(line);
    REQUIRE(created.size() == 1);
    CHECK(created[0].find("created 1 in ") != std::string::npos);
    CHECK(created[0].find(" ms: unswizzle and convert ") != std::string::npos);
    CHECK(created[0].find(", alpha scan and grid ") != std::string::npos);
    CHECK(created[0].find(", staging copy ") != std::string::npos);
    CHECK(created[0].find(", rest ") != std::string::npos);
    log_lines().clear();
    h.frame();
    jet2_gxm_log_stats();
    REQUIRE_FALSE(log_lines().empty());   // the counters' line still comes
    for (const std::string& line : log_lines()) CHECK(line.find("textures created") == std::string::npos);
    h.device->Release(texture);
}

TEST_CASE("device: the counters are logged in one line") {
    Harness h;
    Scene s(h);
    h.device->Submit(s.draw);
    h.frame(s.colour);
    jet2_gxm_log_stats();
    REQUIRE_FALSE(log_lines().empty());
    const std::string& line = log_lines().back();
    CHECK(line.find("gxm: ") == 0);
    CHECK(line.find("1 frames") != std::string::npos);
    CHECK(line.find("1.0 draws") != std::string::npos);
}

TEST_CASE("device: many frames of draws with the render thread running") {
    Harness h(64 * 1024);
    Scene s(h);
    for (uint32_t frame = 0; frame < 200; frame++) {
        for (uint32_t i = 0; i < 60; i++) {
            s.draw.vertexConstantsGeneration = frame * 100 + i / 3 + 1;
            s.constants_v[0] = static_cast<uint8_t>(i / 3);
            h.device->Submit(s.draw);
        }
        if (frame % 7 == 0) {
            gpu::Texture* next = s.make_texture(static_cast<uint8_t>(frame));
            h.device->Release(s.texture);
            s.texture = next;
            s.draw.textures[0] = next;
        }
        h.frame(s.colour);
    }
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 200 * 60);
    uint32_t wrong = 0;
    for (size_t n = 0; n < draws.size(); n++)
        if (draws[n].vertex_constants[0] != (n % 60) / 3) wrong++;
    CHECK(wrong == 0);
    CHECK(h.device->stats().dropped_draws == 0);
}

TEST_CASE("device: an anisotropic cut-out whose coordinates miss the holes loses its alpha test") {
    Harness h;
    CutoutScene s(h);
    h.device->Submit(s.draw);
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 1);
    CHECK(draws[0].alpha == static_cast<uint8_t>(jet2::gxm::AlphaDecision::kRemovedRegion));
}

TEST_CASE("device: a remembered region answer does not outlive the texture it was computed for") {
    Harness h;
    CutoutScene s(h);
    h.device->Submit(s.draw);
    s.draw.textures[0] = s.make_holed(0, 0);   // a hole inside the coordinates' box
    h.device->Submit(s.draw);
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 2);
    CHECK(draws[0].alpha == static_cast<uint8_t>(jet2::gxm::AlphaDecision::kRemovedRegion));
    CHECK(draws[1].alpha == static_cast<uint8_t>(jet2::gxm::AlphaDecision::kKeptRegion));
}

TEST_CASE("device: a cut-out of a texture with further levels is judged by the texels of every level") {
    Harness h;
    CutoutScene s(h);
    // the coordinates are 0.1 to 0.3: cells 1 to 5 of 16 with the margin. Texel 12 of the 16 of the third level is read
    // from cells 10 to 14 only, texel 3 from cells 1 to 5
    s.draw.textures[0] = s.make_holed_third_level(12, 12);
    h.device->Submit(s.draw);
    s.draw.textures[0] = s.make_holed_third_level(3, 3);
    h.device->Submit(s.draw);
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 2);
    CHECK(draws[0].alpha == static_cast<uint8_t>(jet2::gxm::AlphaDecision::kRemovedRegion));
    CHECK(draws[1].alpha == static_cast<uint8_t>(jet2::gxm::AlphaDecision::kKeptRegion));
}

TEST_CASE("device: a cut-out whose triangles surround a hole of their box loses its alpha test") {
    Harness h;
    SurroundedScene s(h);
    h.device->Submit(s.draw);
    s.draw.state.topology = gpu::TOPOLOGY_TRIANGLE_STRIP;   // as a strip its triangles cross the hole
    h.device->Submit(s.draw);
    s.draw.state.topology = gpu::TOPOLOGY_LINES;            // lines and points have only the box
    h.device->Submit(s.draw);
    s.draw.state.topology = gpu::TOPOLOGY_TRIANGLES;
    s.draw.state.wireframe = 1;                             // and so has wireframe
    h.device->Submit(s.draw);
    s.draw.state.wireframe = 0;
    h.device->Submit(s.draw);
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 5);
    const auto decision = [&](size_t n) { return static_cast<jet2::gxm::AlphaDecision>(draws[n].alpha); };
    CHECK(decision(0) == jet2::gxm::AlphaDecision::kRemovedTriangles);
    CHECK(decision(1) == jet2::gxm::AlphaDecision::kKeptRegion);
    CHECK(decision(2) == jet2::gxm::AlphaDecision::kKeptRegion);
    CHECK(decision(3) == jet2::gxm::AlphaDecision::kKeptRegion);
    CHECK(decision(4) == jet2::gxm::AlphaDecision::kRemovedTriangles);
}

TEST_CASE("device: a cut-out is proven by its triangles only for textures and coordinates the cells hold for") {
    Harness h;
    SurroundedScene s(h);
    s.draw.textures[0] = s.make_holed_middle(128);   // under the cells' size
    h.device->Submit(s.draw);
    s.draw.textures[0] = s.make_holed_middle(512);
    h.device->Submit(s.draw);
    const float scaled[4] = {1.5f, 1.5f, 0, 0};
    std::memcpy(s.constants_p.data() + 336, scaled, sizeof scaled);
    s.draw.pixelConstantsGeneration = 2;
    h.device->Submit(s.draw);
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 3);
    CHECK(draws[0].alpha == static_cast<uint8_t>(jet2::gxm::AlphaDecision::kKeptRegion));
    CHECK(draws[1].alpha == static_cast<uint8_t>(jet2::gxm::AlphaDecision::kRemovedTriangles));
    CHECK(draws[2].alpha == static_cast<uint8_t>(jet2::gxm::AlphaDecision::kKeptRegion));
}

TEST_CASE("device: a blended draw that reads only alpha 1 of its texture is drawn without blending") {
    for (const uint8_t corner : {uint8_t{128}, uint8_t{0}}) {
        CAPTURE(int{corner});
        Harness h;
        CutoutScene s(h);
        s.draw.textures[0] = s.make_corner(corner);
        s.draw.state.blendEnable = 1;
        s.draw.state.blendOp = gpu::OP_ADD;
        s.draw.state.srcColour = s.draw.state.srcAlpha = gpu::BLEND_SRC_ALPHA;
        s.draw.state.dstColour = s.draw.state.dstAlpha = gpu::BLEND_INV_SRC_ALPHA;
        // depth is written, so a test of corner 0 is removed only by a proof, not by the blend
        s.draw.state.depthEnable = s.draw.state.depthWrite = 1;
        // at the top left: the box of the coordinates proves it
        s.use_triangles({0.1f, 0.1f, 0.2f, 0.1f, 0.1f, 0.2f, 0.3f, 0.3f, 0.4f, 0.3f, 0.3f, 0.4f});
        h.device->Submit(s.draw);
        // one triangle in the corner
        s.use_triangles({0.1f, 0.1f, 0.2f, 0.1f, 0.1f, 0.2f, 0.8f, 0.8f, 0.9f, 0.8f, 0.8f, 0.9f});
        h.device->Submit(s.draw);
        // around it: the box holds the corner, no triangle reads it
        s.use_triangles({0.8f, 0.1f, 0.9f, 0.1f, 0.8f, 0.2f, 0.1f, 0.8f, 0.2f, 0.8f, 0.1f, 0.9f});
        h.device->Submit(s.draw);
        s.draw.state.topology = gpu::TOPOLOGY_TRIANGLE_STRIP;   // as a strip the same crosses it
        h.device->Submit(s.draw);
        h.drain();
        const auto draws = h.render.named("draw");
        REQUIRE(draws.size() == 4);
        CHECK(draws[0].blend_off);
        CHECK(draws[0].blend_off_by_region);
        CHECK_FALSE(draws[1].blend_off);
        CHECK_FALSE(draws[1].blend_off_by_region);
        CHECK(draws[2].blend_off);
        CHECK(draws[2].blend_off_by_region);
        CHECK_FALSE(draws[3].blend_off);
    }
}

TEST_CASE("device: blending is turned off without the region proof where the whole texture allows it") {
    Harness h;
    CutoutScene s(h);
    s.draw.textures[0] = s.make_corner(255);
    s.draw.state.blendEnable = 1;
    s.draw.state.blendOp = gpu::OP_ADD;
    s.draw.state.srcColour = s.draw.state.srcAlpha = gpu::BLEND_SRC_ALPHA;
    s.draw.state.dstColour = s.draw.state.dstAlpha = gpu::BLEND_INV_SRC_ALPHA;
    h.device->Submit(s.draw);
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 1);
    CHECK(draws[0].blend_off);
    CHECK_FALSE(draws[0].blend_off_by_region);
}

TEST_CASE("device: the boot log says where the geometry pool is") {
    Harness h;
    const auto& lines = log_lines();
    CHECK(std::find(lines.begin(), lines.end(), "gxm memory: gxm-geometry cdram 8388608") != lines.end());
}

// ---- draws whose every fragment fails the alpha test (alpha.h every_fragment_fails) ----------------------------------

namespace {

using jet2::gxm::AlphaDecision;

// A stencil shadow volume of kept geometry as the game draws one: a position and a colour a vertex, no texture, blend
// ZERO/ONE, depth tested and not written, the stencil written, alpha test a > 0.
struct VolumeScene : Scene {
    explicit VolumeScene(Harness& harness, const char* pixel_source = kShadowSource,
                         const std::vector<float>& alphas = {0, 0, 0})
        : Scene(harness) {
        draw.vertexShader = harness.device->CreateShader(gpu::STAGE_VERTEX, kColourSource, 1 | 1u << 3);
        draw.pixelShader = harness.device->CreateShader(gpu::STAGE_PIXEL, pixel_source, 0);
        draw.textures[0] = nullptr;
        draw.state.blendEnable = 1;
        draw.state.blendOp = gpu::OP_ADD;
        draw.state.srcColour = draw.state.srcAlpha = gpu::BLEND_ZERO;
        draw.state.dstColour = draw.state.dstAlpha = gpu::BLEND_ONE;
        draw.state.depthEnable = 1;
        draw.state.stencilEnable = 1;
        draw.state.stencilWrite = 0xFF;
        draw.vertexConstantsGeneration = draw.pixelConstantsGeneration = 2;   // constants of its own
        set_pixel_constant(320, 0);   // alphaReference.x
        use_alphas(alphas);
    }
    void set_pixel_constant(size_t offset, float value) {
        std::memcpy(constants_p.data() + offset, &value, sizeof value);
        ++draw.pixelConstantsGeneration;
    }
    // Kept geometry, one vertex an alpha: a position, a colour of that alpha and `more` float4s of w 1.
    void use_alphas(const std::vector<float>& alphas, uint32_t more = 0) {
        std::vector<float> corners;
        std::vector<uint32_t> list;
        for (uint32_t i = 0; i < alphas.size(); ++i) {
            corners.insert(corners.end(), {static_cast<float>(i), 0, 0, 1, 0, 0, 0, alphas[i]});
            for (uint32_t m = 0; m < more; ++m) corners.insert(corners.end(), {0, 0, 0, 1});
            list.push_back(i);
        }
        const uint32_t count = static_cast<uint32_t>(list.size()), stride = 16 * (2 + more);
        draw.geometry = harness.device->CreateGeometry(corners.data(), stride, count, list.data(), count);
        draw.vertices = nullptr;
        draw.indices = nullptr;
        draw.stride = stride;
        draw.vertexCount = count;
        draw.indexCount = count;
    }
};

// The decision the sink is given with `draw`; -1 when it is given no draw.
int decision_of(Harness& h, const gpu::Draw& draw) {
    h.drain();
    h.render.clear();
    h.device->Submit(draw);
    h.drain();
    const auto draws = h.render.named("draw");
    return draws.empty() ? -1 : draws[0].alpha;
}
constexpr int kLeftOut = -1;
int decided(AlphaDecision d) { return static_cast<int>(d); }

struct DiscardSwitch {
    explicit DiscardSwitch(const char* value) { setenv("JET2_GXM_DISCARD", value, 1); }
    ~DiscardSwitch() { unsetenv("JET2_GXM_DISCARD"); }
};

}  // namespace

TEST_CASE("device: a shadow volume of vertex alpha 0 is not submitted, and the draws around it are as without it") {
    Harness h;
    Scene plain(h);
    VolumeScene volume(h);
    h.drain();
    h.render.clear();
    h.device->Submit(plain.draw);
    h.device->Submit(volume.draw);
    h.device->Submit(plain.draw);
    h.frame();
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 2);
    // the third draw reads the first's constants again (the volume between them brought its own)
    CHECK(draws[1].vertex_constants == draws[0].vertex_constants);
    CHECK(draws[1].pixel_constants == draws[0].pixel_constants);
    CHECK(h.device->stats().draws == 2);
    CHECK(h.render.left_out_draws == 1);
    CHECK(h.render.left_out_indices == 3);
    h.frame();   // the count is a frame's
    h.drain();
    CHECK(h.render.left_out_draws == 1);
}

TEST_CASE("device: a volume that may draw something is drawn") {
    Harness h;
    VolumeScene s(h);
    CHECK(decision_of(h, s.draw) == kLeftOut);
    s.use_alphas({1, 1, 1});   // the alpha cannot be 0: the program without the test, and the sink turns it off
    CHECK(decision_of(h, s.draw) == decided(AlphaDecision::kRemovedOpaque));
    CHECK_FALSE(h.render.named("draw")[0].blend_off);
    s.use_alphas({0, 0, 1.0f / 255});   // one vertex of 1/255
    CHECK(decision_of(h, s.draw) == decided(AlphaDecision::kKeptVertex));
    s.use_alphas({0, std::numeric_limits<float>::quiet_NaN(), 0});
    CHECK(decision_of(h, s.draw) == decided(AlphaDecision::kKeptVertex));
    s.use_alphas({0, std::numeric_limits<float>::infinity(), 0});
    CHECK(decision_of(h, s.draw) == decided(AlphaDecision::kKeptVertex));
    s.use_alphas({-0.0f, 0, -0.0f});
    CHECK(decision_of(h, s.draw) == kLeftOut);
    s.use_alphas({0});   // one vertex
    CHECK(decision_of(h, s.draw) == kLeftOut);
    // the game's constants end before the reference: nothing says it is 0
    s.draw.pixelConstantBytes = 320;
    ++s.draw.pixelConstantsGeneration;
    CHECK(decision_of(h, s.draw) != kLeftOut);
    s.draw.pixelConstantBytes = 528;
    // vertices of the draw's own are not examined
    s.draw.geometry = nullptr;
    s.vertices = {0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0};
    s.draw.vertices = s.vertices.data();
    s.draw.indices = s.indices.data();
    s.draw.stride = 32;
    s.draw.vertexCount = s.draw.indexCount = 3;
    CHECK(decision_of(h, s.draw) == decided(AlphaDecision::kKeptUnkept));
}

TEST_CASE("device: the geometry's largest w is found over each float4") {
    Harness h;
    VolumeScene s(h);
    s.draw.vertexShader = h.device->CreateShader(gpu::STAGE_VERTEX, kColourSource, 1 | 1u << 3 | 1u << 9);
    s.use_alphas({0, 0, 0}, 1);   // the colour is not the last float4, whose w is 1
    CHECK(decision_of(h, s.draw) == kLeftOut);
    s.use_alphas({0, 0, 0.5f}, 1);
    CHECK(decision_of(h, s.draw) == decided(AlphaDecision::kKeptVertex));
}

TEST_CASE("device: a bank miss is drawn, since its fallback is not the game's program") {
    Harness h;
    VolumeScene s(h);
    const std::string missing = std::string(kColourSource) + "\n";
    s.draw.vertexShader = h.device->CreateShader(gpu::STAGE_VERTEX, missing.c_str(), 1 | 1u << 3);
    CHECK(decision_of(h, s.draw) != kLeftOut);
}

TEST_CASE("device: the vertex colour's alpha from the constants and the texture factor's prove a volume away too") {
    Harness h;
    VolumeScene s(h);
    // the material's diffuse alpha, at byte 844 of the vertex constants
    s.draw.vertexShader = h.device->CreateShader(gpu::STAGE_VERTEX, kMaterialSource, 1);
    s.constants_v.assign(848, 0);
    s.draw.vertexConstants = s.constants_v.data();
    s.draw.vertexConstantBytes = 848;
    CHECK(decision_of(h, s.draw) == kLeftOut);
    const float one = 1;
    std::memcpy(s.constants_v.data() + 844, &one, sizeof one);
    ++s.draw.vertexConstantsGeneration;
    CHECK(decision_of(h, s.draw) == decided(AlphaDecision::kRemovedOpaque));
    // textureFactor.a, at byte 316 of the pixel constants, is what the alpha is of another program
    s.draw.pixelShader = h.device->CreateShader(gpu::STAGE_PIXEL, kFactorSource, 0);
    s.set_pixel_constant(316, 0);
    CHECK(decision_of(h, s.draw) == kLeftOut);
    s.set_pixel_constant(316, 1.0f / 255);
    CHECK(decision_of(h, s.draw) != kLeftOut);
}

TEST_CASE("device: a textured draw is left out only for a texture whose alpha is known to be finite") {
    Harness h;
    VolumeScene s(h, kTexturedShadowSource);
    s.draw.textures[0] = s.texture;
    CHECK(decision_of(h, s.draw) == kLeftOut);
    Scene other(h);
    s.draw.textures[0] = other.colour;   // a target: its content is not known
    CHECK(decision_of(h, s.draw) != kLeftOut);
    s.draw.textures[0] = nullptr;        // the white stand-in
    CHECK(decision_of(h, s.draw) == kLeftOut);
}

TEST_CASE("device: with JET2_GXM_DISCARD=check the volume is recorded, for the second drawing of a shot") {
    const DiscardSwitch check("check");
    Harness h;
    Scene plain(h);
    VolumeScene volume(h);
    h.drain();
    h.render.clear();
    h.device->Submit(plain.draw);
    h.device->Submit(volume.draw);
    h.device->Submit(plain.draw);
    h.frame();
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 3);
    CHECK(draws[1].alpha == decided(AlphaDecision::kDrawsNothing));
    CHECK(h.render.left_out_draws == 0);
}

TEST_CASE("device: with JET2_GXM_DISCARD=keep the volume is drawn with the game's test") {
    const DiscardSwitch keep("keep");
    Harness h;
    VolumeScene s(h);
    CHECK(decision_of(h, s.draw) == decided(AlphaDecision::kKeptSwitch));
}

// ---- the scans on their thread (scan_queue.h) -----------------------------------------------------------------------

namespace {

// A device whose scans the test runs by hand.
struct HandHarness : Harness {
    explicit HandHarness(uint64_t limit_bytes = 8u << 20, bool census = false)
        : Harness(1u << 20, JET2_TEST_FOLDER, std::string(), Scans::kByHand, limit_bytes, census) {}
    // Runs every waiting scan and ends the frame, at which the results reach the objects.
    void publish() {
        scan();
        frame();
        drain();
    }
};

// Textures of every format, kind and level count, and meshes with and without cells and address columns: what
// scans.h computes of each, as the device's objects hold it.
struct Made {
    std::vector<gpu::Texture*> textures;
    std::vector<gpu::Geometry*> meshes;
};
Made make_all(Harness& h) {
    Made made;
    uint32_t seed = 7;
    const auto random = [&seed] {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return seed;
    };
    h.device->CreateShader(gpu::STAGE_VERTEX, kRowsSource, 1 | 1u << 2);   // wants an address column
    for (const gpu::Format format : {gpu::FORMAT_BGRA8, gpu::FORMAT_BC1, gpu::FORMAT_BC2, gpu::FORMAT_BC3}) {
        for (const gpu::Kind kind : {gpu::KIND_2D, gpu::KIND_CUBE}) {
            for (uint32_t levels = 1; levels <= 3; ++levels) {
                gpu::TextureDesc desc;
                desc.format = format;
                desc.kind = kind;
                desc.width = desc.height = 64;
                desc.levels = levels;
                std::vector<std::vector<uint8_t>> texels;
                std::vector<gpu::SubData> data;
                for (uint32_t n = 0; n < jet2::gxm::texture_faces(desc) * levels; ++n) {
                    const jet2::gxm::TextureLevel level = jet2::gxm::texture_level(desc, n % levels);
                    std::vector<uint8_t> bytes(level.bytes());
                    for (uint8_t& byte : bytes) byte = random() % 5 == 0 ? static_cast<uint8_t>(random()) : 0xFF;
                    texels.push_back(std::move(bytes));
                    data.push_back(gpu::SubData{texels.back().data(), level.row_bytes, level.row_bytes * level.rows});
                }
                made.textures.push_back(h.device->CreateTexture(desc, data.data()));
                REQUIRE(made.textures.back() != nullptr);
            }
        }
    }
    const auto mesh = [&](const std::vector<float>& corners, uint32_t stride, const std::vector<uint32_t>& list) {
        const UINT count = static_cast<UINT>(corners.size() * sizeof(float) / stride);
        made.meshes.push_back(h.device->CreateGeometry(corners.data(), stride, count, list.data(),
                                                       static_cast<UINT>(list.size())));
        REQUIRE(made.meshes.back() != nullptr);
    };
    // triangles around a hole of their box: cells that say more than the box
    mesh({0, 0, 7, 1, 0.1f, 0.1f, 0, 1, 1, 0, 7, 1, 0.2f, 0.1f, 0, 1, 2, 0, 7, 1, 0.1f, 0.2f, 0, 1,
          3, 0, 7, 1, 0.8f, 0.8f, 0, 1, 4, 0, 7, 1, 0.9f, 0.8f, 0, 1, 5, 0, 7, 1, 0.8f, 0.9f, 0, 1},
         32, {0, 1, 2, 3, 4, 5});
    mesh({0, 0, 7, 1, 100, -3, 0, 1, 1, 0, 7, 1, 200, 4, 0, 1, 2, 0, 7, 1, 300, 5, 0, 1}, 32, {0, 1, 2});
    // a w of 0 and a NaN w, one float4 a vertex
    mesh({1, 2, 3, 0, 4, 5, 6, 0, 7, 8, 9, 0}, 16, {0, 1, 2});
    mesh({1, 2, 3, std::numeric_limits<float>::quiet_NaN(), 4, 5, 6, 1, 7, 8, 9, 1}, 16, {0, 1, 2});
    // address columns (the palette program's blend index is the second float4)
    mesh({0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 1, 2, 0, 0, 0}, 32, {0, 1, 2});
    return made;
}

void check_same(const gpu::Texture& a, const gpu::Texture& b) {
    CHECK(a.min_alpha == b.min_alpha);
    REQUIRE((a.alpha_grid != nullptr) == (b.alpha_grid != nullptr));
    if (a.alpha_grid) {
        CHECK(std::memcmp(a.alpha_grid->smallest, b.alpha_grid->smallest, sizeof a.alpha_grid->smallest) == 0);
        CHECK(a.alpha_grid->serial != 0);
        CHECK(b.alpha_grid->serial != 0);
    }
}

void check_same(const gpu::Geometry& a, const gpu::Geometry& b) {
    CHECK(std::memcmp(a.min_w, b.min_w, sizeof a.min_w) == 0);
    CHECK(std::memcmp(a.max_w, b.max_w, sizeof a.max_w) == 0);
    CHECK(a.zero_w == b.zero_w);
    for (int slot = 0; slot < 16; ++slot) {
        const jet2::gxm::CoordinateBox &x = a.boxes[slot], &y = b.boxes[slot];
        CHECK(x.known == y.known);
        CHECK(x.two_floats == y.two_floats);
        if (x.known) CHECK((x.u0 == y.u0 && x.v0 == y.v0 && x.u1 == y.u1 && x.v1 == y.v1));
    }
    REQUIRE(a.triangle_cells.size() == b.triangle_cells.size());
    for (size_t n = 0; n < a.triangle_cells.size(); ++n) {
        CHECK(a.triangle_cells[n].slot == b.triangle_cells[n].slot);
        CHECK(a.triangle_cells[n].order == b.triangle_cells[n].order);
        CHECK(std::memcmp(&a.triangle_cells[n].cells, &b.triangle_cells[n].cells, sizeof(jet2::gxm::CellSet)) == 0);
    }
    REQUIRE(a.address_values.size() == b.address_values.size());
    for (size_t n = 0; n < a.address_values.size(); ++n) {
        CHECK(a.address_values[n].column == b.address_values[n].column);
        CHECK(a.address_values[n].values == b.address_values[n].values);
    }
}

jet2::gxm::HeapStaging& staging_of(Harness& h) {
    return *static_cast<jet2::gxm::HeapStaging*>(h.render.staging);
}

}  // namespace

TEST_CASE("device: what the scan thread finds is what the device finds scanning itself") {
    Harness inline_scans;
    HandHarness by_thread;
    const Made expected = make_all(inline_scans);
    const Made made = make_all(by_thread);
    CHECK(made.textures[0]->min_alpha == 0);
    CHECK(made.textures[0]->alpha_grid == nullptr);
    CHECK_FALSE(made.meshes[0]->boxes[1].known);
    by_thread.publish();
    uint32_t grids = 0, cells = 0, columns = 0;
    for (size_t n = 0; n < made.textures.size(); ++n) {
        CAPTURE(n);
        check_same(*made.textures[n], *expected.textures[n]);
        grids += made.textures[n]->alpha_grid != nullptr;
    }
    for (size_t n = 0; n < made.meshes.size(); ++n) {
        CAPTURE(n);
        check_same(*made.meshes[n], *expected.meshes[n]);
        cells += !made.meshes[n]->triangle_cells.empty();
        columns += !made.meshes[n]->address_values.empty();
    }
    CHECK(grids > 0);
    CHECK(cells > 0);
    CHECK(columns > 0);
}

TEST_CASE("device: a cut-out keeps its alpha test until its scans are published, and is then as with inline scans") {
    HandHarness h;
    CutoutScene s(h);
    CHECK(decision_of(h, s.draw) == decided(AlphaDecision::kKeptTexture));
    CHECK(h.scan() >= 2);
    CHECK(decision_of(h, s.draw) == decided(AlphaDecision::kKeptTexture));   // no publication before a frame's end
    h.frame();
    CHECK(decision_of(h, s.draw) == decided(AlphaDecision::kRemovedRegion));
}

// The decider keeps its answer with the mesh (decider_memo.h): a publication that changes what the answer was made of
// must be seen, of the texture alone and of the mesh alone.
TEST_CASE("device: a mesh's kept answer does not outlive the publication of its texture's scan") {
    HandHarness h;
    CutoutScene s(h);
    h.publish();
    CHECK(decision_of(h, s.draw) == decided(AlphaDecision::kRemovedRegion));
    s.draw.textures[0] = s.make_holed(3, 3);   // another texture, its scan waiting
    CHECK(decision_of(h, s.draw) == decided(AlphaDecision::kKeptTexture));
    CHECK(decision_of(h, s.draw) == decided(AlphaDecision::kKeptTexture));
    h.publish();
    CHECK(decision_of(h, s.draw) == decided(AlphaDecision::kRemovedRegion));
}

TEST_CASE("device: a mesh's kept answer does not outlive the publication of its own scan") {
    HandHarness h;
    CutoutScene s(h);
    h.publish();
    s.use_triangles({0.1f, 0.1f, 0.3f, 0.1f, 0.1f, 0.3f});   // another mesh, its scan waiting
    CHECK(decision_of(h, s.draw) == decided(AlphaDecision::kKeptTexture));
    CHECK(decision_of(h, s.draw) == decided(AlphaDecision::kKeptTexture));
    h.publish();
    CHECK(decision_of(h, s.draw) == decided(AlphaDecision::kRemovedRegion));
}

TEST_CASE("device: a blended draw keeps blending until its texture's alpha is published") {
    HandHarness h;
    CutoutScene s(h);
    s.draw.textures[0] = s.make_corner(255);
    s.draw.state.blendEnable = 1;
    s.draw.state.blendOp = gpu::OP_ADD;
    s.draw.state.srcColour = s.draw.state.srcAlpha = gpu::BLEND_SRC_ALPHA;
    s.draw.state.dstColour = s.draw.state.dstAlpha = gpu::BLEND_INV_SRC_ALPHA;
    h.device->Submit(s.draw);
    h.publish();
    h.device->Submit(s.draw);
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 2);
    CHECK_FALSE(draws[0].blend_off);
    CHECK(draws[1].blend_off);
}

TEST_CASE("device: rows remembered before the addresses are known are forgotten at publication") {
    HandHarness h;
    RowScene s(h);
    h.device->Submit(s.draw);
    h.publish();
    h.device->Submit(s.draw);
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 2);
    CHECK(s.written(draws[0].vertex_constants) == lines_of(every_row_of_c()));
    CHECK(s.written(draws[1].vertex_constants) == lines_of(rows_read({0, 3, 6})));   // the addresses times c[96]
}

TEST_CASE("device: a shadow volume of alpha 0 is drawn until its vertices are scanned, then left out") {
    HandHarness h;
    VolumeScene s(h);
    CHECK(decision_of(h, s.draw) != kLeftOut);
    h.publish();
    CHECK(decision_of(h, s.draw) == kLeftOut);
}

TEST_CASE("device: an object released or copied into before its results are published gets none") {
    HandHarness h;
    Scene s(h);
    h.publish();
    CHECK(s.texture->min_alpha == 0x40);
    h.drain();
    const uint32_t live = staging_of(h).live();
    const float corners[12] = {0, 0, 0, 1, 1, 0, 0, 1, 0, 1, 0, 1};
    const uint32_t list[3] = {0, 1, 2};
    // released while queued, and after the scan
    for (const bool run : {false, true}) {
        gpu::Texture* const texture = s.make_texture(0x40);
        gpu::Geometry* const geometry = h.device->CreateGeometry(corners, 16, 3, list, 3);
        if (run) h.scan();
        h.device->Release(texture);
        h.device->Release(geometry);
    }
    // copied into while queued, and after the scan
    gpu::Texture* const queued = s.make_texture(0x40);
    h.device->Copy(queued, s.colour);
    gpu::Texture* const run = s.make_texture(0x40);
    h.scan();
    h.device->Copy(run, s.colour);
    h.publish();
    for (gpu::Texture* texture : {queued, run}) {
        CHECK(texture->min_alpha == 0);
        CHECK(texture->alpha_grid == nullptr);
    }
    CHECK(staging_of(h).live() == live);
}

TEST_CASE("device: past the byte limit a creation is scanned at once") {
    HandHarness h(100);   // one 64-byte block, not two
    Scene s(h);           // its texture waits
    gpu::Texture* const second = s.make_texture(0x40);
    CHECK(second->min_alpha == 0x40);
    CHECK(s.texture->min_alpha == 0);
    CHECK(h.scan() == 1);
    gpu::Texture* const third = s.make_texture(0x40);
    CHECK(third->min_alpha == 0);
    h.publish();
    CHECK(s.texture->min_alpha == 0x40);
    CHECK(third->min_alpha == 0x40);
}

TEST_CASE("device: JET2_GXM_SCANS=inline scans at creation, and an unknown value is the worker") {
    for (const char* value : {"inline", "worker", "bogus"}) {
        CAPTURE(value);
        const Environment mode("JET2_GXM_SCANS", value);
        HandHarness h;
        const bool inline_scans = std::string(value) == "inline";
        bool said = false;
        for (const std::string& line : log_lines())
            said = said || line.find(inline_scans ? "JET2_GXM_SCANS=inline" : "JET2_GXM_SCANS=worker") !=
                               std::string::npos;
        CHECK(said);
        Scene s(h);
        CHECK(s.texture->min_alpha == (inline_scans ? 0x40 : 0));
        CHECK(h.scan() == (inline_scans ? 0u : 1u));
    }
}

TEST_CASE("device: meshes and the worker's scans are timed, and a second without creations says nothing") {
    HandHarness h(100);
    jet2_gxm_log_stats();
    h.publish();
    jet2_gxm_log_stats();
    log_lines().clear();
    Scene s(h);   // a texture, waiting
    gpu::Texture* const at_once = s.make_texture(0x40);
    const float corners[12] = {0, 0, 0, 1, 1, 0, 0, 1, 0, 1, 0, 1};
    const uint32_t list[3] = {0, 1, 2};
    gpu::Geometry* const mesh = h.device->CreateGeometry(corners, 16, 3, list, 3);   // 60 bytes: scanned at once
    h.publish();
    jet2_gxm_log_stats();
    const auto lines = [](const char* begins) {
        std::vector<std::string> found;
        for (const std::string& line : log_lines())
            if (line.find(begins) == 0) found.push_back(line);
        return found;
    };
    REQUIRE(lines("gxm: geometry created ").size() == 1);
    CHECK(lines("gxm: geometry created ")[0].find("created 1 in ") != std::string::npos);
    CHECK(lines("gxm: geometry created ")[0].find(" ms: scans ") != std::string::npos);
    CHECK(lines("gxm: geometry created ")[0].find(", staging copy ") != std::string::npos);
    REQUIRE(lines("gxm: scans on the worker: ").size() == 1);
    const std::string worker = lines("gxm: scans on the worker: ")[0];
    CHECK(worker.find("worker: 1 jobs, 64 bytes, ") != std::string::npos);
    CHECK(worker.find(" at most 1 frames to publication, 2 scanned at once") != std::string::npos);
    log_lines().clear();
    h.frame();
    jet2_gxm_log_stats();
    CHECK(lines("gxm: geometry created ").empty());
    CHECK(lines("gxm: scans on the worker: ").empty());
    h.device->Release(at_once);
    h.device->Release(mesh);
}

TEST_CASE("device: the census is given what a texture's scan found once it is published, and only when wanted") {
    for (const bool census : {false, true}) {
        CAPTURE(census);
        HandHarness h(8u << 20, census);
        h.drain();
        h.render.clear();   // the stand-in textures' facts
        Scene s(h);
        gpu::Texture* const released = s.make_texture(0x40);
        std::vector<uint8_t> texels(64, 0x40);
        texels[3] = 0;
        const gpu::SubData data{texels.data(), 16, 64};
        gpu::TextureDesc desc;
        desc.width = desc.height = 4;
        gpu::Texture* const holed = h.device->CreateTexture(desc, &data);
        h.scan();
        h.device->Release(released);
        h.drain();
        CHECK(h.render.named("texture_scanned").empty());
        h.frame();
        h.drain();
        h.frame();   // the records of a publication follow its frame's
        h.drain();
        const auto told = h.render.named("texture_scanned");
        if (!census) {
            CHECK(told.empty());
            continue;
        }
        const auto facts = [&](gpu::Texture* texture) {
            for (const Call& call : told)
                if (call.texture == texture) return call.facts;
            FAIL("no facts for the texture");
            return jet2::gxm::TextureFacts();
        };
        CHECK(told.size() == 2);   // the scene's and the holed one: none for the released
        CHECK(facts(s.texture).min_alpha == 0x40);
        CHECK(facts(s.texture).has_grid == 1);
        CHECK(facts(holed).min_alpha == 0);
        CHECK(facts(holed).zero_first == 1);
        CHECK(facts(holed).texels_first == 16);
        CHECK(std::memcmp(facts(holed).grid.smallest, holed->alpha_grid->smallest, sizeof facts(holed).grid.smallest) == 0);
    }
}

TEST_CASE("device: the census counts the meshes that hold cells, from their publication to their release") {
    HandHarness h;
    // two triangles on both sides of the middle: cells that say more than the box of their coordinates
    const float corners[48] = {0, 0, 7, 1, 0.1f, 0.1f, 0, 1, 1, 0, 7, 1, 0.2f, 0.1f, 0, 1, 2, 0, 7, 1, 0.1f, 0.2f, 0, 1,
                               3, 0, 7, 1, 0.8f, 0.8f, 0, 1, 4, 0, 7, 1, 0.9f, 0.8f, 0, 1, 5, 0, 7, 1, 0.8f, 0.9f, 0, 1};
    const uint32_t list[6] = {0, 1, 2, 3, 4, 5};
    gpu::Geometry* const mesh = h.device->CreateGeometry(corners, 32, 6, list, 6);
    const auto counted = [&] {
        h.frame();
        h.drain();
        return std::make_pair(h.render.cells_meshes, h.render.cells_bytes);
    };
    CHECK(counted() == std::make_pair(0u, 0u));
    h.scan();
    counted();   // published at this frame's end
    const auto held = counted();
    CHECK(held.first == 1);
    CHECK(held.second == mesh->triangle_cells.size() * sizeof(jet2::gxm::TriangleCells));
    CHECK(held.second > 0);
    h.device->Release(mesh);
    CHECK(counted() == std::make_pair(0u, 0u));
}

TEST_CASE("device: creations, draws, releases and copies while the scan thread runs") {
    Harness h(1u << 20, JET2_TEST_FOLDER, std::string(), Scans::kThread);
    CutoutScene s(h);
    for (uint32_t n = 0; n < 200; ++n) {
        gpu::Texture* const texture = s.make_holed(3, 3);
        gpu::Texture* const corner = s.make_corner(static_cast<uint8_t>(n));
        s.use_triangles({0.1f, 0.1f, 0.2f, 0.1f, 0.1f, 0.2f, 0.3f, 0.3f, 0.4f, 0.3f, 0.3f, 0.4f});
        s.draw.textures[0] = n % 2 ? texture : corner;
        h.device->Submit(s.draw);
        if (n % 3 == 0) h.device->Copy(corner, s.colour);
        h.device->Release(corner);
        if (n % 4 == 0) h.device->Release(texture);
        if (n % 5 == 0) h.device->Release(s.geometry);
        if (n % 2 == 0) h.frame();
    }
    // every waiting scan ends: the frames publish
    gpu::Texture* const last = s.make_holed(3, 3);
    while (last->alpha_grid == nullptr) h.frame();
    CHECK(last->min_alpha == 0);
    // the end comes with scans waiting
    for (uint32_t n = 0; n < 20; ++n) s.make_corner(128);
}

// ---- the encode thread (decider.h) --------------------------------------------------------------------------------

namespace {

// The calls the render thread was given, in words: every value byte for byte, every object by the order of its creation
// (the two devices' objects have addresses of their own, and a freed one may be taken again), and no slot address.
std::string in_words(Harness& h) {
    std::map<const void*, size_t> objects;
    size_t made = 0;
    const auto object = [&objects, &made](const void* at) -> std::string {
        if (at == nullptr) return "-";
        const auto found = objects.emplace(at, made);
        if (found.second) ++made;
        return std::to_string(found.first->second);
    };
    const auto bytes = [](const void* at, size_t size) {
        static constexpr char kHex[] = "0123456789abcdef";
        std::string text = std::to_string(size) + ":";
        for (size_t i = 0; i < size; ++i) {
            const uint8_t b = static_cast<const uint8_t*>(at)[i];
            text += kHex[b >> 4], text += kHex[b & 15];
        }
        return text;
    };
    std::lock_guard<std::mutex> lock(h.render.mutex);
    std::string words;
    for (const Call& c : h.render.calls) {
        if (c.op.rfind("create_", 0) == 0)   // a new object, at whatever address
            objects.erase(c.op == "create_texture" ? static_cast<const void*>(c.texture)
                          : c.op == "create_shader" ? static_cast<const void*>(c.shader)
                                                    : static_cast<const void*>(c.geometry));
        words += c.op;
        for (const void* at : {static_cast<const void*>(c.texture), static_cast<const void*>(c.source),
                               static_cast<const void*>(c.shader), static_cast<const void*>(c.geometry),
                               static_cast<const void*>(c.colour), static_cast<const void*>(c.depth),
                               static_cast<const void*>(c.vertex_shader), static_cast<const void*>(c.pixel_shader)})
            words += " " + object(at);
        for (int i = 0; i < 4; ++i) {
            words += " " + object(c.textures[i]);
            if (c.textures[i]) words += " " + bytes(&c.samplers[i], sizeof c.samplers[i]);
        }
        words += " " + bytes(c.vertex_constants.data(), c.vertex_constants.size());
        words += " " + bytes(c.pixel_constants.data(), c.pixel_constants.size());
        words += " " + bytes(c.vertices.data(), c.vertices.size());
        words += " " + bytes(c.indices.data(), c.indices.size() * 4);
        words += " " + bytes(c.data.data(), c.data.size());
        words += " " + std::to_string(c.stride) + " " + std::to_string(c.index_count) + " " + std::to_string(c.frame);
        words += " " + std::to_string(c.without_blur) + std::to_string(c.without_scale) + std::to_string(c.blend_off) +
                 std::to_string(c.blend_off_by_region) + " " + std::to_string(c.alpha);
        if (c.cut) {   // the runs were tested (gxm/runs.h)
            words += " cut";
            for (const auto& range : c.ranges)
                words += " " + std::to_string(range.first) + "+" + std::to_string(range.count);
        }
        if (c.op == "texture_scanned")
            words += " " + std::to_string(c.facts.min_alpha) + " " + std::to_string(c.facts.has_grid) +
                     (c.facts.has_grid ? " " + bytes(c.facts.grid.smallest, sizeof c.facts.grid.smallest) : std::string());
        words += "\n";
    }
    words += "left out " + std::to_string(h.render.left_out_draws) + " " + std::to_string(h.render.left_out_indices);
    words += " cells " + std::to_string(h.render.cells_meshes) + " " + std::to_string(h.render.cells_bytes);
    words += " draws " + std::to_string(h.device->stats().draws) + "\n";
    return words;
}

// A scene whose vertex constants are a block marked as device.cpp marks its programs' (packets.h): the encode thread
// keeps a copy of it and takes the marked rows. Row 3 and two rows past the marked ones are compared, not marked.
struct MarkedScene : Scene {
    static constexpr uint32_t kRows = 40;
    explicit MarkedScene(Harness& harness) : Scene(harness), block(kRows * 4, 0.0f) {
        static constexpr unsigned kCompared[] = {3, 30, 31};
        jet2_gxm_constant_block(block.data(), kRows * 16, kCompared, 3);
        draw.vertexConstants = block.data();
        draw.vertexConstantBytes = kRows * 16;
    }
    // Rows [first, first + count) written, and marked.
    void write(uint32_t first, uint32_t count, float value, bool mark = true) {
        for (uint32_t i = first * 4; i < (first + count) * 4; i++) block[i] = value + static_cast<float>(i);
        if (mark) jet2_gxm_constant_rows(first, count);
        draw.vertexConstantsGeneration = ++generation;
    }
    std::vector<float> block;
    uint32_t generation = 100;
};

// Draws with vertices of their own: a large one (past what a packet holds), a line strip, and one without vertices.
struct StreamedScene : Scene {
    explicit StreamedScene(Harness& harness) : Scene(harness) {
        large.resize(4 * 1500);
        for (size_t i = 0; i < large.size(); i++) large[i] = static_cast<float>(i);
        list.resize(3000);
        for (size_t i = 0; i < list.size(); i++) list[i] = static_cast<uint32_t>(i % 1500);
    }
    std::vector<float> large;
    std::vector<uint32_t> list;
};

// Draws of every decision, their state changed in every way, with scans, copies, releases, creations and frames between.
// `pace`: the device thread waits for the render thread after every `pace`-th step (0: never, so that the encode thread
// runs behind it).
std::string play_script(const char* mode, uint32_t pace) {
    setenv("JET2_GXM_ENCODE", mode, 1);
    Harness h(1u << 20, JET2_TEST_FOLDER, std::string(), Scans::kByHand, 8u << 20, true);
    unsetenv("JET2_GXM_ENCODE");
    CutoutScene cutout(h);
    SurroundedScene surrounded(h);
    VolumeScene volume(h);
    Scene plain(h);
    MarkedScene marked(h);
    StreamedScene streamed(h);
    gpu::Texture* copied = cutout.make_holed(0, 0);
    gpu::Texture* const target = h.device->CreateTexture(target_desc(64, 64, gpu::FORMAT_BGRA8), nullptr);
    uint32_t steps = 0;
    const auto step = [&] {
        if (pace != 0 && ++steps % pace == 0) h.drain();
    };
    const auto draw = [&](gpu::Draw& d) {
        h.device->Submit(d);
        step();
    };
    for (uint32_t n = 0; n < 60; ++n) {
        draw(cutout.draw);
        draw(volume.draw);
        draw(plain.draw);
        draw(surrounded.draw);
        cutout.draw.textures[0] = n % 3 == 0 ? copied : cutout.make_holed(n % 4, n % 3);
        cutout.draw.samplers[0].address[0] = n % 5 == 0 ? gpu::ADDRESS_WRAP : gpu::ADDRESS_CLAMP;
        draw(cutout.draw);
        plain.draw.state.blendEnable = n % 2;
        plain.draw.state.srcColour = plain.draw.state.srcAlpha = gpu::BLEND_SRC_ALPHA;
        plain.draw.state.dstColour = plain.draw.state.dstAlpha = gpu::BLEND_INV_SRC_ALPHA;
        plain.draw.viewport[2] = 100.0f + static_cast<float>(n % 7);
        plain.draw.scissor.right = 100 + static_cast<int>(n % 5);
        draw(plain.draw);
        marked.write((n * 7) % 24, 1 + n % 5, static_cast<float>(n));
        if (n % 5 == 0) marked.write(3, 1, static_cast<float>(n), false);    // compared
        if (n % 8 == 0) marked.write(30, 2, static_cast<float>(n), false);   // compared
        draw(marked.draw);
        draw(marked.draw);
        streamed.draw.vertices = n % 4 == 3 ? nullptr : streamed.large.data();
        streamed.draw.vertexCount = 1500;
        streamed.draw.indices = streamed.list.data();
        streamed.draw.indexCount = n % 2 ? 3 : 3000;
        streamed.draw.state.topology = n % 3 == 0 ? gpu::TOPOLOGY_LINE_STRIP : gpu::TOPOLOGY_TRIANGLES;
        draw(streamed.draw);
        if (n % 7 == 0) volume.set_pixel_constant(316, n % 14 == 0 ? 0.0f : 0.5f);
        if (n % 11 == 0) volume.use_alphas(n % 22 == 0 ? std::vector<float>{0, 0, 0} : std::vector<float>{0, 1, 0});
        if (n % 4 == 0) {
            h.device->Copy(target, plain.colour);
            step();
        }
        if (n % 9 == 0) {
            gpu::Texture* const released = copied;
            h.device->Release(released);
            copied = cutout.make_holed(1, 1);
            if (cutout.draw.textures[0] == released) cutout.draw.textures[0] = copied;   // as the game: not drawn again
            step();
        }
        if (n % 6 == 0) h.scan();
        if (n % 2 == 0) {
            h.frame(plain.colour);
            step();
        }
    }
    h.scan();
    h.frame();
    draw(cutout.draw);
    draw(volume.draw);
    h.frame();
    h.drain();
    return in_words(h);
}

}  // namespace

TEST_CASE("device: the encode check says when a marked block's row was written without its mark") {
    setenv("JET2_GXM_ENCODE", "check", 1);
    Harness h(1u << 20, JET2_TEST_FOLDER, std::string(), Scans::kByHand, 8u << 20, true);
    unsetenv("JET2_GXM_ENCODE");
    MarkedScene marked(h);
    const auto differences = [] {
        return std::count_if(log_lines().begin(), log_lines().end(), [](const std::string& line) {
            return line.find("encode check differs") != std::string::npos;
        });
    };
    marked.write(5, 2, 1.0f);
    h.device->Submit(marked.draw);
    marked.write(12, 1, 2.0f);
    h.device->Submit(marked.draw);
    h.frame();
    h.drain();
    CHECK(differences() == 0);
    marked.write(9, 1, 3.0f, false);
    h.device->Submit(marked.draw);
    h.drain();
    CHECK(differences() == 1);
}

TEST_CASE("device: the render thread is given the same calls, byte for byte, inline and on the encode thread") {
    const std::string inline_calls = play_script("inline", 0);
    CHECK(inline_calls.find(" " + std::to_string(static_cast<int>(AlphaDecision::kRemovedRegion)) + "\n") !=
          std::string::npos);
    CHECK(inline_calls.find("left out 0 ") == std::string::npos);
    for (const uint32_t pace : {0u, 1u, 3u}) {
        CAPTURE(pace);
        const std::string checked = play_script("check", pace);
        CHECK(std::none_of(log_lines().begin(), log_lines().end(), [](const std::string& line) {
            return line.find("encode check differs") != std::string::npos;
        }));
        CHECK(checked == inline_calls);
        const std::string threaded = play_script("thread", pace);
        const bool logged = std::any_of(log_lines().begin(), log_lines().end(), [](const std::string& line) {
            return line.find("encode thread (JET2_GXM_ENCODE=thread)") != std::string::npos;
        });
        CHECK(logged);
        REQUIRE(threaded.size() == inline_calls.size());
        CHECK(threaded == inline_calls);
    }
}

// ---- the runs' arena (gxm/run_pass.h) ----------------------------------------------------------------------------

TEST_CASE("device: the runs' arena keeps sets a line of the cache apart and takes their room back") {
    using jet2::gxm::RunArena;
    using jet2::gxm::RunSet;
    // a RunSet of `count` runs, its bytes told apart by `tag`
    const auto make = [](uint32_t count, uint8_t tag) {
        std::vector<uint32_t> words((RunSet::bytes_for(count) + 3) / 4);
        std::memset(words.data(), tag, words.size() * 4);
        reinterpret_cast<RunSet*>(words.data())->count = static_cast<uint16_t>(count);
        return words;
    };
    const auto of = [](const std::vector<uint32_t>& words) -> const RunSet& {
        return *reinterpret_cast<const RunSet*>(words.data());
    };
    const auto same = [&of](const RunSet* kept, const std::vector<uint32_t>& words) {
        return std::memcmp(kept, words.data(), of(words).bytes()) == 0;
    };
    RunArena arena;
    const auto a = make(1, 0x11), b = make(100, 0x22), c = make(4096, 0x33), d = make(30, 0x44);
    const RunSet* const at_a = arena.add(of(a));
    const RunSet* const at_b = arena.add(of(b));
    const RunSet* const at_c = arena.add(of(c));
    REQUIRE(at_a != nullptr);
    REQUIRE(at_b != nullptr);
    REQUIRE(at_c != nullptr);
    for (const RunSet* set : {at_a, at_b, at_c}) CHECK(reinterpret_cast<uintptr_t>(set) % 32 == 0);
    CHECK(same(at_a, a));
    CHECK(same(at_b, b));
    CHECK(same(at_c, c));
    // side by side: a set of one run takes two lines
    CHECK(reinterpret_cast<const uint8_t*>(at_b) - reinterpret_cast<const uint8_t*>(at_a) == 64);
    const auto lines = [&of](const std::vector<uint32_t>& w) { return static_cast<uint32_t>((of(w).bytes() + 31) / 32 * 32); };
    CHECK(arena.bytes() == lines(a) + lines(b) + lines(c));
    // the room of two neighbours is one room again
    arena.remove(at_a);
    arena.remove(at_b);
    CHECK(arena.bytes() == lines(c));
    const auto wide = make(100, 0x55);   // 640 bytes: more than a's room, within a's and b's
    CHECK(arena.add(of(wide)) == at_a);
    const RunSet* const at_d = arena.add(of(d));
    CHECK(same(at_d, d));
    CHECK(same(at_c, c));
    arena.remove(nullptr);
    // past a chunk: a second one, and everything stays as it was
    std::vector<const RunSet*> many;
    const auto e = make(4096, 0x66);
    for (int i = 0; i < 8; ++i) {
        many.push_back(arena.add(of(e)));
        REQUIRE(many.back() != nullptr);
    }
    for (const RunSet* set : many) CHECK(same(set, e));
    CHECK(same(at_c, c));
    CHECK(arena.bytes() == lines(c) + lines(wide) + lines(d) + 8 * lines(e));
    for (const RunSet* set : many) arena.remove(set);
    CHECK(arena.bytes() == lines(c) + lines(wide) + lines(d));
}

// ---- runs of kept meshes (gxm/runs.h, JET2_GXM_RUNS) -----------------------------------------------------------------

namespace {

// Two squares of 8x8 quads facing the eye in one mesh at z = 10, one around x = 0 and one around x = 40 (outside the
// view), drawn by the pipeline of kLinearSource with X = x, Y = y and W = z.
struct RunScene : Scene {
    explicit RunScene(Harness& harness) : Scene(harness) {
        linear = harness.device->CreateShader(gpu::STAGE_VERTEX, kLinearSource, 1);
        draw.vertexShader = linear;
        constants_v.assign(384, 0);
        const auto set = [this](uint32_t byte, float x, float y, float z, float w) {
            const float v[4] = {x, y, z, w};
            std::memcpy(constants_v.data() + byte, v, sizeof v);
        };
        set(0, 1.0f / 480, 1.0f / 272, 1, 0);   // screen
        set(16, 0, 0, 960, 544);                // screenView
        set(320, 1, 0, 0, 0);
        set(336, 0, 1, 0, 0);
        set(352, 0, 0, 1, 1);
        draw.vertexConstants = constants_v.data();
        draw.vertexConstantBytes = 384;
        draw.vertexConstantsGeneration = 7;
        for (const float centre : {0.0f, 40.0f}) {
            const uint32_t base = static_cast<uint32_t>(mesh.size() / 4);
            for (uint32_t j = 0; j <= 8; ++j)
                for (uint32_t i = 0; i <= 8; ++i) {
                    const float p[4] = {centre + float(i) - 4, float(j) - 4, 10, 1};
                    mesh.insert(mesh.end(), p, p + 4);
                }
            const auto at = [base](uint32_t i, uint32_t j) { return base + j * 9 + i; };
            for (uint32_t j = 0; j < 8; ++j)
                for (uint32_t i = 0; i < 8; ++i) {
                    const uint32_t q[6] = {at(i, j + 1), at(i + 1, j + 1), at(i, j),
                                           at(i + 1, j + 1), at(i + 1, j), at(i, j)};
                    mesh_indices.insert(mesh_indices.end(), q, q + 6);
                }
        }
    }

    gpu::Geometry* create(uint32_t topology = gpu::TOPOLOGY_TRIANGLES) {
        jet2_gxm_geometry_topology(topology, 1);
        gpu::Geometry* geometry = harness.device->CreateGeometry(
            mesh.data(), 16, static_cast<uint32_t>(mesh.size() / 4), mesh_indices.data(),
            static_cast<uint32_t>(mesh_indices.size()));
        REQUIRE(geometry);
        return geometry;
    }

    void submit(gpu::Geometry* geometry) {
        draw.geometry = geometry;
        draw.vertices = nullptr;
        draw.indices = nullptr;
        draw.vertexCount = static_cast<uint32_t>(mesh.size() / 4);
        draw.indexCount = static_cast<uint32_t>(mesh_indices.size());
        draw.state.topology = gpu::TOPOLOGY_TRIANGLES;
        harness.device->Submit(draw);
    }

    std::string runs_line() {
        harness.frame();
        harness.drain();   // the decisions have tested every draw
        log_lines().clear();
        harness.device->log_stats();
        for (const std::string& line : log_lines())
            if (line.find("gxm: runs:") == 0) return line;
        return std::string();
    }

    gpu::Shader* linear;
    std::vector<float> mesh;
    std::vector<uint32_t> mesh_indices;
};

}  // namespace

TEST_CASE("device: without JET2_GXM_RUNS the runs are tested while the GPU's vertex job is heavy") {
    const Environment size("JET2_GXM_RUNS_SIZE", "8");
    Harness h;
    RunScene s(h);
    gpu::Geometry* geometry = s.create();
    REQUIRE(geometry->run_set != nullptr);
    REQUIRE(h.render.vertex_job_us != nullptr);
    for (const uint32_t us : {5900u, 19200u}) {
        h.render.vertex_job_us->store(us);
        h.frame();
        s.submit(geometry);
        h.drain();
    }
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 2);
    CHECK_FALSE(draws[0].cut);
    CHECK(draws[1].cut);
}

TEST_CASE("device: with JET2_GXM_RUNS=0 no runs are made") {
    const Environment mode("JET2_GXM_RUNS", "0");
    Harness h;
    RunScene s(h);
    gpu::Geometry* geometry = s.create();
    CHECK(geometry->run_set == nullptr);
    CHECK(s.linear->position == nullptr);
    s.submit(geometry);
    CHECK(s.runs_line().empty());
}

TEST_CASE("device: JET2_GXM_RUNS=count makes runs of kept meshes and counts what would be left out, drawing all") {
    const Environment mode("JET2_GXM_RUNS", "count");
    const Environment size("JET2_GXM_RUNS_SIZE", "8");
    Harness h;
    RunScene s(h);
    CHECK(s.linear->position != nullptr);
    CHECK(s.vertex->position == nullptr);   // kVertexSource has no position of the known forms
    gpu::Geometry* geometry = s.create();
    REQUIRE(geometry->run_set != nullptr);
    CHECK(geometry->run_set->count == 32);
    s.submit(geometry);
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 1);
    CHECK(draws[0].geometry == geometry);
    const std::string line = s.runs_line();
    CAPTURE(line);
    CHECK(line.find("a frame 1 draws with runs (0 kept without, 0 left out whole, 1 cut by the view's edge), 256 "
                    "triangles, 128 out of view; indices 384 of 768, vertices only left out use 81 of 162; 32 runs tested, "
                    "1 ranges, 1 views made") != std::string::npos);
    CHECK(line.find("1 meshes hold") != std::string::npos);

    // culled the other way: the square in view faces away, which the runs do not ask about
    s.draw.state.cull = gpu::CULL_FRONT;
    s.submit(geometry);
    const std::string culled = s.runs_line();
    CAPTURE(culled);
    CHECK(culled.find("(0 kept without, 0 left out whole, 1 cut by the view's edge), 256 triangles, "
                      "128 out of view") != std::string::npos);
    CHECK(culled.find(", 0 views made") != std::string::npos);   // the view of the draw before: nothing of it changed

    h.device->Release(geometry);
    CHECK(s.runs_line().empty());   // no draws, no runs held: nothing to say
}

TEST_CASE("device: a mesh of another topology than the draw's, or without the position first, is drawn whole") {
    const Environment mode("JET2_GXM_RUNS", "count");
    const Environment size("JET2_GXM_RUNS_SIZE", "8");
    Harness h;
    RunScene s(h);
    gpu::Geometry* lines = s.create(gpu::TOPOLOGY_LINES);
    CHECK(lines->run_set == nullptr);
    jet2_gxm_geometry_topology(gpu::TOPOLOGY_TRIANGLES, 1u << 3);
    gpu::Geometry* unplaced = h.device->CreateGeometry(s.mesh.data(), 16, static_cast<uint32_t>(s.mesh.size() / 4),
                                                       s.mesh_indices.data(),
                                                       static_cast<uint32_t>(s.mesh_indices.size()));
    CHECK(unplaced->run_set == nullptr);
    gpu::Geometry* strip = s.create(gpu::TOPOLOGY_TRIANGLE_STRIP);
    REQUIRE(strip->run_set != nullptr);
    s.submit(strip);   // drawn as a list: not the order its runs were made for
    const std::string line = s.runs_line();
    CAPTURE(line);
    CHECK(line.find("a frame 0 draws with runs (1 kept without") != std::string::npos);
    CHECK(line.find("other 1 (162)") != std::string::npos);

    // wireframe, and a program whose position is not of a known form
    gpu::Geometry* list = s.create();
    s.draw.state.wireframe = 1;
    s.submit(list);
    s.draw.state.wireframe = 0;
    s.draw.vertexShader = s.vertex;
    s.submit(list);
    const std::string refused = s.runs_line();
    CAPTURE(refused);
    CHECK(refused.find("without runs: program 1 (162 vertices), lines 1 (162), one run 0 (0), other 0 (0)") !=
          std::string::npos);
}

TEST_CASE("device: JET2_GXM_RUNS=1 hands the render thread the ranges that may show") {
    const Environment mode("JET2_GXM_RUNS", "1");
    const Environment size("JET2_GXM_RUNS_SIZE", "8");
    Harness h;
    RunScene s(h);
    gpu::Geometry* geometry = s.create();
    REQUIRE(geometry->run_set != nullptr);
    s.submit(geometry);                        // the square at 40 is outside the view
    const float away[4] = {10000, 0, 0, 0};    // and with X = x + 10000 (the matrix's fourth row) the other is too
    std::memcpy(s.constants_v.data() + 368, away, sizeof away);
    s.draw.vertexConstantsGeneration = 8;
    s.submit(geometry);
    std::memset(s.constants_v.data() + 368, 0, sizeof away);
    s.draw.vertexConstantsGeneration = 9;
    s.draw.state.cull = gpu::CULL_NONE;
    s.draw.state.wireframe = 1;                // not tested
    s.submit(geometry);
    s.draw.state.wireframe = 0;
    s.draw.vertexShader = s.vertex;            // nor a program whose position is not of a known form
    s.submit(geometry);
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 4);
    REQUIRE(draws[0].cut);
    REQUIRE(draws[0].ranges.size() == 1);
    CHECK(draws[0].ranges[0].first == 0);
    CHECK(draws[0].ranges[0].count == 384);   // the first square's 128 triangles
    CHECK(draws[1].cut);
    CHECK(draws[1].ranges.empty());
    CHECK_FALSE(draws[2].cut);
    CHECK_FALSE(draws[3].cut);
    const std::string line = s.runs_line();
    CAPTURE(line);
    // drawing counts nothing and reads no clock: that is "count" and "check"
    CHECK(line.find("gxm: runs: 1 meshes hold") == 0);
    CHECK(line.find("draws with runs") == std::string::npos);
}

TEST_CASE("device: JET2_GXM_RUNS=auto tests the runs only while the GPU's vertex job is heavy") {
    const Environment mode("JET2_GXM_RUNS", "auto");
    const Environment size("JET2_GXM_RUNS_SIZE", "8");
    Harness h;
    RunScene s(h);
    gpu::Geometry* geometry = s.create();
    REQUIRE(geometry->run_set != nullptr);   // made whether or not they are tested
    REQUIRE(h.render.vertex_job_us != nullptr);
    // a frame of one draw, after the render side has published `us` as the vertex job's mean
    std::vector<bool> expected;
    const auto frame = [&](uint32_t us, bool tested) {
        h.render.vertex_job_us->store(us);
        h.frame();   // the recording half looks once a frame
        s.submit(geometry);
        h.drain();
        expected.push_back(tested);
    };
    s.submit(geometry);   // nothing is known of the GPU yet
    h.drain();
    expected.push_back(false);
    frame(15000, false);   // not over 15 ms
    frame(19200, true);    // over it
    frame(12000, true);    // between the two: as before
    frame(11000, true);    // not under 11 ms
    frame(10900, false);   // under it
    frame(14000, false);   // between the two: as before
    frame(15500, true);
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == expected.size());
    for (size_t n = 0; n < expected.size(); ++n) {
        CAPTURE(n);
        CHECK(draws[n].cut == expected[n]);
    }
    const std::string line = s.runs_line();
    CAPTURE(line);
    CHECK(line.find("gxm: runs: 1 meshes hold") == 0);
    CHECK(line.find("; auto: tested in 5 of 8 frames, the vertex job 15.5 ms") != std::string::npos);
}

TEST_CASE("device: draws in a row share a view only while nothing it is made of changes") {
    const Environment mode("JET2_GXM_RUNS", "1");
    const Environment size("JET2_GXM_RUNS_SIZE", "8");
    Harness h;
    RunScene s(h);
    gpu::Geometry* geometry = s.create();
    s.submit(geometry);                               // 0: the square around x = 0
    s.draw.scissor = RECT{0, 0, 200, 544};            // left of it
    s.submit(geometry);                               // 1: nothing
    s.draw.scissor = RECT{0, 0, 960, 544};
    s.submit(geometry);                               // 2: it again
    s.draw.viewport[0] = 900;                         // moved past the right of the target
    s.submit(geometry);                               // 3: nothing
    s.draw.viewport[0] = 0;
    s.submit(geometry);                               // 4
    const float away[4] = {10000, 0, 0, 0};           // other constants in the same block
    std::memcpy(s.constants_v.data() + 368, away, sizeof away);
    s.draw.vertexConstantsGeneration = 8;
    s.submit(geometry);                               // 5: nothing
    h.drain();
    const auto draws = h.render.named("draw");
    REQUIRE(draws.size() == 6);
    for (const size_t n : {0u, 2u, 4u}) {
        CAPTURE(n);
        REQUIRE(draws[n].ranges.size() == 1);
        CHECK(draws[n].ranges[0].count == 384);
    }
    for (const size_t n : {1u, 3u, 5u}) {
        CAPTURE(n);
        CHECK(draws[n].cut);
        CHECK(draws[n].ranges.empty());
    }
}

TEST_CASE("device: the ranges are the same decided inline and on the encode thread") {
    const Environment mode("JET2_GXM_RUNS", "1");
    const Environment size("JET2_GXM_RUNS_SIZE", "8");
    const auto play = [](const char* where) {
        const Environment encode("JET2_GXM_ENCODE", where);
        Harness h;
        RunScene s(h);
        gpu::Geometry* geometry = s.create();
        for (uint32_t i = 0; i < 200; ++i) {
            s.draw.state.cull = i % 3 == 0 ? gpu::CULL_FRONT : i % 3 == 1 ? gpu::CULL_BACK : gpu::CULL_NONE;
            s.submit(geometry);
            if (i % 50 == 49) h.frame();
        }
        h.frame();
        h.drain();
        return in_words(h);
    };
    const std::string inline_calls = play("inline");
    CHECK(inline_calls.find(" cut 0+384") != std::string::npos);
    const std::string thread_calls = play("thread");
    REQUIRE(thread_calls.size() == inline_calls.size());
    CHECK(thread_calls == inline_calls);
}

TEST_CASE("device: the runs of a mesh the scan thread scans are there once it is published") {
    const Environment mode("JET2_GXM_RUNS", "count");
    const Environment size("JET2_GXM_RUNS_SIZE", "8");
    Harness h(1u << 20, JET2_TEST_FOLDER, std::string(), Scans::kByHand);
    RunScene s(h);
    gpu::Geometry* geometry = s.create();
    CHECK(geometry->run_set == nullptr);
    CHECK(h.scan() > 0);
    h.frame();
    h.drain();   // the decisions took the scan's record
    REQUIRE(geometry->run_set != nullptr);
    CHECK(geometry->run_set->count == 32);
    // counted where the decisions took them, and no more once released
    CHECK(s.runs_line().find("1 meshes hold") != std::string::npos);
    h.device->Release(geometry);
    CHECK(s.runs_line().empty());
}
