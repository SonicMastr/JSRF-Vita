// DigestDevice (jet2/port/digest): every call must reach the real device unchanged, and a frame's log line must depend
// on everything the device was handed, by content, and on nothing else (no address, no padding, nothing stale).
#include <doctest.h>

#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "digest_device.h"
#include "fake_device.h"

using jet2::digest::parse_window;
using jet2::digest::Window;

namespace {

// A wrapper over a fake, with the tick the test sets and the lines it logged.
struct Rig {
    FakeDevice* fake = new FakeDevice;  // the wrapper's to delete
    unsigned long tick = 150;
    std::vector<std::string> lines;
    std::unique_ptr<gpu::Device> device;

    explicit Rig(Window window = {100, 200}, unsigned detail_draws = 0) {
        device.reset(jet2::digest::wrap(
            fake, window, [this] { return tick; }, [this](const std::string& line) { lines.push_back(line); },
            detail_draws));
    }

    // Ends the frame and returns its line, or nothing when no line was logged.
    std::string present() {
        const size_t before = lines.size();
        device->Present();
        return lines.size() > before ? lines.back() : std::string();
    }
};

// The sixteen digits after `word` in a frame's line ("hash", "shape", "constants", "vertices").
std::string digits_after(const std::string& line, const char* word) {
    const size_t at = line.find(std::string(" ") + word + " ");
    return at == std::string::npos ? std::string("no ") + word : line.substr(at + std::strlen(word) + 2, 16);
}
std::string hash_of(const std::string& line) { return digits_after(line, "hash"); }

// A draw with every byte zero, as host/device.cpp makes one before it fills it in.
gpu::Draw zeroed_draw() {
    gpu::Draw draw;
    std::memset(&draw, 0, sizeof draw);
    return draw;
}

gpu::TextureDesc target_desc(gpu::Format format) {
    gpu::TextureDesc desc;
    desc.width = 960;
    desc.height = 544;
    desc.format = format;
    desc.target = true;
    return desc;
}

// Everything one frame hands the device, so that a test can change one thing and compare.
struct Scene {
    // the fixed fields of the two draws, and the stride and counts of the first (which draws the kept geometry)
    gpu::Draw draw = zeroed_draw();
    // the stage's texture is one 4x4 BC1 block: a width of 3 takes the same 8 bytes, so only the field differs
    std::vector<uint8_t> texels{1, 2, 3, 4, 5, 6, 7, 8};
    UINT texture_width = 4;
    std::string vertex_source = "vertex", pixel_source = "pixel";
    uint16_t attributes = 1;
    std::vector<float> kept_vertices = std::vector<float>(8, 1.0f);  // two float4 vertices
    std::vector<uint32_t> kept_indices{0, 1, 0};
    UINT kept_stride = 16, kept_vertex_count = 2;
    std::vector<float> sent_vertices = std::vector<float>(8, 2.0f);
    std::vector<uint32_t> sent_indices{1, 0, 1};
    std::vector<float> unused_vertices = std::vector<float>(8, 3.0f);  // behind a kept draw's pointers
    std::vector<uint32_t> unused_indices{1, 1, 1};
    std::vector<uint8_t> vertex_constants{1, 2, 3, 4}, pixel_constants{5, 6, 7, 8};
    int colour_target = 0, depth_target = 0, bound_texture = 0;
    float clear_rgba[4] = {0, 0.25f, 0, 1};
    RECT clear_rect{0, 0, 8, 8};
    UINT clear_rect_count = 1;
    int cleared_depth = 0;
    bool clear_depth = true, clear_stencil = false;
    float clear_z = 1;
    uint8_t clear_stencil_value = 0;
    int copy_target = 0, copy_source = 0;
    UINT end_width = 960, end_height = 544;

