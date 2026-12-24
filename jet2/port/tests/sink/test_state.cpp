// state.h: gpu.h's state, samplers, viewport and scissor as libgxm calls through a shadow. Expected numbers are
// libgxm's (psp2/gxm.h) and the semantics Jet2's gpu_vulkan.cpp gives each gpu.h value.
#include <doctest.h>

#include <cstdlib>
#include <cstring>

#include "../../profile/ab_switch.h"
#include "fake_gxm.h"
#include "state.h"

using namespace jet2::gxm;

namespace {

gpu::State opaque_state() {
    gpu::State s{};
    s.writeMask = 15;
    s.depthEnable = 1;
    s.depthWrite = 1;
    s.depthFunc = 6;   // greater or equal: the reversed depth of the game
    s.cull = gpu::CULL_BACK;
    s.topology = gpu::TOPOLOGY_TRIANGLES;
    return s;
}

std::vector<std::string> applied(DrawState& draw_state, const gpu::State& s, bool depth, uint8_t ref, Gaps& gaps) {
    fake_gxm::clear_log();
    draw_state.apply(fake_gxm::context(), s, depth, ref, gaps);
    return fake_gxm::log();
}

}  // namespace

TEST_CASE("a first draw sets every part of the state, a repeat sets nothing") {
    fake_gxm::reset();
    DrawState draw_state;
    Gaps gaps;
    const gpu::State s = opaque_state();
    const auto first = applied(draw_state, s, true, 0, gaps);
    CHECK(first == std::vector<std::string>{"depth_func 6", "depth_write 1", "stencil func=7 ops=0,0,0 masks=0,0",
                                            "stencil_ref 0", "cull 2", "polygon 0", "depth_bias 0 0"});
    CHECK(applied(draw_state, s, true, 0, gaps).empty());
}

TEST_CASE("only the changed words are set again") {
    fake_gxm::reset();
    DrawState draw_state;
    Gaps gaps;
    gpu::State s = opaque_state();
    applied(draw_state, s, true, 0, gaps);

    s.depthFunc = 3;
    CHECK(applied(draw_state, s, true, 0, gaps) == std::vector<std::string>{"depth_func 3"});
    s.cull = gpu::CULL_FRONT;   // clockwise is the front face: culling it culls clockwise triangles
    CHECK(applied(draw_state, s, true, 0, gaps) == std::vector<std::string>{"cull 1"});
    s.cull = gpu::CULL_NONE;
    CHECK(applied(draw_state, s, true, 0, gaps) == std::vector<std::string>{"cull 0"});
    // Blending is part of the fragment program, not of this state.
    s.blendEnable = 1;
    CHECK(applied(draw_state, s, true, 0, gaps).empty());
}

TEST_CASE("depth is off without a depth buffer or with depthEnable off, and writes need both") {
    fake_gxm::reset();
    DrawState draw_state;
    Gaps gaps;
    gpu::State s = opaque_state();
    applied(draw_state, s, true, 0, gaps);
    CHECK(applied(draw_state, s, false, 0, gaps) == std::vector<std::string>{"depth_func 7", "depth_write 0"});
    CHECK(applied(draw_state, s, true, 0, gaps) == std::vector<std::string>{"depth_func 6", "depth_write 1"});
    s.depthEnable = 0;   // gpu_vulkan.cpp: depth writes need depthEnable too
    CHECK(applied(draw_state, s, true, 0, gaps) == std::vector<std::string>{"depth_func 7", "depth_write 0"});
}

