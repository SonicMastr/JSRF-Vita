// Every record type through Recorder -> Ring -> Player -> a Sink, compared field by field with what went in.
#include <algorithm>
#include <array>
#include <memory>
#include <numeric>
#include <thread>
#include <vector>

#include "doctest.h"
#include "fakes.h"
#include "ring_test_support.h"

using namespace ring_test;

namespace {

// Bytes that differ everywhere, from a seed.
std::vector<uint8_t> pattern(size_t bytes, uint8_t seed) {
    std::vector<uint8_t> out(bytes);
    for (size_t i = 0; i < bytes; i++) out[i] = static_cast<uint8_t>(seed + i * 7 + (i >> 8));
    return out;
}

template <class T>
bool same_bytes(const T& a, const T& b) {
    return std::memcmp(&a, &b, sizeof a) == 0;
}

gpu::Texture g_textures[8] = {{0}, {1}, {2}, {3}, {4}, {5}, {6}, {7}};
gpu::Shader g_shaders[2] = {{0}, {1}};
gpu::Geometry g_geometry{9};

// A draw with every field set to something of its own, and the memory its pointers name.
struct SampleDraw {
    SampleDraw() {
        std::memset(&draw, 0, sizeof draw);
        draw.colour = &g_textures[0];
        draw.depth = &g_textures[1];
        draw.textures[0] = &g_textures[2];
        draw.textures[2] = &g_textures[3];
        draw.textures[3] = &g_textures[4];
        for (int stage = 0; stage < 4; stage++) {
            const auto bytes = pattern(sizeof(gpu::Sampler), static_cast<uint8_t>(40 * stage + 1));
            std::memcpy(&draw.samplers[stage], bytes.data(), bytes.size());
        }
        const float viewport[4] = {1, 2, 960, 544};
        std::memcpy(draw.viewport, viewport, sizeof viewport);
        draw.scissor = RECT{3, 5, 700, 500};
        draw.vertexShader = &g_shaders[0];
        draw.pixelShader = &g_shaders[1];
        const auto state = pattern(sizeof(gpu::State), 9);
        std::memcpy(&draw.state, state.data(), state.size());
        draw.state.topology = gpu::TOPOLOGY_TRIANGLES;
        const float factor[4] = {0.25f, 0.5f, 0.75f, 1.0f};
        std::memcpy(draw.blendFactor, factor, sizeof factor);
        draw.stencilRef = 0x7B;
        constants_v = pattern(336, 11);
        constants_p = pattern(528, 22);
        draw.vertexConstants = constants_v.data();
        draw.vertexConstantBytes = static_cast<UINT>(constants_v.size());
        draw.pixelConstants = constants_p.data();
        draw.pixelConstantBytes = static_cast<UINT>(constants_p.size());
        vertices.resize(4 * 8);
        std::iota(vertices.begin(), vertices.end(), 1.0f);
        draw.vertices = vertices.data();
        draw.stride = 32;
        draw.vertexCount = 4;
        indices = {0, 1, 2, 2, 1, 3};
        draw.indices = indices.data();
        draw.indexCount = 6;
    }
    gpu::Draw draw;
    std::vector<uint8_t> constants_v, constants_p;
    std::vector<float> vertices;
    std::vector<uint32_t> indices;
};

}  // namespace

// The render thread is to see a draw at once; other records wait for their group (spec M30-D17).
TEST_CASE("records: a draw is published as soon as it is recorded, with what was recorded before it") {
    const SwitchOff one_by_one("JET2_M33_GXM_PUBLISH");
    Path path;
    path.recorder.clear_depth(&g_textures[0], true, false, 1.0f, 0);
    CHECK_FALSE(path.player.step());
    SampleDraw sample;
    path.recorder.submit(sample.draw);
    CHECK(path.player.step());
    CHECK(path.player.step());
    CHECK_FALSE(path.player.step());
    CHECK(path.sink.ops() == std::vector<std::string>{"clear_depth", "draw"});
}

// Published in groups, the render thread still sees at once the draw of a new target, which is what ends the scene before
// it, and everything before that draw; a later draw of the scene waits for its group.
TEST_CASE("records: draws are published in groups, a new target's at once") {
    Path path;
    SampleDraw sample;
    path.recorder.submit(sample.draw);   // the first of a scene
    CHECK(path.player.step());
    path.recorder.submit(sample.draw);
    CHECK_FALSE(path.player.step());
    sample.draw.colour = &g_textures[7];
    path.recorder.submit(sample.draw);   // a new target: with the one before
    CHECK(path.player.step());
    CHECK(path.player.step());
    path.recorder.submit(sample.draw);
    path.recorder.copy(&g_textures[6], &g_textures[7]);
    CHECK_FALSE(path.player.step());
    sample.draw.depth = &g_textures[3];
    path.recorder.submit(sample.draw);   // a new depth target
    for (int i = 0; i < 3; i++) CHECK(path.player.step());
    CHECK_FALSE(path.player.step());
    for (int i = 0; i < 7; i++) path.recorder.submit(sample.draw);
    CHECK_FALSE(path.player.step());
    path.recorder.submit(sample.draw);   // the eighth of the group
    for (int i = 0; i < 8; i++) CHECK(path.player.step());
    path.recorder.submit(sample.draw);
    path.recorder.end_frame(&g_textures[7], 960, 544);
    CHECK(path.player.step());
}