    Scene() {
        draw.viewport[2] = 960;
        draw.viewport[3] = 544;
        draw.scissor = {0, 0, 960, 544};
        draw.stride = 16;
        draw.vertexCount = 2;
        draw.indexCount = 3;
    }
};

// Makes the scene's objects, draws one frame of them and returns its line.
std::string play(const Scene& s, Rig& rig) {
    gpu::Device& device = *rig.device;
    gpu::Texture* colours[2];
    gpu::Texture* depths[2];
    for (gpu::Texture*& colour : colours) colour = device.CreateTexture(target_desc(gpu::FORMAT_BGRA8), nullptr);
    for (gpu::Texture*& depth : depths) depth = device.CreateTexture(target_desc(gpu::FORMAT_DEPTH), nullptr);

    gpu::TextureDesc desc;
    desc.width = s.texture_width;
    desc.height = 4;
    desc.format = gpu::FORMAT_BC1;
    const std::vector<uint8_t> other_texels(8, 9);
    const gpu::SubData data{s.texels.data(), 8, 8}, other_data{other_texels.data(), 8, 8};
    gpu::Texture* textures[2] = {device.CreateTexture(desc, &data), device.CreateTexture(desc, &other_data)};

    gpu::Shader* vertex = device.CreateShader(gpu::STAGE_VERTEX, s.vertex_source, s.attributes);
    gpu::Shader* pixel = device.CreateShader(gpu::STAGE_PIXEL, s.pixel_source, 0);
    gpu::Geometry* geometry =
        device.CreateGeometry(s.kept_vertices.data(), s.kept_stride, s.kept_vertex_count, s.kept_indices.data(),
                              static_cast<UINT>(s.kept_indices.size()));

    gpu::Draw draw = s.draw;
    draw.colour = colours[s.colour_target];
    draw.depth = depths[s.depth_target];
    draw.textures[0] = textures[s.bound_texture];
    draw.vertexShader = vertex;
    draw.pixelShader = pixel;
    draw.vertexConstants = s.vertex_constants.data();
    draw.vertexConstantBytes = static_cast<UINT>(s.vertex_constants.size());
    draw.pixelConstants = s.pixel_constants.data();
    draw.pixelConstantBytes = static_cast<UINT>(s.pixel_constants.size());
    draw.geometry = geometry;
    draw.vertices = s.unused_vertices.data();
    draw.indices = s.unused_indices.data();
    device.Submit(draw);

    // the same state with the vertices and indices sent along
    draw.geometry = nullptr;
    draw.vertices = s.sent_vertices.data();
    draw.stride = 16;
    draw.vertexCount = static_cast<UINT>(s.sent_vertices.size() / 4);
    draw.indices = s.sent_indices.data();
    draw.indexCount = static_cast<UINT>(s.sent_indices.size());
    device.Submit(draw);

    device.ClearColour(colours[0], s.clear_rgba, &s.clear_rect, s.clear_rect_count);
    device.ClearDepth(depths[s.cleared_depth], s.clear_depth, s.clear_stencil, s.clear_z, s.clear_stencil_value);
    device.Copy(colours[s.copy_target], textures[s.copy_source]);
    device.EndFrame(colours[0], s.end_width, s.end_height);
    return rig.present();
}

std::string line_of(const Scene& scene) {
    Rig rig;
    return play(scene, rig);
}

// The line of a frame with one draw that samples this texture.
std::string line_with_texture(const gpu::TextureDesc& desc, const gpu::SubData* initial) {
    Rig rig;
    gpu::Draw draw = zeroed_draw();
    draw.textures[0] = rig.device->CreateTexture(desc, initial);
    rig.device->Submit(draw);
    return rig.present();
}

}  // namespace