TEST_CASE("the eight comparisons and stencil operations map by their number") {
    for (uint8_t i = 0; i < 8; ++i) {
        fake_gxm::reset();
        DrawState draw_state;
        Gaps gaps;
        gpu::State s = opaque_state();
        s.depthFunc = i;
        s.stencilEnable = 1;
        s.stencilFunc = i;
        s.stencilFail = i;                  // gpu::StencilOp and SceGxmStencilOp share their order:
        s.stencilDepthFail = (i + 1) % 8;   // KEEP ZERO REPLACE INCR(sat) DECR(sat) INVERT INCR_WRAP DECR_WRAP
        s.stencilPass = (i + 2) % 8;
        s.stencilRead = 0x3C;
        s.stencilWrite = 0x0F;
        const auto calls = applied(draw_state, s, true, 9, gaps);
        CHECK(calls[0] == "depth_func " + std::to_string(i));
        CHECK(calls[2] == "stencil func=" + std::to_string(i) + " ops=" + std::to_string(i) + "," +
                              std::to_string((i + 1) % 8) + "," + std::to_string((i + 2) % 8) + " masks=60,15");
        CHECK(calls[3] == "stencil_ref 9");
    }
}

TEST_CASE("a disabled stencil ignores the reference and the operations") {
    fake_gxm::reset();
    DrawState draw_state;
    Gaps gaps;
    gpu::State s = opaque_state();
    applied(draw_state, s, true, 0, gaps);
    s.stencilPass = gpu::STENCIL_REPLACE;
    s.stencilRead = 255;
    CHECK(applied(draw_state, s, true, 200, gaps).empty());
    applied(draw_state, s, false, 200, gaps);   // the draw without a depth-stencil buffer turns the depth test off
    s.stencilEnable = 1;
    CHECK(applied(draw_state, s, false, 200, gaps).empty());   // no depth-stencil buffer, no stencil
}

TEST_CASE("topologies: lines need the line polygon mode, wireframe is the triangle-line mode, points are a gap") {
    fake_gxm::reset();
    DrawState draw_state;
    Gaps gaps;
    gpu::State s = opaque_state();
    applied(draw_state, s, true, 0, gaps);

    s.topology = gpu::TOPOLOGY_LINES;
    CHECK(applied(draw_state, s, true, 0, gaps) == std::vector<std::string>{"polygon 8000", "line_width 1"});
    s.topology = gpu::TOPOLOGY_TRIANGLE_STRIP;
    CHECK(applied(draw_state, s, true, 0, gaps) == std::vector<std::string>{"polygon 0"});
    s.wireframe = 1;   // the line width set for the first line draw stays
    CHECK(applied(draw_state, s, true, 0, gaps) == std::vector<std::string>{"polygon 28000"});

    CHECK(primitive_of(gpu::TOPOLOGY_TRIANGLES) == value::kPrimitiveTriangles);
    CHECK(primitive_of(gpu::TOPOLOGY_TRIANGLE_STRIP) == value::kPrimitiveTriangleStrip);
    CHECK(primitive_of(gpu::TOPOLOGY_LINES) == value::kPrimitiveLines);
    CHECK(primitive_of(gpu::TOPOLOGY_LINE_STRIP) == value::kPrimitiveLines);   // expanded by the sink
    CHECK(primitive_of(gpu::TOPOLOGY_POINTS) == kNoPrimitive);
}

TEST_CASE("a depth bias is passed on and counted") {
    fake_gxm::reset();
    DrawState draw_state;
    Gaps gaps;
    gpu::State s = opaque_state();
    applied(draw_state, s, true, 0, gaps);
    s.depthBias = 3;
    CHECK(applied(draw_state, s, true, 0, gaps) == std::vector<std::string>{"depth_bias 0 3"});
    CHECK(gaps.of(Gap::kDepthBias) == 1);
}