// What a draw has the same as the draw before is left out of its record; the player keeps it.
TEST_CASE("records: a record leaves out what the draw before left, and the sink gets every draw whole") {
    for (const bool as_before : {true, false}) {
        CAPTURE(as_before);
        std::unique_ptr<SwitchOff> whole;
        if (!as_before) whole = std::make_unique<SwitchOff>("JET2_M33_GXM_RECORD");
        Path path;
        SampleDraw sample;
        sample.draw.geometry = &g_geometry;
        sample.draw.vertices = nullptr;
        sample.draw.indices = nullptr;
        jet2::gxm::DrawInfo info(sample.draw);
        info.vertex_generation = 1;
        info.pixel_generation = 1;
        std::vector<gpu::Draw> asked;
        std::vector<uint64_t> bytes;
        uint64_t before = 0;
        const auto submit = [&] {
            gpu::Draw d = sample.draw;
            for (int i = 0; i < 4; i++) info.textures[i] = d.textures[i];
            for (int i = 0; i < 4; i++) info.samplers[i] = &d.samplers[i];
            CHECK(path.recorder.submit(d, info));
            asked.push_back(d);
            const uint64_t now = path.recorder.stats().draw_record_bytes;
            bytes.push_back(now - before);
            before = now;
        };
        submit();   // whole
        submit();   // nothing new
        sample.draw.colour = &g_textures[6];
        submit();
        sample.draw.depth = nullptr;
        submit();
        sample.draw.viewport[2] = 100;
        submit();
        sample.draw.scissor.right = 99;
        submit();
        sample.draw.state.stencilFunc ^= 1;
        submit();
        sample.draw.blendFactor[3] = 2;
        submit();
        sample.draw.samplers[2].lodBias = 3;
        submit();
        sample.draw.textures[0] = &g_textures[7];   // another texture, the same sampler
        submit();
        sample.draw.textures[2] = nullptr;
        submit();
        sample.draw.samplers[2].lodBias = 4;        // of a stage without a texture: not looked at
        submit();
        sample.draw.textures[2] = &g_textures[5];   // the stage's sampler is the last one sent
        sample.draw.samplers[2].lodBias = 3;
        submit();
        sample.draw.textures[1] = &g_textures[5];   // a stage's first sampler
        submit();
        path.recorder.present();   // the player keeps them past the frame
        path.play();
        submit();
        path.play();
        REQUIRE(path.sink.draws.size() == asked.size());
        for (size_t n = 0; n < asked.size(); n++) {
            CAPTURE(n);
            const CapturedDraw& got = path.sink.draws[n];
            const gpu::Draw& want = asked[n];
            CHECK(got.colour == want.colour);
            CHECK(got.depth == want.depth);
            CHECK(std::memcmp(got.viewport, want.viewport, 16) == 0);
            CHECK(same_bytes(got.scissor, want.scissor));
            CHECK(same_bytes(got.state, want.state));
            CHECK(std::memcmp(got.blend_factor, want.blendFactor, 16) == 0);
            for (int i = 0; i < 4; i++) {
                CHECK(got.textures[i] == want.textures[i]);
                if (want.textures[i]) CHECK(same_bytes(got.samplers[i], want.samplers[i]));
            }
        }
        const uint64_t head = sizeof(jet2::gxm::DrawRecord), pointer = sizeof(void*);
        const uint64_t plain = head + 3 * pointer;
        if (as_before) {
            CHECK(bytes[1] == plain);
            CHECK(bytes[2] == plain + 2 * pointer);
            CHECK(bytes[4] == plain + sizeof(jet2::gxm::DrawView));
            CHECK(bytes[6] == plain + sizeof(gpu::State));
            CHECK(bytes[7] == plain + 16);
            CHECK(bytes[8] == plain + sizeof(gpu::Sampler));
            CHECK(bytes[9] == plain);
            CHECK(bytes[11] == plain - pointer);
            CHECK(bytes[12] == plain);
            CHECK(bytes[13] == plain + pointer + sizeof(gpu::Sampler));
            CHECK(bytes[14] == plain + pointer);
        } else {
            CHECK(bytes[1] == bytes[0]);
        }
    }
}

// M49 (JET2_M49_RECORD): a part whose generation the record writer has seen is not compared again.
TEST_CASE("records: a part of the generation sent last is not compared; with the switch off it is") {
    for (const bool quick : {true, false}) {
        CAPTURE(quick);
        std::unique_ptr<SwitchOff> off;
        if (!quick) off = std::make_unique<SwitchOff>("JET2_M49_RECORD");
        Path path;
        SampleDraw sample;
        sample.draw.geometry = &g_geometry;
        jet2::gxm::DrawInfo info(sample.draw);
        info.view_generation = 1;
        info.state_generation = 2;
        for (int i = 0; i < 4; i++) info.sampler_generation[i] = 3 + i;
        const gpu::Draw first = sample.draw;
        path.recorder.submit(sample.draw, info);
        // changed bytes under the same generations: a broken promise, which only the comparison sees
        sample.draw.viewport[2] = 100;
        sample.draw.state.stencilFunc ^= 1;
        sample.draw.blendFactor[3] = 2;
        sample.draw.samplers[2].lodBias = 3;
        path.recorder.submit(sample.draw, info);
        path.play();
        REQUIRE(path.sink.draws.size() == 2);
        const gpu::Draw& want = quick ? first : sample.draw;
        CHECK(std::memcmp(path.sink.draws[1].viewport, want.viewport, 16) == 0);
        CHECK(same_bytes(path.sink.draws[1].state, want.state));
        CHECK(std::memcmp(path.sink.draws[1].blend_factor, want.blendFactor, 16) == 0);
        CHECK(same_bytes(path.sink.draws[1].samplers[2], want.samplers[2]));
    }
}

TEST_CASE("records: the topology is compared whatever the state's generation says") {
    Path path;
    SampleDraw sample;
    jet2::gxm::DrawInfo info(sample.draw);
    info.state_generation = 2;
    path.recorder.submit(sample.draw, info);
    sample.draw.state.topology = gpu::TOPOLOGY_LINE_STRIP;   // streamed: recorded as a list of lines
    path.recorder.submit(sample.draw, info);
    path.play();
    CHECK(path.sink.draws.at(1).state.topology == gpu::TOPOLOGY_LINES);
}