TEST_CASE("every call reaches the inner device with its arguments, and returns what it returned") {
    bool deleted = false;
    Rig rig;
    rig.fake->deleted = &deleted;
    gpu::Device& device = *rig.device;
    const uint8_t texel[4] = {1, 2, 3, 4};
    const gpu::SubData data{texel, 4, 4};
    const gpu::TextureDesc desc;
    const float vertices[4] = {1, 2, 3, 4};
    const uint32_t indices[3] = {0, 0, 0};
    const float rgba[4] = {0.25f, 0.5f, 0.75f, 1};
    const RECT rect{1, 2, 3, 4};
    const gpu::Draw draw = zeroed_draw();

    CHECK(std::string(device.Name()) == "fake");
    gpu::Texture* texture = device.CreateTexture(desc, &data);
    CHECK(texture == rig.fake->last_texture);
    gpu::Texture* target = device.CreateTexture(desc, nullptr);
    CHECK(target == rig.fake->last_texture);
    device.ClearColour(target, rgba, &rect, 1);
    device.ClearDepth(target, true, false, 0.5f, 9);
    device.Copy(target, texture);
    std::vector<uint8_t> pixels;
    UINT width = 0, height = 0;
    CHECK(device.Read(target, pixels, width, height));
    CHECK(pixels == std::vector<uint8_t>{1, 2, 3, 4});
    CHECK(width == 1);
    CHECK(height == 1);
    gpu::Shader* shader = device.CreateShader(gpu::STAGE_PIXEL, "source", 3);
    CHECK(shader == rig.fake->last_shader);
    CHECK(device.ShaderCached(gpu::STAGE_VERTEX, "other"));
    gpu::Geometry* geometry = device.CreateGeometry(vertices, 16, 1, indices, 3);
    CHECK(geometry == rig.fake->last_geometry);
    device.Submit(draw);
    CHECK(device.Samples(8) == 4);
    CHECK(device.SetHdr(true));
    device.SetHdrMetadata(1000, 400);
    device.EndFrame(target, 640, 480);
    device.Present();
    device.SetVSync(true);
    device.Resize(960, 544);
    device.Release(geometry);
    device.Release(texture);

    const std::vector<std::string> expected = {
        "Name",
        call_text("CreateTexture 1x1 initial %p", &data),
        call_text("CreateTexture 1x1 initial %p", static_cast<const gpu::SubData*>(nullptr)),
        call_text("ClearColour %p 0.25 0.5 0.75 1 rects %p count 1", target, &rect),
        call_text("ClearDepth %p 1 0 0.5 9", target),
        call_text("Copy %p %p", target, texture),
        call_text("Read %p", target),
        "CreateShader 1 source 3",
        "ShaderCached 0 other",
        call_text("CreateGeometry %p 16 1 %p 3", vertices, indices),
        call_text("Submit %p", &draw),
        "Samples 8",
        "SetHdr 1",
        "SetHdrMetadata 1000 400",
        call_text("EndFrame %p 640 480", target),
        "Present",
        "SetVSync 1",
        "Resize 960 544",
        call_text("Release geometry %p", geometry),
        call_text("Release texture %p", texture),
    };
    CHECK(rig.fake->calls == expected);

    CHECK_FALSE(deleted);
    rig.device.reset();
    CHECK(deleted);
}

TEST_CASE("equal frames give equal lines, wherever their objects lie") {
    Rig first, second;
    gpu::Texture* in_first = first.device->CreateTexture(target_desc(gpu::FORMAT_BGRA8), nullptr);
    gpu::Texture* in_second = second.device->CreateTexture(target_desc(gpu::FORMAT_BGRA8), nullptr);
    REQUIRE(in_first != in_second);  // two live fakes: their objects are at different addresses

    const std::string line = play(Scene{}, first);
    CHECK(line.rfind("digest tick 150 frame 1 draws 2 hash ", 0) == 0);
    // the second rig has made a target more, as the first has: the same creates in the same order
    CHECK(play(Scene{}, second) == line);
}

TEST_CASE("a line names the tick, the frame and the draws") {
    Rig rig({0, 5000});
    rig.tick = 2500;
    rig.present();
    const gpu::Draw draw = zeroed_draw();
    for (int i = 0; i < 3; i++) rig.device->Submit(draw);
    const std::string line = rig.present();

    const std::string start = "digest tick 2500 frame 2 draws 3 hash ";
    CHECK(line.rfind(start, 0) == 0);
    const std::string hash = hash_of(line);
    CHECK(hash.find_first_not_of("0123456789abcdef") == std::string::npos);
    CHECK(line == start + hash + " shape " + digits_after(line, "shape") + " constants " +
                      digits_after(line, "constants") + " vertices " + digits_after(line, "vertices"));
}