TEST_CASE("a scene begin re-issues viewport and region clip and nothing else (guide 3.5, 3.6)") {
    fake_gxm::reset();
    DrawState draw_state;
    Gaps gaps;
    const gpu::State s = opaque_state();
    const RECT all{0, 0, 960, 544};
    draw_state.apply(fake_gxm::context(), s, true, 0, gaps);
    const float viewport[4] = {0, 0, 960, 544};
    draw_state.set_viewport(fake_gxm::context(), viewport);
    CHECK(draw_state.set_scissor(fake_gxm::context(), all, 960, 544, gaps));
    fake_gxm::clear_log();
    draw_state.set_viewport(fake_gxm::context(), viewport);
    draw_state.set_scissor(fake_gxm::context(), all, 960, 544, gaps);
    CHECK(fake_gxm::log().empty());

    draw_state.scene_began(fake_gxm::context());
    draw_state.set_viewport(fake_gxm::context(), viewport);
    draw_state.set_scissor(fake_gxm::context(), all, 960, 544, gaps);
    draw_state.apply(fake_gxm::context(), s, true, 0, gaps);
    CHECK(fake_gxm::log() == std::vector<std::string>{"two_sided 0", "w_clamp 1",
                                                      "viewport 480 480 272 -272 0 1", "clip none"});
}

TEST_CASE("the viewport maps D3D clip space: y up, depth z/w as it is") {
    fake_gxm::reset();
    DrawState draw_state;
    const float viewport[4] = {64, 32, 512, 384};
    draw_state.set_viewport(fake_gxm::context(), viewport);
    CHECK(fake_gxm::log() == std::vector<std::string>{"viewport 320 256 224 -192 0 1"});
}

TEST_CASE("scissor: clamped to the target, whole target is no clip, empty draws nothing, tiles are a gap") {
    fake_gxm::reset();
    DrawState draw_state;
    Gaps gaps;
    CHECK(draw_state.set_scissor(fake_gxm::context(), RECT{-8, -8, 2000, 2000}, 640, 480, gaps));
    CHECK(fake_gxm::log() == std::vector<std::string>{"clip none"});
    fake_gxm::clear_log();
    CHECK(draw_state.set_scissor(fake_gxm::context(), RECT{32, 64, 320, 128}, 640, 480, gaps));
    CHECK(fake_gxm::log() == std::vector<std::string>{"clip 80000000 32,64 319,127"});
    CHECK(gaps.of(Gap::kScissorNotTileAligned) == 0);
    CHECK(draw_state.set_scissor(fake_gxm::context(), RECT{10, 10, 20, 20}, 640, 480, gaps));
    CHECK(gaps.of(Gap::kScissorNotTileAligned) == 1);
    CHECK(!draw_state.set_scissor(fake_gxm::context(), RECT{100, 100, 100, 200}, 640, 480, gaps));
    CHECK(!draw_state.set_scissor(fake_gxm::context(), RECT{700, 0, 800, 10}, 640, 480, gaps));
}

TEST_CASE("sampler words: filters, mip, address modes, bias and level limit") {
    Gaps gaps;
    gpu::Sampler sampler{};
    sampler.minLinear = 1;
    sampler.magLinear = 0;
    sampler.mipLinear = 1;
    sampler.address[0] = gpu::ADDRESS_WRAP;
    sampler.address[1] = gpu::ADDRESS_MIRROR;
    sampler.maxLod = 1000;
    SamplerWords words = sampler_words(sampler, TextureShapeFacts{9, false, false, false}, gaps);
    CHECK(words.min == value::kFilterLinear);
    CHECK(words.mag == value::kFilterPoint);
    CHECK(words.mip == value::kMipFilterEnabled);
    CHECK(words.u == value::kAddressRepeat);
    CHECK(words.v == value::kAddressMirror);
    CHECK(words.mip_count == 9);
    CHECK(words.lod_bias == 31);

    sampler.maxLod = 0;   // gpu.h: the first level only
    sampler.address[2] = gpu::ADDRESS_WRAP;
    sampler.address[0] = gpu::ADDRESS_CLAMP;
    words = sampler_words(sampler, TextureShapeFacts{9, false, false, false}, gaps);
    CHECK(words.mip_count == 1);
    CHECK(words.mip == value::kMipFilterDisabled);
    CHECK(words.u == value::kAddressClamp);
    for (Gap gap : {Gap::kAddressBorder, Gap::kAnisotropy, Gap::kLodBias, Gap::kMirrorOnLinear, Gap::kMaxLod})
        CHECK(gaps.of(gap) == 0);
}