TEST_CASE("records: with generations that change when the bytes do, the records are those of the comparisons") {
    uint32_t random = 2463534242u;
    const auto below = [&random](uint32_t n) {
        random ^= random << 13;
        random ^= random >> 17;
        random ^= random << 5;
        return random % n;
    };
    Path quick, compared;
    SampleDraw sample;
    sample.draw.geometry = &g_geometry;
    gpu::Sampler stand_in{};
    std::memset(&stand_in, 0x3C, sizeof stand_in);
    uint32_t generation = 10, view = 1, state = 2, sampler[4] = {3, 4, 5, 6};
    for (int turn = 0; turn < 4000; turn++) {
        CAPTURE(turn);
        gpu::Draw& d = sample.draw;
        // a few parts change, each with a new generation; now and then a new generation for the same bytes, or none
        if (below(4) == 0) {
            d.viewport[below(4)] = static_cast<float>(below(3));
            view = ++generation;
        }
        if (below(6) == 0) {
            d.scissor.right = static_cast<int>(100 + below(3));
            view = ++generation;
        }
        if (below(4) == 0) {
            d.state.stencilFunc = static_cast<decltype(d.state.stencilFunc)>(below(3));
            state = ++generation;
        }
        if (below(8) == 0) {
            d.blendFactor[below(4)] = static_cast<float>(below(3));
            state = ++generation;
        }
        const uint32_t stage = below(4);
        if (below(3) == 0) {
            d.samplers[stage].lodBias = static_cast<float>(below(3));
            sampler[stage] = ++generation;
        }
        if (below(10) == 0) view = ++generation;
        if (below(10) == 0) sampler[stage] = ++generation;
        if (below(6) == 0) d.textures[below(4)] = below(2) ? &g_textures[2 + below(4)] : nullptr;
        if (below(9) == 0) d.colour = &g_textures[below(2) * 7];
        jet2::gxm::DrawInfo info(d);
        info.view_generation = below(12) == 0 ? 0 : view;
        info.state_generation = below(12) == 0 ? 0 : state;
        for (int i = 0; i < 4; i++) info.sampler_generation[i] = below(12) == 0 ? 0 : sampler[i];
        const uint32_t replaced = below(8);
        if (replaced < 4) {   // a unit the program samples with nothing it can take
            info.textures[replaced] = &g_textures[5];
            info.samplers[replaced] = &stand_in;
            info.sampler_generation[replaced] = jet2::gxm::kStandInSamplerGeneration;
        }
        uint64_t bytes[2];
        for (int way = 0; way < 2; way++) {
            std::unique_ptr<SwitchOff> off;
            if (way == 1) off = std::make_unique<SwitchOff>("JET2_M49_RECORD");
            Path& path = way ? compared : quick;
            const uint64_t before = path.recorder.stats().draw_record_bytes;
            path.recorder.submit(d, info);
            bytes[way] = path.recorder.stats().draw_record_bytes - before;
            path.play();
        }
        CHECK(bytes[0] == bytes[1]);
        const CapturedDraw& got = quick.sink.draws.back();
        const CapturedDraw& want = compared.sink.draws.back();
        CHECK(got.colour == want.colour);
        CHECK(std::memcmp(got.viewport, want.viewport, 16) == 0);
        CHECK(same_bytes(got.scissor, want.scissor));
        CHECK(same_bytes(got.state, want.state));
        CHECK(std::memcmp(got.blend_factor, want.blend_factor, 16) == 0);
        for (int i = 0; i < 4; i++) {
            CHECK(got.textures[i] == want.textures[i]);
            if (want.textures[i]) CHECK(same_bytes(got.samplers[i], want.samplers[i]));
        }
        if (turn % 50 == 49) {
            for (Path* path : {&quick, &compared}) {
                path->recorder.present();
                path->play();
                path->sink.draws.clear();
            }
        }
    }
}

TEST_CASE("records: a draw carries every field, its data copied out of the caller's memory") {
    Path path;
    SampleDraw sample;
    const gpu::Draw asked = sample.draw;
    const auto vertex_constants = sample.constants_v;
    const auto pixel_constants = sample.constants_p;
    const auto vertices = bytes_of(sample.vertices.data(), sample.vertices.size() * 4);
    CHECK(path.recorder.submit(sample.draw));
    // gpu.h: every pointer is only valid during the call.
    std::fill(sample.constants_v.begin(), sample.constants_v.end(), 0);
    std::fill(sample.constants_p.begin(), sample.constants_p.end(), 0);
    std::fill(sample.vertices.begin(), sample.vertices.end(), 0.0f);
    std::fill(sample.indices.begin(), sample.indices.end(), 0u);
    std::memset(&sample.draw, 0, sizeof sample.draw);
    path.play();

    REQUIRE(path.sink.draws.size() == 1);
    const CapturedDraw& got = path.sink.draws[0];
    CHECK(got.colour == asked.colour);
    CHECK(got.depth == asked.depth);
    for (int stage = 0; stage < 4; stage++) {
        CAPTURE(stage);
        CHECK(got.textures[stage] == asked.textures[stage]);
        CHECK(got.has_sampler[stage] == (asked.textures[stage] != nullptr));
        if (asked.textures[stage]) CHECK(same_bytes(got.samplers[stage], asked.samplers[stage]));
    }
    CHECK(got.vertex_shader == asked.vertexShader);
    CHECK(got.pixel_shader == asked.pixelShader);
    CHECK(got.geometry == nullptr);
    CHECK(got.vertices == vertices);
    CHECK(got.stride == 32);
    CHECK(got.vertex_count == 4);
    CHECK(got.index_count == 6);
    CHECK_FALSE(got.index32);
    CHECK(got.indices == std::vector<uint32_t>{0, 1, 2, 2, 1, 3});
    CHECK(got.vertex_constants == vertex_constants);
    CHECK(got.pixel_constants == pixel_constants);
    CHECK(std::memcmp(got.viewport, asked.viewport, 16) == 0);
    CHECK(same_bytes(got.scissor, asked.scissor));
    CHECK(same_bytes(got.state, asked.state));
    CHECK(std::memcmp(got.blend_factor, asked.blendFactor, 16) == 0);
    CHECK(got.stencil_ref == 0x7B);
}

TEST_CASE("records: the slot blocks of a draw are aligned as libgxm reads them") {
    Path path;
    SampleDraw sample;
    sample.constants_v.resize(20);
    sample.draw.vertexConstants = sample.constants_v.data();
    sample.draw.vertexConstantBytes = 20;
    path.recorder.submit(sample.draw);
    path.play();
    const CapturedDraw& got = path.sink.draws.at(0);
    CHECK(reinterpret_cast<uintptr_t>(got.vertex_constants_at) % 64 == 0);
    CHECK(reinterpret_cast<uintptr_t>(got.pixel_constants_at) % 16 == 0);
    CHECK(reinterpret_cast<uintptr_t>(got.vertices_at) % 16 == 0);
    CHECK(reinterpret_cast<uintptr_t>(got.indices_at) % 4 == 0);
    // one block a draw, its parts back to back: vertex constants padded to 64 (whole lines of the GPU's cache), pixel
    // constants, vertices (4 x 32) and indices (6 x 2), each padded to 16
    const auto* at = static_cast<const uint8_t*>(got.vertex_constants_at);
    CHECK(got.pixel_constants_at == at + 64);
    CHECK(got.vertices_at == at + 64 + 528);
    CHECK(got.indices_at == at + 64 + 528 + 128);
    CHECK(path.recorder.stats().slot_bytes == 64 + 528 + 128 + 16);
}

TEST_CASE("records: a draw of kept geometry carries its handle and no vertex data") {
    Path path;
    SampleDraw sample;
    sample.draw.geometry = &g_geometry;
    sample.draw.vertices = nullptr;
    sample.draw.indices = nullptr;
    sample.draw.indexCount = 36;
    path.recorder.submit(sample.draw);
    path.play();
    const CapturedDraw& got = path.sink.draws.at(0);
    CHECK(got.geometry == &g_geometry);
    CHECK(got.vertices_at == nullptr);
    CHECK(got.indices_at == nullptr);
    CHECK(got.index_count == 36);
    CHECK(got.stride == 32);
    CHECK(got.vertex_count == 4);
    CHECK(got.vertex_constants == sample.constants_v);
}