TEST_CASE("a line's three parts: each changes with its own fields alone") {
    const std::string unchanged = line_of(Scene{});
    const auto parts_changed = [&](const std::function<void(Scene&)>& change) {
        Scene scene;
        change(scene);
        const std::string line = line_of(scene);
        CHECK(hash_of(line) != hash_of(unchanged));
        std::string changed;
        for (const char* part : {"shape", "constants", "vertices"})
            if (digits_after(line, part) != digits_after(unchanged, part)) changed += std::string(part) + " ";
        return changed;
    };
    CHECK(parts_changed([](Scene& s) { s.draw.state.cull = gpu::CULL_BACK; }) == "shape ");
    CHECK(parts_changed([](Scene& s) { s.bound_texture = 1; }) == "shape ");
    CHECK(parts_changed([](Scene& s) { s.kept_vertices[7] = 9; }) == "shape ");   // a kept geometry is an object
    CHECK(parts_changed([](Scene& s) { s.clear_rgba[2] = 0.5f; }) == "shape ");
    CHECK(parts_changed([](Scene& s) { s.vertex_constants[3] ^= 1; }) == "constants ");
    CHECK(parts_changed([](Scene& s) { s.pixel_constants[0] ^= 1; }) == "constants ");
    CHECK(parts_changed([](Scene& s) { s.sent_vertices[6] = 3; }) == "vertices ");
    CHECK(parts_changed([](Scene& s) { s.sent_indices[1] = 1; }) == "vertices ");
    // a size is the draw's shape, and the bytes that went with it its constants
    CHECK(parts_changed([](Scene& s) { s.vertex_constants.pop_back(); }) == "shape constants ");
}

TEST_CASE("each frame starts its hash and its draw count afresh") {
    Rig rig;
    const gpu::Draw draw = zeroed_draw();
    rig.device->Submit(draw);
    const std::string first = rig.present();
    rig.device->Submit(draw);
    const std::string second = rig.present();
    CHECK(first.rfind("digest tick 150 frame 1 draws 1 hash ", 0) == 0);
    CHECK(second.rfind("digest tick 150 frame 2 draws 1 hash " + hash_of(first) + " shape ", 0) == 0);
    CHECK(second.substr(second.find(" hash ")) == first.substr(first.find(" hash ")));
}

// A draw with these vertex and pixel constants, sent (no kept geometry) with three indices.
void submit_with_constants(gpu::Device& device, const std::vector<uint8_t>& vertex, const std::vector<uint8_t>& pixel) {
    static const float vertices[8] = {};
    static const uint32_t indices[3] = {0, 1, 0};
    gpu::Draw draw = zeroed_draw();
    draw.vertexConstants = vertex.data();
    draw.vertexConstantBytes = static_cast<UINT>(vertex.size());
    draw.pixelConstants = pixel.data();
    draw.pixelConstantBytes = static_cast<UINT>(pixel.size());
    draw.vertices = vertices;
    draw.stride = 16;
    draw.vertexCount = 2;
    draw.indices = indices;
    draw.indexCount = 3;
    device.Submit(draw);
}

// The lines of `rig` that begin "digest detail".
std::vector<std::string> detail_lines(const Rig& rig) {
    std::vector<std::string> found;
    for (const std::string& line : rig.lines)
        if (line.rfind("digest detail ", 0) == 0) found.push_back(line);
    return found;
}

// What follows `word` in a detail line, up to the next space.
std::string word_after(const std::string& line, const char* word) {
    const size_t at = line.find(std::string(" ") + word + " ");
    if (at == std::string::npos) return std::string("no ") + word;
    const size_t from = at + std::strlen(word) + 2;
    return line.substr(from, line.find(' ', from) - from);
}