TEST_CASE("sampler words: what libgxm cannot do is counted and named") {
    Gaps gaps;
    gpu::Sampler sampler{};
    sampler.maxLod = 2.5f;
    sampler.address[0] = gpu::ADDRESS_BORDER;
    sampler.address[1] = gpu::ADDRESS_MIRROR;
    sampler.anisotropic = 1;
    sampler.maxAnisotropy = 8;
    sampler.lodBias = -0.3f;
    SamplerWords words = sampler_words(sampler, TextureShapeFacts{9, false, true, false}, gaps);
    CHECK(words.u == value::kAddressClamp);
    CHECK(words.v == value::kAddressClamp);   // mirror on a linear (render target) texture
    CHECK(words.min == value::kFilterLinear);
    CHECK(words.mag == value::kFilterLinear);
    CHECK(words.mip_count == 1);              // a linear texture has one level
    CHECK(words.lod_bias == 29);              // -0.3 rounds to -2/8
    CHECK(gaps.of(Gap::kAddressBorder) == 1);
    CHECK(gaps.of(Gap::kMirrorOnLinear) == 1);
    CHECK(gaps.of(Gap::kAnisotropy) == 1);
    CHECK(gaps.of(Gap::kLodBias) == 1);
    CHECK(std::strcmp(gap_name(Gap::kAddressBorder), "address_border") == 0);

    sampler = gpu::Sampler{};
    sampler.maxLod = 2.5f;
    words = sampler_words(sampler, TextureShapeFacts{9, false, false, false}, gaps);
    CHECK(words.mip_count == 3);
    CHECK(gaps.of(Gap::kMaxLod) == 1);
    sampler.address[0] = gpu::ADDRESS_WRAP;
    words = sampler_words(sampler, TextureShapeFacts{1, true, false, false}, gaps);
    CHECK(words.u == value::kAddressClamp);   // a cube map
    words = sampler_words(sampler, TextureShapeFacts{1, false, true, true}, gaps);
    CHECK(words.u == value::kAddressClamp);   // wrap on a linear texture that is not a power of two
    CHECK(gaps.of(Gap::kWrapOnNpotLinear) == 1);
}

TEST_CASE("bindings: a program, stream or uniform buffer is set only when it changes") {
    fake_gxm::reset();
    Bindings bindings;
    static char vertex_a[] = "va", fragment_a[] = "fa";
    static uint8_t memory[256];
    fake_gxm::name_region(memory, sizeof memory, "slot");
    bindings.programs(fake_gxm::context(), vertex_a, fragment_a);
    bindings.stream(fake_gxm::context(), memory);
    bindings.vertex_uniforms(fake_gxm::context(), memory + 64);
    bindings.fragment_uniforms(fake_gxm::context(), memory + 128);
    CHECK(fake_gxm::log() == std::vector<std::string>{"vprog va", "fprog fa", "stream 0 slot+0", "vubo 0 slot+64",
                                                      "fubo 0 slot+128"});
    fake_gxm::clear_log();
    bindings.programs(fake_gxm::context(), vertex_a, fragment_a);
    bindings.stream(fake_gxm::context(), memory);
    bindings.vertex_uniforms(fake_gxm::context(), memory + 64);
    bindings.fragment_uniforms(fake_gxm::context(), memory + 128);
    CHECK(fake_gxm::log().empty());
    bindings.stream(fake_gxm::context(), memory + 32);
    CHECK(fake_gxm::log() == std::vector<std::string>{"stream 0 slot+32"});
}