TEST_CASE("records: a draw without depth, textures, vertices or constants (device.cpp's SV_VertexID passes)") {
    Path path;
    static const uint32_t indices[3] = {0, 1, 2};
    gpu::Draw d;
    std::memset(&d, 0, sizeof d);
    d.colour = &g_textures[5];
    d.vertexShader = &g_shaders[0];
    d.pixelShader = &g_shaders[1];
    d.indices = indices;
    d.indexCount = 3;
    path.recorder.submit(d);
    path.play();
    const CapturedDraw& got = path.sink.draws.at(0);
    CHECK(got.depth == nullptr);
    for (int stage = 0; stage < 4; stage++) {
        CHECK(got.textures[stage] == nullptr);
        CHECK_FALSE(got.has_sampler[stage]);
    }
    CHECK(got.vertices_at == nullptr);
    CHECK(got.vertex_constants_at == nullptr);
    CHECK(got.pixel_constants_at == nullptr);
    CHECK(got.indices == std::vector<uint32_t>{0, 1, 2});
}

TEST_CASE("records: indices are 16-bit while the vertices can be named in 16 bits") {
    for (const uint32_t vertex_count : {0x10000u, 0x10001u}) {
        CAPTURE(vertex_count);
        Path path;
        std::vector<float> vertices(vertex_count);
        std::vector<uint32_t> indices = {0, 1, vertex_count - 1, 40000, 3};  // odd in number
        gpu::Draw d;
        std::memset(&d, 0, sizeof d);
        d.colour = &g_textures[0];
        d.vertices = vertices.data();
        d.stride = 4;
        d.vertexCount = vertex_count;
        d.indices = indices.data();
        d.indexCount = 5;
        CHECK(path.recorder.submit(d));
        path.play();
        const CapturedDraw& got = path.sink.draws.at(0);
        CHECK(got.index32 == (vertex_count > 0x10000u));
        CHECK(got.indices == indices);
    }
}

TEST_CASE("records: line strips become line lists, as libgxm has no line strip") {
    Path path;
    SampleDraw sample;
    sample.draw.state.topology = gpu::TOPOLOGY_LINE_STRIP;
    sample.indices = {5, 6, 7, 9};
    sample.draw.indices = sample.indices.data();
    sample.draw.indexCount = 4;
    path.recorder.submit(sample.draw);
    sample.draw.indexCount = 1;  // no line at all
    path.recorder.submit(sample.draw);
    sample.draw.geometry = &g_geometry;  // kept indices are the device's to expand
    sample.draw.indexCount = 4;
    path.recorder.submit(sample.draw);
    path.play();
    REQUIRE(path.sink.draws.size() == 2);
    CHECK(path.sink.draws[0].state.topology == gpu::TOPOLOGY_LINES);
    CHECK(path.sink.draws[0].index_count == 6);
    CHECK(path.sink.draws[0].indices == std::vector<uint32_t>{5, 6, 6, 7, 7, 9});
    CHECK(path.sink.draws[1].state.topology == gpu::TOPOLOGY_LINE_STRIP);
    CHECK(path.sink.draws[1].index_count == 4);
}

TEST_CASE("records: a draw with nothing to draw leaves no record") {
    Path path;
    SampleDraw sample;
    sample.draw.indexCount = 0;
    CHECK(path.recorder.submit(sample.draw));
    path.play();
    CHECK(path.sink.draws.empty());
    CHECK(path.recorder.stats().draws == 0);
}

TEST_CASE("records: constants of an unchanged generation are not copied again, within a frame") {
    Path path;
    SampleDraw sample;
    jet2::gxm::DrawInfo info(sample.draw);
    info.vertex_generation = 7;
    info.pixel_generation = 3;
    path.recorder.submit(sample.draw, info);
    path.recorder.submit(sample.draw, info);
    sample.constants_p[100] ^= 1;
    info.pixel_generation = 4;
    path.recorder.submit(sample.draw, info);
    sample.draw.vertexConstantBytes -= 16;  // the same generation, fewer bytes: another block
    path.recorder.submit(sample.draw, info);
    path.recorder.present();
    path.play();
    path.recorder.submit(sample.draw, info);
    path.play();
    REQUIRE(path.sink.draws.size() == 5);
    const auto& d = path.sink.draws;
    CHECK(d[1].vertex_constants_at == d[0].vertex_constants_at);
    CHECK(d[1].pixel_constants_at == d[0].pixel_constants_at);
    CHECK(d[2].vertex_constants_at == d[0].vertex_constants_at);
    CHECK(d[2].pixel_constants_at != d[1].pixel_constants_at);
    CHECK(d[2].pixel_constants == sample.constants_p);
    CHECK(d[3].vertex_constants_at != d[2].vertex_constants_at);
    CHECK(d[3].vertex_constants.size() == sample.draw.vertexConstantBytes);
    CHECK(d[3].pixel_constants_at == d[2].pixel_constants_at);
    // the next frame is another slot
    CHECK(d[4].vertex_constants_at != d[3].vertex_constants_at);
    CHECK(d[4].pixel_constants_at != d[3].pixel_constants_at);
    CHECK(d[4].vertex_constants == d[3].vertex_constants);
}

TEST_CASE("records: an unchanged generation means no constant byte is read") {
    Path path;
    SampleDraw sample;
    jet2::gxm::DrawInfo info(sample.draw);
    info.vertex_generation = 1;
    info.pixel_generation = 1;
    path.recorder.submit(sample.draw, info);
    const uint64_t first = path.recorder.stats().slot_bytes;
    // the caller's memory changes while the generation does not: a copy or a compare would show it
    sample.draw.vertexConstants = reinterpret_cast<const void*>(uintptr_t{1});
    sample.draw.pixelConstants = reinterpret_cast<const void*>(uintptr_t{1});
    path.recorder.submit(sample.draw, info);
    path.play();
    const auto& d = path.sink.draws;
    CHECK(d.at(1).vertex_constants_at == d[0].vertex_constants_at);
    CHECK(d[1].pixel_constants_at == d[0].pixel_constants_at);
    // the second draw brought only its vertices and indices
    CHECK(path.recorder.stats().slot_bytes - first == 128 + 16);
}

TEST_CASE("records: the slot bytes are counted by kind: vertex constants, pixel constants, vertices and indices") {
    Path path;
    SampleDraw sample;
    jet2::gxm::DrawInfo info(sample.draw);
    info.vertex_generation = 7;
    info.pixel_generation = 3;
    path.recorder.submit(sample.draw, info);  // 336 + 528 of constants, 128 of vertices, 16 of indices
    path.recorder.submit(sample.draw, info);  // the constants are reused
    sample.draw.geometry = &g_geometry;       // kept: nothing new at all
    sample.draw.vertices = nullptr;
    sample.draw.indices = nullptr;
    path.recorder.submit(sample.draw, info);
    const jet2::gxm::RecorderStats stats = path.recorder.stats();
    CHECK(stats.vertex_constant_blocks == 1);
    CHECK(stats.vertex_constant_bytes == 336);
    CHECK(stats.pixel_constant_blocks == 1);
    CHECK(stats.pixel_constant_bytes == 528);
    CHECK(stats.stream_blocks == 2);
    CHECK(stats.stream_bytes == 2 * (128 + 16));
    // the 336 are padded to 384, whole lines of the GPU's cache
    CHECK(stats.slot_bytes == 384 + stats.pixel_constant_bytes + stats.stream_bytes);
    path.play();
}