TEST_CASE("detail: the first frame with enough draws is logged draw by draw, eight lines a frame, and only once") {
    Rig rig({100, 200}, 3);
    const std::vector<uint8_t> constants(32, 1), none;
    for (int i = 0; i < 2; i++) submit_with_constants(*rig.device, constants, none);
    rig.present();
    CHECK(detail_lines(rig).empty());   // two draws are not three

    for (int i = 0; i < 10; i++) submit_with_constants(*rig.device, constants, none);
    rig.present();
    REQUIRE(detail_lines(rig).size() == 8);
    CHECK(detail_lines(rig)[0].rfind("digest detail frame 2 draw 0 indices 3 shape ", 0) == 0);
    CHECK(detail_lines(rig)[7].rfind("digest detail frame 2 draw 7 indices 3 shape ", 0) == 0);

    // the rest with the next frame, whatever that frame draws; a later frame with enough draws is not logged again
    for (int i = 0; i < 5; i++) submit_with_constants(*rig.device, constants, none);
    rig.present();
    REQUIRE(detail_lines(rig).size() == 10);
    CHECK(detail_lines(rig)[9].rfind("digest detail frame 2 draw 9 indices 3 shape ", 0) == 0);
    rig.present();
    CHECK(detail_lines(rig).size() == 10);
}

TEST_CASE("detail: a draw's constants are two digits a register of sixteen bytes") {
    const auto line_with = [](const std::vector<uint8_t>& vertex, const std::vector<uint8_t>& pixel) {
        Rig rig({100, 200}, 1);
        submit_with_constants(*rig.device, vertex, pixel);
        rig.present();
        REQUIRE(detail_lines(rig).size() == 1);
        return detail_lines(rig)[0];
    };
    std::vector<uint8_t> vertex(48, 1), pixel(20, 2);   // three registers; one and a part of one
    const std::string unchanged = line_with(vertex, pixel);
    CHECK(word_after(unchanged, "vertex").size() == 6);
    CHECK(word_after(unchanged, "pixel").size() == 4);
    CHECK(unchanged == "digest detail frame 1 draw 0 indices 3 shape " + word_after(unchanged, "shape") + " setup " +
                           word_after(unchanged, "setup") + " vertices " +
                           word_after(unchanged, "vertices") + " pixel " + word_after(unchanged, "pixel") + " vertex " +
                           word_after(unchanged, "vertex"));

    vertex[20] ^= 0x40;   // in the second register
    const std::string changed = line_with(vertex, pixel);
    CHECK(word_after(changed, "vertex").substr(0, 2) == word_after(unchanged, "vertex").substr(0, 2));
    CHECK(word_after(changed, "vertex").substr(2, 2) != word_after(unchanged, "vertex").substr(2, 2));
    CHECK(word_after(changed, "vertex").substr(4, 2) == word_after(unchanged, "vertex").substr(4, 2));
    CHECK(word_after(changed, "pixel") == word_after(unchanged, "pixel"));
    CHECK(word_after(changed, "shape") == word_after(unchanged, "shape"));

    // no constants at all: a dash, so that the line keeps its words
    CHECK(word_after(line_with({}, {}), "vertex") == "-");
    CHECK(word_after(line_with({}, {}), "pixel") == "-");
}

TEST_CASE("detail: the setup is what draws share that differ only in their triangles") {
    Rig rig({100, 200}, 1);
    const uint8_t constants[32] = {};
    const float vertices[8] = {};
    const uint32_t indices[6] = {0, 1, 0, 1, 0, 1};
    const auto submit = [&](UINT index_count, uint8_t stencil, UINT constant_bytes) {
        gpu::Draw draw = zeroed_draw();
        draw.vertexConstants = constants;
        draw.vertexConstantBytes = constant_bytes;
        draw.vertices = vertices;
        draw.stride = 16;
        draw.vertexCount = 2;
        draw.indices = indices;
        draw.indexCount = index_count;
        draw.stencilRef = stencil;
        rig.device->Submit(draw);
    };
    submit(3, 0, 32);
    submit(6, 0, 16);
    submit(3, 1, 32);
    rig.present();
    REQUIRE(detail_lines(rig).size() == 3);
    const auto setup = [&](int line) { return word_after(detail_lines(rig)[line], "setup"); };
    CHECK(setup(0).size() == 16);
    CHECK(setup(1) == setup(0));
    CHECK(setup(2) != setup(0));
}