TEST_CASE("bindings: a texture unit is set again when the texture or its sampler changes") {
    fake_gxm::reset();
    Bindings bindings;
    Gaps gaps;
    TextureWords words{{1, 0, 0, 0}};
    gpu::Sampler sampler{};
    sampler.maxLod = 1000;
    const TextureShapeFacts facts{4, false, false, false};
    bindings.texture(fake_gxm::context(), 0, 5, words, facts, sampler, gaps);
    CHECK(fake_gxm::log() == std::vector<std::string>{"tex 0 t1 filter=0/0/0 addr=0,0 bias=31 mips=4"});
    fake_gxm::clear_log();
    bindings.texture(fake_gxm::context(), 0, 5, words, facts, sampler, gaps);
    CHECK(fake_gxm::log().empty());
    sampler.magLinear = 1;
    bindings.texture(fake_gxm::context(), 0, 5, words, facts, sampler, gaps);
    CHECK(fake_gxm::log() == std::vector<std::string>{"tex 0 t1 filter=0/1/0 addr=0,0 bias=31 mips=4"});
    fake_gxm::clear_log();
    bindings.texture(fake_gxm::context(), 1, 5, words, facts, sampler, gaps);
    bindings.texture(fake_gxm::context(), 0, 6, words, facts, sampler, gaps);
    CHECK(fake_gxm::log().size() == 2);
}

TEST_CASE("the fragment program is turned off and on only when it changes, and stays over a scene") {
    fake_gxm::reset();
    DrawState draw_state;
    CHECK(draw_state.set_fragment_off(fake_gxm::context(), true));
    CHECK(fake_gxm::log() == std::vector<std::string>{"fragment_enable 0"});
    draw_state.scene_began(fake_gxm::context());
    fake_gxm::clear_log();
    CHECK(draw_state.set_fragment_off(fake_gxm::context(), true));
    CHECK(fake_gxm::log().empty());
    draw_state.allow_fragment_off(false);
    CHECK_FALSE(draw_state.set_fragment_off(fake_gxm::context(), true));
    CHECK(fake_gxm::log() == std::vector<std::string>{"fragment_enable 1"});
}

TEST_CASE("a change of any byte of a sampler or a viewport is seen, with JET2_M41_COMPARE or without") {
    for (const char* words : {"1", "0"}) {
        CAPTURE(words);
        setenv("JET2_M41_COMPARE", words, 1);
        jet2::ab::start([](const char*) {});
        fake_gxm::reset();
        Bindings bindings;
        DrawState draw_state;
        Gaps gaps;
        TextureWords texture{{1, 0, 0, 0}};
        const TextureShapeFacts facts{4, false, false, false};
        gpu::Sampler sampler{};
        bindings.texture(fake_gxm::context(), 0, 5, texture, facts, sampler, gaps);
        for (uint32_t byte = 0; byte < sizeof sampler; ++byte) {
            CAPTURE(byte);
            reinterpret_cast<uint8_t*>(&sampler)[byte] ^= 1;
            fake_gxm::clear_log();
            bindings.texture(fake_gxm::context(), 0, 5, texture, facts, sampler, gaps);
            CHECK(fake_gxm::lines("tex").size() == 1);
            bindings.texture(fake_gxm::context(), 0, 5, texture, facts, sampler, gaps);
            CHECK(fake_gxm::lines("tex").size() == 1);
        }
        float viewport[4] = {0, 0, 640, 480};
        draw_state.set_viewport(fake_gxm::context(), viewport);
        for (uint32_t byte = 0; byte < sizeof viewport; ++byte) {
            CAPTURE(byte);
            reinterpret_cast<uint8_t*>(viewport)[byte] ^= 1;
            fake_gxm::clear_log();
            draw_state.set_viewport(fake_gxm::context(), viewport);
            const size_t set = fake_gxm::log().size();
            CHECK(set > 0);
            draw_state.set_viewport(fake_gxm::context(), viewport);
            CHECK(fake_gxm::log().size() == set);
        }
    }
    unsetenv("JET2_M41_COMPARE");
    jet2::ab::start([](const char*) {});
}