TEST_CASE("records: without a generation every draw copies its constants") {
    Path path;
    SampleDraw sample;
    path.recorder.submit(sample.draw);
    path.recorder.submit(sample.draw);
    path.play();
    const auto& d = path.sink.draws;
    CHECK(d.at(1).vertex_constants_at != d[0].vertex_constants_at);
    CHECK(d[1].pixel_constants_at != d[0].pixel_constants_at);
    CHECK(d[1].pixel_constants == sample.constants_p);
}

TEST_CASE("records: the uniform buffers are at least as large as the programs read, zero past the game's bytes") {
    Path path;
    SampleDraw sample;
    jet2::gxm::DrawInfo info(sample.draw);
    info.vertex_generation = 5;
    info.pixel_generation = 5;
    info.vertex_buffer_bytes = 385;
    info.pixel_buffer_bytes = 100;  // less than the game sends
    path.recorder.submit(sample.draw, info);
    info.vertex_buffer_bytes = 100;  // smaller than before: the block already there serves
    path.recorder.submit(sample.draw, info);
    info.vertex_buffer_bytes = 500;  // larger: a new block
    path.recorder.submit(sample.draw, info);
    sample.draw.vertexConstants = nullptr;  // nothing from the game at all
    sample.draw.vertexConstantBytes = 0;
    info.vertex_generation = 0;
    info.vertex_buffer_bytes = 64;
    path.recorder.submit(sample.draw, info);
    path.play();
    const auto& d = path.sink.draws;
    REQUIRE(d.size() == 4);
    std::vector<uint8_t> expected = sample.constants_v;
    expected.resize(385, 0);
    CHECK(d[0].vertex_constants == expected);
    CHECK(d[0].pixel_constants == sample.constants_p);
    CHECK(d[1].vertex_constants_at == d[0].vertex_constants_at);
    CHECK(d[2].vertex_constants_at != d[1].vertex_constants_at);
    expected.resize(500, 0);
    CHECK(d[2].vertex_constants == expected);
    CHECK(d[3].vertex_constants == std::vector<uint8_t>(64, 0));
}

TEST_CASE("records: the device's textures, samplers and blur choice replace the draw's") {
    Path path;
    SampleDraw sample;
    jet2::gxm::DrawInfo info(sample.draw);
    gpu::Sampler sampler{};
    sampler.minLinear = 1;
    info.textures[0] = nullptr;
    info.samplers[0] = nullptr;
    info.textures[1] = &g_textures[7];
    info.samplers[1] = &sampler;
    info.without_blur = true;
    info.without_scale = true;
    path.recorder.submit(sample.draw, info);
    path.play();
    const CapturedDraw& got = path.sink.draws.at(0);
    CHECK(got.textures[0] == nullptr);
    CHECK(got.textures[1] == &g_textures[7]);
    CHECK(same_bytes(got.samplers[1], sampler));
    CHECK(got.textures[2] == sample.draw.textures[2]);
    CHECK(got.without_blur);
    CHECK(got.without_scale);
}

TEST_CASE("records: a draw that finds the frame's slot full is dropped and counted") {
    Path path(1u << 16, 4096);
    SampleDraw sample;
    CHECK(path.recorder.submit(sample.draw));
    SampleDraw large;
    large.constants_v = pattern(336, 99);
    large.draw.vertexConstants = large.constants_v.data();
    large.vertices.assign(4096, 1.0f);
    large.draw.vertices = large.vertices.data();
    large.draw.stride = 16;
    large.draw.vertexCount = 1024;
    CHECK_FALSE(path.recorder.submit(large.draw));
    // the constants of the dropped draw were never written: the next draw with them copies them
    sample.draw.vertexConstants = large.constants_v.data();
    CHECK(path.recorder.submit(sample.draw));
    path.play();
    REQUIRE(path.sink.draws.size() == 2);
    CHECK(path.sink.draws[1].vertex_constants == large.constants_v);
    CHECK(path.recorder.stats().dropped_draws == 1);
    CHECK(path.recorder.stats().draws == 2);
}

TEST_CASE("records: a frame takes a slot at its first allocation, and none when it draws nothing") {
    Path path;
    SampleDraw sample;
    path.recorder.submit(sample.draw);
    path.recorder.submit(sample.draw);
    path.recorder.present();  // frame 0
    path.play();
    path.recorder.present();  // frame 1 draws nothing
    path.play();
    path.recorder.submit(sample.draw);  // frame 2
    path.play();
    const auto& d = path.sink.draws;
    REQUIRE(d.size() == 3);
    CHECK(path.slot_memory.slot_of(d[0].vertex_constants_at) == 0);
    CHECK(path.slot_memory.slot_of(d[1].vertex_constants_at) == 0);
    CHECK(path.slot_memory.slot_of(d[2].vertex_constants_at) == 1);
}

TEST_CASE("records: a frame that fills its slot continues in the next one, losing no draw") {
    Path path(1u << 16, 4096);
    SampleDraw sample;
    std::vector<std::vector<uint8_t>> sent;
    for (uint32_t i = 0; i < 9; i++) {  // about 900 bytes a draw: three slots' worth
        sample.constants_v[0] = static_cast<uint8_t>(i);
        sent.push_back(sample.constants_v);
        REQUIRE(path.recorder.submit(sample.draw));
    }
    path.play();
    const auto& d = path.sink.draws;
    REQUIRE(d.size() == 9);
    for (uint32_t i = 0; i < 9; i++) CHECK(d[i].vertex_constants == sent[i]);
    CHECK(path.slot_memory.slot_of(d[0].vertex_constants_at) == 0);
    CHECK(path.slot_memory.slot_of(d[8].vertex_constants_at) == 2);
    CHECK(path.recorder.stats().slot_overflows == 2);
    CHECK(path.recorder.stats().dropped_draws == 0);
}