TEST_CASE("outside the window nothing is logged, and both its ends are inside it") {
    Rig rig({100, 200});
    for (const unsigned long tick : {99ul, 100ul, 200ul, 201ul}) {
        rig.tick = tick;
        rig.present();
    }
    REQUIRE(rig.lines.size() == 2);
    CHECK(rig.lines[0].rfind("digest tick 100 frame 2 draws 0 hash ", 0) == 0);
    CHECK(rig.lines[1].rfind("digest tick 200 frame 3 draws 0 hash ", 0) == 0);
}

TEST_CASE("every field handed to the device changes the frame's hash") {
    const std::vector<std::pair<const char*, std::function<void(Scene&)>>> changes = {
        {"a texel of a texture", [](Scene& s) { s.texels[5] ^= 1; }},
        {"a texture's width", [](Scene& s) { s.texture_width = 3; }},
        {"the vertex shader's source", [](Scene& s) { s.vertex_source = "vertex 2"; }},
        {"the pixel shader's source", [](Scene& s) { s.pixel_source = "pixel 2"; }},
        {"a shader's attributes", [](Scene& s) { s.attributes = 3; }},
        {"a vertex of a kept geometry", [](Scene& s) { s.kept_vertices[7] = 9; }},
        {"an index of a kept geometry", [](Scene& s) { s.kept_indices[2] = 1; }},
        {"a kept geometry's stride and count, same bytes",
         [](Scene& s) {
             s.kept_stride = 32;
             s.kept_vertex_count = 1;
         }},
        {"a state byte", [](Scene& s) { s.draw.state.cull = gpu::CULL_BACK; }},
        {"the depth bias", [](Scene& s) { s.draw.state.depthBias = 1; }},
        {"a sampler byte of a stage with a texture", [](Scene& s) { s.draw.samplers[0].magLinear = 1; }},
        {"the viewport", [](Scene& s) { s.draw.viewport[2] = 480; }},
        {"the scissor", [](Scene& s) { s.draw.scissor.right = 10; }},
        {"the blend factor", [](Scene& s) { s.draw.blendFactor[3] = 0.5f; }},
        {"the stencil reference", [](Scene& s) { s.draw.stencilRef = 7; }},
        {"a vertex constant byte", [](Scene& s) { s.vertex_constants[3] ^= 1; }},
        {"the vertex constants' size", [](Scene& s) { s.vertex_constants.pop_back(); }},
        {"a pixel constant byte", [](Scene& s) { s.pixel_constants[0] ^= 1; }},
        {"the pixel constants' size", [](Scene& s) { s.pixel_constants.pop_back(); }},
        {"a sent vertex", [](Scene& s) { s.sent_vertices[6] = 3; }},
        {"a sent index", [](Scene& s) { s.sent_indices[1] = 1; }},
        {"a draw's stride", [](Scene& s) { s.draw.stride = 32; }},
        {"a draw's vertex count", [](Scene& s) { s.draw.vertexCount = 1; }},
        {"a draw's index count", [](Scene& s) { s.draw.indexCount = 2; }},
        {"the colour target drawn to", [](Scene& s) { s.colour_target = 1; }},
        {"the depth target drawn to", [](Scene& s) { s.depth_target = 1; }},
        {"the texture of a stage", [](Scene& s) { s.bound_texture = 1; }},
        {"a clear colour", [](Scene& s) { s.clear_rgba[2] = 0.5f; }},
        {"a clear rectangle", [](Scene& s) { s.clear_rect.bottom = 3; }},
        {"the number of clear rectangles", [](Scene& s) { s.clear_rect_count = 0; }},
        {"the depth target cleared", [](Scene& s) { s.cleared_depth = 1; }},
        {"whether depth is cleared", [](Scene& s) { s.clear_depth = false; }},
        {"whether stencil is cleared", [](Scene& s) { s.clear_stencil = true; }},
        {"the clear depth", [](Scene& s) { s.clear_z = 0.5f; }},
        {"the clear stencil value", [](Scene& s) { s.clear_stencil_value = 1; }},
        {"which texture a copy reads", [](Scene& s) { s.copy_source = 1; }},
        {"which texture a copy writes", [](Scene& s) { s.copy_target = 1; }},
        {"the width of the picture shown", [](Scene& s) { s.end_width = 640; }},
        {"the height of the picture shown", [](Scene& s) { s.end_height = 480; }},
    };
    const std::string start = "digest tick 150 frame 1 draws 2 hash ";
    const std::string unchanged = line_of(Scene{});
    REQUIRE(unchanged.rfind(start, 0) == 0);
    CHECK(line_of(Scene{}) == unchanged);

    for (const auto& [what, change] : changes) {
        CAPTURE(what);
        Scene scene;
        change(scene);
        const std::string line = line_of(scene);
        CHECK(line.rfind(start, 0) == 0);  // the same tick, frame and draws: the hash is what differs
        CHECK(line != unchanged);
    }
}