TEST_CASE("records: the game thread waits for the GPU before it writes a slot again") {
    Path path;
    path.sink.complete_on_present = false;
    std::thread consumer([&] { path.player.run(); });
    SampleDraw sample;
    for (uint32_t frame = 0; frame < 3; frame++) {  // frames 0 to 2 take the three slots
        REQUIRE(path.recorder.submit(sample.draw));
        path.recorder.present();
    }
    std::atomic<bool> returned{false};
    std::thread producer([&] {
        path.recorder.submit(sample.draw);  // frame 3 needs frame 0's slot
        returned = true;
    });
    settle();
    CHECK_FALSE(returned.load());
    path.progress.complete(0);
    CHECK(eventually([&] { return returned.load(); }));
    producer.join();
    CHECK(path.recorder.stats().gpu_waits == 1);
    path.recorder.shutdown();
    consumer.join();
    REQUIRE(path.sink.draws.size() == 4);
    CHECK(path.sink.draws[3].vertex_constants_at == path.sink.draws[0].vertex_constants_at);
}

TEST_CASE("records: an overflowing frame waits for the frame that holds the next slot") {
    Path path(1u << 16, 4096);
    path.sink.complete_on_present = false;
    std::thread consumer([&] { path.player.run(); });
    SampleDraw sample;
    path.recorder.submit(sample.draw);  // frame 0: slot 0
    path.recorder.present();
    // Frame 0 is completed below from this thread, which in the game is the consumer's work: this thread must first
    // have the consumer's reads of slot 0, or they and the producer's next write of it are unordered (a race that
    // ThreadSanitizer reported).
    path.ring.drain();
    std::atomic<uint32_t> done{0};
    std::thread producer([&] {
        for (uint32_t i = 0; i < 9; i++) {  // frame 1: slots 1 and 2, then slot 0, which frame 0 holds
            if (path.recorder.submit(sample.draw)) done++;
        }
    });
    settle();
    CHECK(done.load() < 9);
    path.progress.complete(0);
    producer.join();
    CHECK(done.load() == 9);
    path.recorder.shutdown();
    consumer.join();
    CHECK(path.sink.draws.size() == 10);
    CHECK(path.recorder.stats().dropped_draws == 0);
}

TEST_CASE("records: a release is safe to carry out once the frame that release_frame() names is done") {
    Path path;
    CHECK(path.recorder.release_frame() == 0);
    path.recorder.end_frame(&g_textures[6], 8, 8);
    CHECK(path.recorder.release_frame() == 1);  // recorded after frame 0's last scene: frame 1's end follows it
    path.recorder.present();
    CHECK(path.recorder.release_frame() == 1);
}

TEST_CASE("records: clears keep 'all' apart from rectangles, and a long list is split") {
    Path path;
    const float colour[4] = {0.1f, 0.2f, 0.3f, 0.4f};
    std::vector<RECT> rects;
    for (int i = 0; i < 100; i++) rects.push_back(RECT{i, i + 1, i + 2, i + 3});
    path.recorder.clear_colour(&g_textures[0], colour, nullptr, 0);
    path.recorder.clear_colour(&g_textures[1], colour, rects.data(), 3);
    path.recorder.clear_colour(&g_textures[1], colour, rects.data(), 0);  // no rectangles: nothing to clear
    path.recorder.clear_colour(&g_textures[2], colour, rects.data(), 100);
    const auto kept = rects;
    std::memset(rects.data(), 0, rects.size() * sizeof(RECT));
    path.play();
    const auto& calls = path.sink.calls;
    REQUIRE(calls.size() >= 3);
    CHECK(calls[0].texture == &g_textures[0]);
    CHECK(calls[0].all);
    CHECK(std::memcmp(calls[0].colour, colour, 16) == 0);
    CHECK_FALSE(calls[1].all);
    REQUIRE(calls[1].rects.size() == 3);
    CHECK(std::memcmp(calls[1].rects.data(), kept.data(), 3 * sizeof(RECT)) == 0);
    std::vector<RECT> joined;
    for (size_t i = 2; i < calls.size(); i++) {
        CHECK(calls[i].op == "clear_colour");
        CHECK(calls[i].texture == &g_textures[2]);
        CHECK_FALSE(calls[i].all);
        CHECK(std::memcmp(calls[i].colour, colour, 16) == 0);
        joined.insert(joined.end(), calls[i].rects.begin(), calls[i].rects.end());
    }
    REQUIRE(joined.size() == 100);
    CHECK(std::memcmp(joined.data(), kept.data(), 100 * sizeof(RECT)) == 0);
}

TEST_CASE("records: depth clears, copies, shaders, releases and vsync carry their fields") {
    Path path;
    path.recorder.clear_depth(&g_textures[1], true, false, 0.25f, 0xAB);
    path.recorder.clear_depth(&g_textures[1], false, true, 1.0f, 3);
    path.recorder.copy(&g_textures[2], &g_textures[3]);
    path.recorder.create_shader(&g_shaders[0], gpu::STAGE_VERTEX, 0xF00D);
    path.recorder.create_shader(&g_shaders[1], gpu::STAGE_PIXEL, 0);
    path.recorder.release_shader(&g_shaders[1]);
    path.recorder.release_texture(&g_textures[4]);
    path.recorder.release_geometry(&g_geometry);
    path.recorder.release_texture(nullptr);  // device.cpp releases targets that were never made
    path.recorder.release_geometry(nullptr);
    path.recorder.release_shader(nullptr);
    path.recorder.set_vsync(true);
    path.recorder.set_vsync(false);
    path.play();
    CHECK(path.sink.ops() == std::vector<std::string>{"clear_depth", "clear_depth", "copy", "create_shader",
                                                      "create_shader", "release_shader", "release_texture",
                                                      "release_geometry", "set_vsync", "set_vsync"});
    const auto& c = path.sink.calls;
    CHECK(c[0].texture == &g_textures[1]);
    CHECK(c[0].depth);
    CHECK_FALSE(c[0].stencil);
    CHECK(c[0].z == 0.25f);
    CHECK(c[0].stencil_value == 0xAB);
    CHECK_FALSE(c[1].depth);
    CHECK(c[1].stencil);
    CHECK(c[2].texture == &g_textures[2]);
    CHECK(c[2].source == &g_textures[3]);
    CHECK(c[3].shader == &g_shaders[0]);
    CHECK(c[3].stage == gpu::STAGE_VERTEX);
    CHECK(c[3].attributes == 0xF00D);
    CHECK(c[4].stage == gpu::STAGE_PIXEL);
    CHECK(c[5].shader == &g_shaders[1]);
    CHECK(c[6].texture == &g_textures[4]);
    CHECK(c[7].geometry == &g_geometry);
    CHECK(c[8].on);
    CHECK_FALSE(c[9].on);
}

TEST_CASE("records: end of frame and present carry the picture and count the frames") {
    Path path;
    for (uint32_t frame = 0; frame < 3; frame++) {
        path.recorder.end_frame(&g_textures[6], 725, 544);
        path.recorder.present();
        path.play();
    }
    REQUIRE(path.sink.calls.size() == 6);
    for (uint32_t frame = 0; frame < 3; frame++) {
        const Call& end = path.sink.calls[2 * frame];
        CHECK(end.op == "end_frame");
        CHECK(end.texture == &g_textures[6]);
        CHECK(end.width == 725);
        CHECK(end.height == 544);
        CHECK(end.frame == frame);
        CHECK(path.sink.calls[2 * frame + 1].op == "present");
        CHECK(path.sink.calls[2 * frame + 1].frame == frame);
    }
}

TEST_CASE("records: a texture's levels are packed tightly into staging, faces first") {
    SUBCASE("BGRA8 with mips and padded rows") {
        Path path;
        gpu::TextureDesc desc;
        desc.width = 4;
        desc.height = 4;
        desc.levels = 3;
        std::vector<std::vector<uint8_t>> levels;
        std::vector<gpu::SubData> subs;
        std::vector<uint8_t> expected;
        for (UINT level = 0; level < 3; level++) {
            const UINT size = 4u >> level, pitch = size * 4 + 12;
            levels.push_back(pattern(pitch * size, static_cast<uint8_t>(level * 50)));
            for (UINT y = 0; y < size; y++)
                expected.insert(expected.end(), levels.back().begin() + y * pitch,
                                levels.back().begin() + y * pitch + size * 4);
        }
        for (UINT level = 0; level < 3; level++)
            subs.push_back({levels[level].data(), (4u >> level) * 4 + 12, ((4u >> level) * 4 + 12) * (4u >> level)});
        CHECK(path.recorder.create_texture(&g_textures[0], desc, subs.data()));
        for (auto& level : levels) std::fill(level.begin(), level.end(), 0);
        path.play();
        const Call& call = path.sink.calls.at(0);
        CHECK(call.texture == &g_textures[0]);
        CHECK(same_bytes(call.desc, desc));
        CHECK(call.data == expected);
        CHECK(path.staging.live() == 0);
    }
    SUBCASE("BC1 cube: whole blocks, also below 4 texels") {
        Path path;
        gpu::TextureDesc desc;
        desc.width = 8;
        desc.height = 8;
        desc.levels = 4;
        desc.format = gpu::FORMAT_BC1;
        desc.kind = gpu::KIND_CUBE;
        const UINT blocks[4] = {2, 1, 1, 1};
        std::vector<std::vector<uint8_t>> store;
        std::vector<gpu::SubData> subs;
        std::vector<uint8_t> expected;
        for (UINT face = 0; face < 6; face++)
            for (UINT level = 0; level < 4; level++) {
                const UINT pitch = blocks[level] * 8;
                store.push_back(pattern(pitch * blocks[level], static_cast<uint8_t>(face * 30 + level)));
                expected.insert(expected.end(), store.back().begin(), store.back().end());
            }
        for (size_t i = 0; i < store.size(); i++)
            subs.push_back({store[i].data(), blocks[i % 4] * 8, blocks[i % 4] * blocks[i % 4] * 8});
        CHECK(path.recorder.create_texture(&g_textures[1], desc, subs.data()));
        path.play();
        CHECK(path.sink.calls.at(0).data == expected);
    }
    SUBCASE("BC3 takes 16 bytes a block") {
        gpu::TextureDesc desc;
        desc.width = 16;
        desc.height = 8;
        desc.format = gpu::FORMAT_BC3;
        CHECK(jet2::gxm::texture_data_bytes(desc) == 4 * 2 * 16);
        desc.format = gpu::FORMAT_BC2;
        CHECK(jet2::gxm::texture_data_bytes(desc) == 4 * 2 * 16);
    }
    SUBCASE("a volume, with padded slices") {
        Path path;
        gpu::TextureDesc desc;
        desc.width = 2;
        desc.height = 2;
        desc.depth = 3;
        desc.kind = gpu::KIND_3D;
        const auto data = pattern(3 * 24, 5);
        const gpu::SubData sub = {data.data(), 8, 24};  // 16 bytes a slice, 8 more between slices
        std::vector<uint8_t> expected;
        for (int slice = 0; slice < 3; slice++)
            expected.insert(expected.end(), data.begin() + slice * 24, data.begin() + slice * 24 + 16);
        CHECK(path.recorder.create_texture(&g_textures[2], desc, &sub));
        path.play();
        CHECK(path.sink.calls.at(0).data == expected);
    }
    SUBCASE("generated mips are given the first level only") {
        Path path;
        gpu::TextureDesc desc;
        desc.width = 4;
        desc.height = 4;
        desc.generateMips = true;
        desc.levels = 7;  // ignored, as gpu.h says
        const auto data = pattern(64, 7);
        const gpu::SubData sub = {data.data(), 16, 64};
        CHECK(path.recorder.create_texture(&g_textures[3], desc, &sub));
        path.play();
        CHECK(path.sink.calls.at(0).data == data);
    }
    SUBCASE("a target has no data") {
        Path path;
        gpu::TextureDesc desc;
        desc.width = 960;
        desc.height = 544;
        desc.target = true;
        desc.format = gpu::FORMAT_DEPTH;
        CHECK(path.recorder.create_texture(&g_textures[4], desc, nullptr));
        path.play();
        CHECK(path.sink.calls.at(0).data.empty());
        CHECK(same_bytes(path.sink.calls.at(0).desc, desc));
    }
}

TEST_CASE("records: kept geometry is copied into staging") {
    Path path;
    std::vector<float> vertices(12 * 5);
    std::iota(vertices.begin(), vertices.end(), 0.5f);
    std::vector<uint32_t> indices = {4, 3, 2, 1, 0, 70000};
    const auto vertex_bytes = bytes_of(vertices.data(), vertices.size() * 4);
    const auto kept = indices;
    CHECK(path.recorder.create_geometry(&g_geometry, vertices.data(), 48, 5, indices.data(), 6));
    std::fill(vertices.begin(), vertices.end(), 0.0f);
    std::fill(indices.begin(), indices.end(), 0u);
    path.play();
    const Call& call = path.sink.calls.at(0);
    CHECK(call.geometry == &g_geometry);
    CHECK(call.stride == 48);
    CHECK(call.vertex_count == 5);
    CHECK(call.data == vertex_bytes);
    CHECK(call.indices == kept);
    CHECK(path.staging.live() == 0);
    CHECK(path.staging.bad_releases == 0);
}

TEST_CASE("records: without staging memory a creation fails and records nothing") {
    Path path;
    path.staging.fail = true;
    gpu::TextureDesc desc;
    const uint32_t texel = 0;
    const gpu::SubData sub = {&texel, 4, 4};
    CHECK_FALSE(path.recorder.create_texture(&g_textures[0], desc, &sub));
    const float vertex[4] = {};
    const uint32_t index = 0;
    CHECK_FALSE(path.recorder.create_geometry(&g_geometry, vertex, 16, 1, &index, 1));
    path.play();
    CHECK(path.sink.calls.empty());
    CHECK(path.recorder.stats().failed_uploads == 2);
}