TEST_CASE("a sampler of a stage with no texture is not hashed") {
    Scene scene;
    scene.draw.samplers[1].minLinear = 1;  // left over from an earlier draw, as gpu.h allows
    CHECK(line_of(scene) == line_of(Scene{}));
}

TEST_CASE("a kept draw's vertex and index pointers are not read") {
    Scene scene;
    scene.unused_vertices[0] = 100;
    scene.unused_indices[0] = 0;
    CHECK(line_of(scene) == line_of(Scene{}));
}

TEST_CASE("the order of the calls matters") {
    gpu::Draw near = zeroed_draw(), far = zeroed_draw();
    far.stencilRef = 1;
    const float black[4] = {0, 0, 0, 1};

    Rig near_first, far_first, clear_first, draw_first;
    near_first.device->Submit(near);
    near_first.device->Submit(far);
    far_first.device->Submit(far);
    far_first.device->Submit(near);
    CHECK(near_first.present() != far_first.present());

    clear_first.device->ClearColour(nullptr, black, nullptr, 0);
    clear_first.device->Submit(near);
    draw_first.device->Submit(near);
    draw_first.device->ClearColour(nullptr, black, nullptr, 0);
    CHECK(clear_first.present() != draw_first.present());
}

TEST_CASE("a null create is passed on and not kept") {
    const float vertices[4] = {1, 2, 3, 4};
    const uint32_t indices[1] = {0};
    Rig failing;
    failing.fake->fail_next_create = true;
    CHECK(failing.device->CreateTexture(target_desc(gpu::FORMAT_BGRA8), nullptr) == nullptr);
    failing.fake->fail_next_create = true;
    CHECK(failing.device->CreateShader(gpu::STAGE_PIXEL, "pixel", 0) == nullptr);
    failing.fake->fail_next_create = true;
    CHECK(failing.device->CreateGeometry(vertices, 16, 1, indices, 1) == nullptr);

    // the draw after them hashes as one of a device that never had a failure: the failed target was not counted
    Rig plain;
    for (Rig* rig : {&failing, &plain}) {
        gpu::Draw draw = zeroed_draw();
        draw.colour = rig->device->CreateTexture(target_desc(gpu::FORMAT_BGRA8), nullptr);
        rig->device->Submit(draw);
    }
    CHECK(failing.present() == plain.present());
}