TEST_CASE("records: read drains the ring and returns what the consumer read; shutdown stops it") {
    Path path;
    std::thread consumer([&] { path.player.run(); });
    SampleDraw sample;
    path.recorder.submit(sample.draw);
    std::vector<uint8_t> pixels;
    UINT width = 0, height = 0;
    CHECK(path.recorder.read(&g_textures[7], pixels, width, height));
    // drained: everything before the read has been played
    CHECK(path.sink.ops() == std::vector<std::string>{"draw", "read"});
    CHECK(path.sink.calls.at(1).texture == &g_textures[7]);
    CHECK(width == 3);
    CHECK(height == 2);
    CHECK(pixels == std::vector<uint8_t>(24, 0x5A));
    path.sink.read_succeeds = false;
    CHECK_FALSE(path.recorder.read(&g_textures[7], pixels, width, height));
    path.recorder.shutdown();
    consumer.join();
    CHECK(path.sink.ops().back() == "shutdown");
    CHECK(path.player.stopped());
}

TEST_CASE("records: two threads, hundreds of thousands of draws in order and whole") {
    Path path(1u << 14, 1u << 20);
    constexpr uint32_t kDraws = 200000, kDrawsAFrame = 400;
    path.sink.keep_draws = false;
    uint32_t next = 0, wrong = 0;
    path.sink.on_draw = [&](const CapturedDraw& d) {
        uint32_t constant = 0, vertex = 0;
        if (d.vertex_constants.size() == 64) std::memcpy(&constant, d.vertex_constants.data(), 4);
        if (d.vertices.size() >= 4) std::memcpy(&vertex, d.vertices.data(), 4);
        const uint32_t vertices = 1 + next % 30;
        const bool textured = next % 3 != 0;
        if (constant != next / 5 || vertex != next || d.vertex_count != vertices || d.indices.size() != 3 ||
            d.indices[2] != next % vertices || (d.textures[1] != nullptr) != textured)
            wrong++;
        next++;
    };
    std::thread consumer([&] { path.player.run(); });
    uint32_t constants[16] = {};
    std::vector<uint32_t> vertices(30);
    for (uint32_t n = 0; n < kDraws; n++) {
        gpu::Draw d;
        std::memset(&d, 0, sizeof d);
        d.colour = &g_textures[0];
        if (n % 3 != 0) d.textures[1] = &g_textures[1];
        constants[0] = n / 5;  // the same for five draws
        d.vertexConstants = constants;
        d.vertexConstantBytes = sizeof constants;
        jet2::gxm::DrawInfo info;
        const uint32_t count = 1 + n % 30;
        vertices[0] = n;
        d.vertices = reinterpret_cast<const float*>(vertices.data());
        d.stride = 4;
        d.vertexCount = count;
        const uint32_t indices[3] = {0, 0, n % count};
        d.indices = indices;
        d.indexCount = 3;
        info = jet2::gxm::DrawInfo(d);
        info.vertex_generation = n / 5 + 1;
        REQUIRE(path.recorder.submit(d, info));
        if (n % kDrawsAFrame == kDrawsAFrame - 1) {
            path.recorder.end_frame(&g_textures[0], 960, 544);
            path.recorder.present();
        }
    }
    path.recorder.shutdown();
    consumer.join();
    CHECK(next == kDraws);
    CHECK(wrong == 0);
}

TEST_CASE("records: a shot frame is drawn a second time with the alpha test, its releases held until after") {
    Path path;
    SampleDraw sample;
    path.player.set_shots({0}, jet2::gxm::ShotCompare::kAlphaRules);
    path.recorder.submit(sample.draw);
    path.recorder.release_texture(&g_textures[7]);
    path.recorder.end_frame(&g_textures[1], 960, 544);
    path.recorder.present();
    path.play();
    std::vector<std::string> ops;
    for (const Call& call : path.sink.calls)
        ops.push_back(call.op == "write_shot" ? "shot " + std::string(call.data.begin(), call.data.end()) : call.op);
    CHECK(ops == std::vector<std::string>{"draw", "end_frame", "shot rules", "keep_alpha_test", "draw", "end_frame",
                                          "shot keep", "keep_alpha_test", "release_texture", "present"});
}

// The second drawing plays the frame's records again: what they leave out is what the draw before the frame had.
TEST_CASE("records: a shot frame's second drawing gives every draw what its first did") {
    Path path;
    SampleDraw sample;
    path.player.set_shots({1}, jet2::gxm::ShotCompare::kAlphaRules);
    path.recorder.submit(sample.draw);
    path.recorder.present();
    path.play();
    path.recorder.submit(sample.draw);   // leaves out all that frame 0 sent
    sample.draw.state.stencilFunc ^= 1;
    sample.draw.viewport[0] = 7;
    sample.draw.samplers[0].maxLod = 9;
    sample.draw.colour = &g_textures[5];
    path.recorder.submit(sample.draw);
    path.recorder.end_frame(&g_textures[1], 960, 544);
    path.recorder.present();
    path.play();
    const auto& d = path.sink.draws;
    REQUIRE(d.size() == 5);
    for (const int i : {0, 1}) {
        CAPTURE(i);
        const CapturedDraw& first = d[static_cast<size_t>(1 + i)];
        const CapturedDraw& again = d[static_cast<size_t>(3 + i)];
        CHECK(again.colour == first.colour);
        CHECK(same_bytes(again.state, first.state));
        CHECK(std::memcmp(again.viewport, first.viewport, 16) == 0);
        CHECK(same_bytes(again.samplers[0], first.samplers[0]));
    }
    CHECK(d[3].colour == &g_textures[0]);
    CHECK(d[4].colour == &g_textures[5]);
}

TEST_CASE("records: a shot frame compared between program sets is drawn again with the reference programs") {
    Path path;
    SampleDraw sample;
    path.player.set_shots({0}, jet2::gxm::ShotCompare::kReferencePrograms);
    path.recorder.submit(sample.draw);
    path.recorder.end_frame(&g_textures[1], 960, 544);
    path.recorder.present();
    path.play();
    std::vector<std::string> ops;
    for (const Call& call : path.sink.calls)
        ops.push_back(call.op == "write_shot" ? "shot " + std::string(call.data.begin(), call.data.end()) : call.op);
    CHECK(ops == std::vector<std::string>{"draw", "end_frame", "shot new", "use_reference_programs", "draw",
                                          "end_frame", "shot reference", "use_reference_programs", "present"});
    CHECK(path.sink.calls[3].on);
    CHECK_FALSE(path.sink.calls[7].on);
}