TEST_CASE("a released object's id is forgotten") {
    const uint8_t first_texel[4] = {1, 2, 3, 4}, second_texel[4] = {5, 6, 7, 8};
    const gpu::SubData first_data{first_texel, 4, 4}, second_data{second_texel, 4, 4};
    const float first_vertex[4] = {1, 2, 3, 4}, second_vertex[4] = {5, 6, 7, 8};
    const uint32_t index[1] = {0};
    const gpu::TextureDesc desc;  // one BGRA texel

    // the line of one draw of a texture and a geometry
    const auto draw_line = [](Rig& rig, gpu::Texture* texture, gpu::Geometry* geometry) {
        gpu::Draw draw = zeroed_draw();
        draw.textures[0] = texture;
        draw.geometry = geometry;
        rig.device->Submit(draw);
        return rig.present();
    };

    // made, released, and other content made at the same address: the draw hashes as the new content
    Rig reused;
    gpu::Texture* old_texture = reused.device->CreateTexture(desc, &first_data);
    gpu::Geometry* old_geometry = reused.device->CreateGeometry(first_vertex, 16, 1, index, 1);
    reused.device->Release(old_texture);
    reused.device->Release(old_geometry);
    gpu::Texture* texture = reused.device->CreateTexture(desc, &second_data);
    gpu::Geometry* geometry = reused.device->CreateGeometry(second_vertex, 16, 1, index, 1);
    REQUIRE(texture == old_texture);
    REQUIRE(geometry == old_geometry);
    Rig fresh;
    CHECK(draw_line(reused, texture, geometry) == draw_line(fresh, fresh.device->CreateTexture(desc, &second_data),
                                                            fresh.device->CreateGeometry(second_vertex, 16, 1, index, 1)));

    // released and not made again: the address hashes as one the wrapper never saw, whatever the address is
    gpu::Texture foreign_texture{0};
    gpu::Geometry foreign_geometry{0};
    Rig stale, foreign;
    gpu::Texture* released_texture = stale.device->CreateTexture(desc, &first_data);
    gpu::Geometry* released_geometry = stale.device->CreateGeometry(first_vertex, 16, 1, index, 1);
    stale.device->Release(released_texture);
    stale.device->Release(released_geometry);
    CHECK(draw_line(stale, released_texture, released_geometry) ==
          draw_line(foreign, &foreign_texture, &foreign_geometry));

    // no object (id 0) is not an unknown one (id 1); a geometry alone, as a texture would bring its sampler with it
    Rig none, unknown;
    CHECK(draw_line(none, nullptr, nullptr) != draw_line(unknown, nullptr, &foreign_geometry));
}

TEST_CASE("a texture's id is its texels, not the padding of its rows and slices") {
    // a 4x4x2 volume of two levels, its rows and slices further apart than their texels need
    gpu::TextureDesc volume;
    volume.width = 4;
    volume.height = 4;
    volume.depth = 2;
    volume.levels = 2;
    volume.kind = gpu::KIND_3D;
    std::vector<uint8_t> large(2 * 88, 0), small(48, 0);  // level 0: rows of 16 in 20, slices of 80 in 88
    const gpu::SubData data[2] = {{large.data(), 20, 88}, {small.data(), 12, 24}};
    const std::string plain = line_with_texture(volume, data);

    large[16] = 1;  // after the first row
    large[80] = 1;  // after the first slice's rows
    small[8] = 1;
    CHECK(line_with_texture(volume, data) == plain);

    large[88 + 3 * 20 + 15] = 1;  // the last byte of level 0: second slice, last row
    CHECK(line_with_texture(volume, data) != plain);
    large[88 + 3 * 20 + 15] = 0;
    small[12 + 7] = 1;  // the last byte of level 1
    CHECK(line_with_texture(volume, data) != plain);
}

TEST_CASE("a cube map's every face is hashed") {
    gpu::TextureDesc cube;
    cube.width = 2;
    cube.height = 2;
    cube.kind = gpu::KIND_CUBE;
    std::vector<uint8_t> texels(6 * 16, 0);
    std::vector<gpu::SubData> faces;
    for (int face = 0; face < 6; face++) faces.push_back({texels.data() + face * 16, 8, 16});
    const std::string plain = line_with_texture(cube, faces.data());

    texels.back() = 1;
    CHECK(line_with_texture(cube, faces.data()) != plain);
}

TEST_CASE("parse_window") {
    Window window;
    REQUIRE(parse_window("2400-3400", window));
    CHECK(window.first == 2400);
    CHECK(window.last == 3400);
    CHECK(parse_window("7-7", window));

    for (const char* bad : {"", "abc", "5", "9-3", "1-", "-5", " 1-2", "1-2x", "1--2", "1-+2",
                            "1-99999999999999999999"}) {
        CAPTURE(bad);
        CHECK_FALSE(parse_window(bad, window));
    }
    CHECK(window.first == 7);  // left alone by a text that does not parse
    CHECK(window.last == 7);
}
