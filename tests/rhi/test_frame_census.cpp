#include <doctest/doctest.h>
#include <rhi/frame_census.h>
#include <sstream>
#include <rhi/vertex_payload.h>
#include <rhi/vertex_reuse.h>
#include <algorithm>
#include <array>
#include <random>
#include <vector>
#include "../xshader/microcode_builder.h"
#include <cstring>
#include <limits>
#include <chrono>
#include <fstream>
#include <map>
#include <utility>

namespace {
rhi::FrameList census_frame(uint64_t number, bool create, bool update) {
    using namespace rhi;
    FrameList frame;
    frame.begin_frame(number);
    if (create) frame.create_texture(1, {TextureFormat::RGBA8, 3, 2, 1});
    if (update) { const uint8_t bytes[24]{}; frame.update_texture(1, 0, bytes, sizeof bytes); }
    frame.begin_pass({}, {});
    DrawCall draw;
    draw.layout.stride = 48; draw.layout.count = 3;
    draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float4, 0};
    draw.layout.attributes[1] = {AttribSlot::Diffuse, AttribType::Float4, 16};
    draw.layout.attributes[2] = {AttribSlot::Tex0, AttribType::Float4, 32};
    draw.program.stages[0] = {StageOp::SelectArg1, StageArg::Texture, StageArg::Current,
                             StageOp::SelectArg1, StageArg::Texture, StageArg::Current};
    draw.vertices = frame.allocate(3 * 48); draw.count = 3;
    draw.textures[0].texture = 1;
    frame.draw(draw); frame.end_pass(); frame.present();
    return frame;
}
}
TEST_CASE("RHI census counts actual submissions and native texture revisions without retaining uploads") {
    rhi::FrameCensus census;
    std::string err;
    auto first = census_frame(1, true, true);
    std::weak_ptr<const std::vector<uint8_t>> pixels = first.texture_updates()[0].pixels;
    REQUIRE(census.observe(first, err));
    first.reset();
    CHECK(pixels.expired());
    REQUIRE(census.observe(census_frame(2, false, true), err));
    REQUIRE(census.observe(census_frame(3, false, true), err));
    REQUIRE(census.observe(census_frame(4, false, true), err));
    const auto& stats = census.stats();
    CHECK(stats.frames == 4); CHECK(stats.draws == 4); CHECK(stats.vertices == 12);
    CHECK(stats.mode_draws[1] == 4); CHECK(stats.mode_vertices[1] == 12);
    CHECK(stats.first_frame == 1); CHECK(stats.last_frame == 4); CHECK(stats.frame_gaps == 0);
    CHECK(stats.layouts == 1); CHECK(stats.materials == 1); CHECK(stats.vertex_programs == 0);
    CHECK(stats.upload_bytes == 96); CHECK(stats.cow_revisions == 3);
    CHECK(stats.peak_texture_bytes == 192); CHECK(stats.peak_texture_images == 3);
    CHECK(stats.peak_texture_extent == 192);
    std::ostringstream report; census.write_json(report);
    CHECK(report.str().find("\"texture_model_complete\":true") != std::string::npos);
    CHECK(report.str().find("\"frames\":4") != std::string::npos);
}
TEST_CASE("RHI census includes resource-only transient allocation peaks and reports frame gaps") {
    rhi::FrameCensus census; std::string err;
    rhi::FrameList frame; frame.begin_frame(10);
    frame.create_texture(1, {rhi::TextureFormat::RGBA8, 3, 2, 1});
    frame.destroy_texture(1); frame.present();
    REQUIRE(census.observe(frame, err));
    frame.reset(); frame.begin_frame(12); frame.present();
    REQUIRE(census.observe(frame, err));
    CHECK(census.stats().peak_texture_bytes == 64);
    CHECK(census.stats().peak_texture_images == 1);
    CHECK(census.stats().frame_gaps == 1);
    CHECK_FALSE(census.observe(frame, err));
    CHECK(err.find("increasing") != std::string::npos);
}
TEST_CASE("RHI census metadata limit fails explicitly rather than truncating coverage") {
    rhi::FrameCensus census(0); std::string err;
    CHECK_FALSE(census.observe(census_frame(1, true, true), err));
    CHECK(err.find("metadata limit") != std::string::npos);
}

TEST_CASE("RHI census vertex pairs use fetch and fragment keys rather than dynamic vertex or raster state") {
    using namespace rhi;
    FrameCensus census; std::string err;
    for (uint64_t number=1;number<=4;++number) {
        FrameList frame; frame.begin_frame(number);
        if (number==1) frame.create_texture(1,{TextureFormat::RGBA8,1,1,1});
        frame.begin_pass({},{});
        DrawCall draw; draw.program.vertex=VertexMode::FixedFunction;
        draw.layout.stride=16; draw.layout.count=1;
        draw.layout.attributes[0]={AttribSlot::Position,AttribType::Float4,0};
        draw.vertices=frame.allocate(3*16); draw.count=3;
        draw.program.lighting=number==2;
        draw.pipeline.depth_enable=number==2;
        draw.pipeline.cull=number==2 ? CullMode::Back : CullMode::None;
        if (number>=3) {
            draw.program.stages[0]={StageOp::SelectArg1,StageArg::Texture,StageArg::Current,
                StageOp::SelectArg1,StageArg::Texture,StageArg::Current};
            draw.textures[0].texture=1;
            draw.textures[0].sampler.min=draw.textures[0].sampler.mag=
                number==4 ? Filter::Linear : Filter::Point;
            draw.textures[0].sampler.mipmaps=false;
        }
        frame.draw(draw); frame.end_pass(); frame.present();
        REQUIRE_MESSAGE(census.observe(frame,err),err);
    }
    const auto& pairs=census.stats().generic_vertex_pairs;
    CHECK(pairs.unique_pairs==3); CHECK(pairs.peak_frame_pairs==1);
    CHECK(pairs.peak_three_frame_pairs==3);
    CHECK(census.stats().specialized_vertex_pairs.unique_pairs==3);
    CHECK(census.stats().vertex_pair_model_complete);
    std::ostringstream report; census.write_json(report);
    CHECK(report.str().find("\"vertex_pair_model\":")!=std::string::npos);
}

TEST_CASE("RHI census generic vertex pairs share uniform combiners while offline material pairs remain distinct") {
    using namespace rhi;
    FrameCensus census; std::string err;
    FrameList frame; frame.begin_frame(1); frame.begin_pass({},{});
    DrawCall draw; draw.program.vertex=VertexMode::FixedFunction;
    draw.layout.stride=16; draw.layout.count=1;
    draw.layout.attributes[0]={AttribSlot::Position,AttribType::Float4,0};
    draw.vertices=frame.allocate(3*16); draw.count=3; draw.program.combiners=true;
    frame.draw(draw);
    draw.program.alpha_test=CompareFunc::Greater;
    frame.draw(draw); frame.end_pass(); frame.present();
    REQUIRE_MESSAGE(census.observe(frame,err),err);
    CHECK(census.stats().generic_vertex_pairs.unique_pairs==1);
    CHECK(census.stats().generic_vertex_pairs.peak_frame_pairs==1);
    CHECK(census.stats().specialized_vertex_pairs.unique_pairs==2);
    CHECK(census.stats().specialized_vertex_pairs.peak_frame_pairs==2);
}

TEST_CASE("RHI census vertex pair working set advances on empty frames and never truncates a full model") {
    using namespace rhi;
    FrameCensus census(2); std::string err;
    for (uint64_t number=1;number<=4;++number) {
        auto frame=census_frame(number,number==1,false);
        // Use the existing owned bytes with fixed-function fetch. The two
        // sampler classes and two blend states need three pairs but only two
        // entries in every earlier structural category.
        DrawCall draw=frame.draws()[0]; draw.program.vertex=VertexMode::FixedFunction;
        draw.textures[0].sampler.mipmaps=false;
        draw.textures[0].sampler.min=draw.textures[0].sampler.mag=number==2 ? Filter::Linear : Filter::Point;
        draw.pipeline.blend_enable=number>=3;
        FrameList modeled; modeled.begin_frame(number);
        if (number==1) modeled.create_texture(1,{TextureFormat::RGBA8,3,2,1});
        modeled.begin_pass({},{}); draw.vertices=modeled.allocate(3*48);
        modeled.draw(draw); modeled.end_pass(); modeled.present();
        REQUIRE_MESSAGE(census.observe(modeled,err),err);
    }
    CHECK_FALSE(census.stats().vertex_pair_model_complete);
    CHECK(census.stats().generic_vertex_pairs.unique_pairs==2);
    std::ostringstream report; census.write_json(report);
    CHECK(report.str().find("\"vertex_pair_model\":{\"complete\":false")!=std::string::npos);
    CHECK(report.str().find("metadata limit exhausted")!=std::string::npos);

    FrameCensus window;
    for (uint64_t number=1;number<=6;++number) {
        FrameList frame; frame.begin_frame(number); frame.begin_pass({},{});
        DrawCall draw; draw.program.vertex=VertexMode::FixedFunction;
        draw.layout.stride=16; draw.layout.count=1;
        draw.layout.attributes[0]={AttribSlot::Position,AttribType::Float4,0};
        draw.vertices=frame.allocate(3*16); draw.count=3;
        draw.pipeline.color_write_mask=uint8_t(number);
        frame.draw(draw); frame.end_pass(); frame.present();
        REQUIRE(window.observe(frame,err));
    }
    CHECK(window.stats().generic_vertex_pairs.unique_pairs==6);
    CHECK(window.stats().generic_vertex_pairs.peak_three_frame_pairs==3);
    for (uint64_t number=7;number<=9;++number) {
        FrameList empty; empty.begin_frame(number); empty.present();
        REQUIRE(window.observe(empty,err));
    }
    FrameList next; next.begin_frame(10); next.begin_pass({},{});
    DrawCall draw; draw.program.vertex=VertexMode::FixedFunction;
    draw.layout.stride=16; draw.layout.count=1;
    draw.layout.attributes[0]={AttribSlot::Position,AttribType::Float4,0};
    draw.vertices=next.allocate(3*16); draw.count=3;
    draw.pipeline.color_write_mask=7; next.draw(draw);
    draw.pipeline.color_write_mask=8; next.draw(draw);
    next.end_pass(); next.present(); REQUIRE(window.observe(next,err));
    CHECK(window.stats().generic_vertex_pairs.unique_pairs==8);
    CHECK(window.stats().generic_vertex_pairs.peak_three_frame_pairs==3);
}

TEST_CASE("RHI census exact shader identity includes words after END and releases snapshots") {
    rhi::FrameCensus census; std::string err;
    xshader_test::Fields position;
    position.mac = xshader_test::kMacMov; position.a_mux = xshader_test::kMuxInput;
    position.input = 0; position.out_mask = 15; position.out_address = 0; position.final = 1;
    auto words = xshader_test::program({xshader_test::encode(position), xshader_test::encode({})});
    float constants[192][4]{};
    for (uint64_t number = 1; number <= 3; ++number) {
        if (number == 3) words.back() ^= 0x100;
        auto shader = rhi::VertexProgramSnapshot::create_microcode(words.data(), words.size(), {}, err);
        REQUIRE_MESSAGE(shader, err);
        auto data = rhi::VertexDrawData::create(shader, constants, 640, 480, 1, err);
        REQUIRE_MESSAGE(data, err);
        std::weak_ptr<const rhi::VertexDrawData> owner = data;
        rhi::FrameList frame; frame.begin_frame(number); frame.begin_pass({}, {});
        rhi::DrawCall draw; draw.program.vertex = rhi::VertexMode::Nv2a;
        draw.vertex_data = data;
        draw.layout.stride = 16; draw.layout.count = 1;
        draw.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
        draw.vertices = frame.allocate(3 * 16); draw.count = 3;
        if (number == 3) {
            const float poison = std::numeric_limits<float>::infinity();
            std::memcpy(frame.arena_bytes(draw.vertices), &poison, sizeof poison);
        }
        frame.draw(draw); frame.end_pass(); frame.present();
        REQUIRE_MESSAGE(census.observe(frame, err), err);
        frame.reset(); draw.vertex_data.reset(); data.reset(); shader.reset();
        CHECK(owner.expired());
    }
    CHECK(census.stats().vertex_programs == 2);
    CHECK(census.stats().mode_draws[2] == 3);
    CHECK(census.stats().native_domain_accepted == 2);
    CHECK(census.stats().native_domain_rejected == 1);
    CHECK(census.stats().peak_numeric_fallback_draw_geometry == 144);
    CHECK(census.stats().generic_vertex_pairs.unique_pairs == 1);
    CHECK(census.stats().generic_vertex_pairs.peak_frame_pairs == 1);
    std::ostringstream report; census.write_json(report);
    CHECK(report.str().find("\"draws\":2,\"words\"") != std::string::npos);
}

TEST_CASE("RHI census stops an unsupported texture model without reporting later false peaks") {
    rhi::FrameCensus census; std::string err;
    rhi::FrameList frame; frame.begin_frame(1);
    frame.create_texture(1, {rhi::TextureFormat::RGBA8, 4097, 1, 1}); frame.present();
    REQUIRE(census.observe(frame, err));
    CHECK_FALSE(census.stats().texture_model_complete);
    frame.reset(); frame.begin_frame(2);
    frame.create_texture(2, {rhi::TextureFormat::RGBA8, 3, 2, 1}); frame.present();
    REQUIRE(census.observe(frame, err));
    CHECK(census.stats().peak_texture_bytes == 0);
    std::ostringstream report; census.write_json(report);
    CHECK(report.str().find("within 4096x4096") != std::string::npos);
    CHECK(report.str().find("\"gpu_qualification\":false") != std::string::npos);
}

TEST_CASE("RHI census backend writes a private report once without advertising GPU capability") {
    const auto report = std::filesystem::temp_directory_path() /
        ("jsrf-rhi-census-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".json");
    std::string err;
    auto backend = rhi::create_census_backend(report, err);
    REQUIRE_MESSAGE(backend, err);
    CHECK_FALSE(backend->supports_nv2a_vertices());
    REQUIRE(backend->execute(census_frame(1, true, true), err));
    backend->report_statistics();
    backend->report_statistics();
    backend.reset();
    std::ifstream input(report);
    const std::string text{std::istreambuf_iterator<char>(input), {}};
    input.close();
    std::filesystem::remove(report);
    CHECK(text.find("\"frames\":1") != std::string::npos);
    CHECK(text.find("}\n") == text.size() - 2);
    CHECK(text.find("\"schema\"", text.find("\"schema\"") + 1) == std::string::npos);
    CHECK_FALSE(rhi::create_census_backend(report / "missing.json", err));
    CHECK(err.find("cannot open") != std::string::npos);
}

// ---- M17 S9: slot bytes, target sizes and the state-change mix ----
namespace {
constexpr uint64_t round_up_64(uint64_t bytes) { return (bytes + 63) / 64 * 64; }

rhi::DrawCall position_draw(rhi::FrameList& frame, rhi::VertexMode mode, rhi::Prim prim, uint32_t vertices) {
    rhi::DrawCall draw;
    draw.program.vertex = mode;
    draw.prim = prim;
    draw.layout.stride = 16; draw.layout.count = 1;
    draw.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
    draw.vertices = frame.allocate(size_t(vertices) * 16);
    draw.count = vertices;
    return draw;
}
std::shared_ptr<const rhi::VertexProgramSnapshot> static_program() {
    std::string reason;
    auto words = xshader_test::vs144_like_program();
    auto shader = rhi::VertexProgramSnapshot::create_microcode(words.data(), words.size(), {}, reason);
    REQUIRE_MESSAGE(shader, reason);
    return shader;
}
std::shared_ptr<const rhi::VertexProgramSnapshot> relative_program() {
    // arl a0, v15 ; mov oD0, c[a0 + 0] ; mov oPos, v0 (END)
    xshader_test::Fields arl;
    arl.mac = xshader_test::kMacArl; arl.a_mux = xshader_test::kMuxInput; arl.input = 15;
    xshader_test::Fields read;
    read.mac = xshader_test::kMacMov; read.a_mux = xshader_test::kMuxConstant; read.relative = 1;
    read.constant = 96; read.out_mask = 15; read.out_address = xshader_test::output_address(3);   // oD0
    xshader_test::Fields position;
    position.mac = xshader_test::kMacMov; position.a_mux = xshader_test::kMuxInput;
    position.out_mask = 15; position.out_address = 0; position.final = 1;
    auto words = xshader_test::program({xshader_test::encode(arl), xshader_test::encode(read),
                                        xshader_test::encode(position)});
    xshader::VertexGlslLimits limits; limits.constants = 192; limits.relative_constants = true;
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create_microcode(words.data(), words.size(), limits, reason);
    REQUIRE_MESSAGE(shader, reason);
    REQUIRE(shader->lowered().relative_constants);
    return shader;
}
// An NV2A draw whose layout has one Float4 attribute per input the program reads (the compacted locations, M16-D3).
rhi::DrawCall nv2a_draw(rhi::FrameList& frame, std::shared_ptr<const rhi::VertexProgramSnapshot> shader,
                        uint64_t generation, uint32_t vertices = 3) {
    float constants[192][4]{};
    std::string reason;
    auto data = rhi::VertexDrawData::create(shader, constants, 640, 480, 1, reason, false, generation);
    REQUIRE_MESSAGE(data, reason);
    const unsigned inputs = unsigned(shader->lowered().inputs.size());
    rhi::DrawCall draw;
    draw.program.vertex = rhi::VertexMode::Nv2a;
    draw.vertex_data = data;
    draw.layout.stride = uint16_t(16 * inputs); draw.layout.count = uint8_t(inputs);
    for (unsigned i = 0; i < inputs; ++i)
        draw.layout.attributes[i] = {rhi::AttribSlot(i), rhi::AttribType::Float4, uint16_t(16 * i)};
    draw.vertices = frame.allocate(size_t(vertices) * draw.layout.stride);
    draw.count = vertices;
    return draw;
}
}

TEST_CASE("RHI census sizes a frame slot from runs, constants, generated indices and uniform blocks (M17-D5)") {
    using namespace rhi;
    FrameCensus census; std::string err;
    FrameList frame; frame.begin_frame(1); frame.begin_pass({}, {});
    // A: fixed-function indexed triangle: an 80-byte vertex run and 3 arena indices (6 bytes).
    auto a = position_draw(frame, VertexMode::FixedFunction, Prim::TriangleList, 5);
    const uint16_t indices[3] = {0, 2, 4};
    a.indices = frame.append(indices, sizeof indices); a.count = 3;
    frame.draw(a);
    // B: pre-transformed non-indexed line strip of 4 vertices: 2*(4-1)*2 = 12 generated index bytes.
    auto b = position_draw(frame, VertexMode::PreTransformed, Prim::LineStrip, 4);
    frame.draw(b);
    // C: NV2A with static constant bindings. D: NV2A with a relative-addressed program (3,072 bytes).
    const auto statics = static_program();
    auto c = nv2a_draw(frame, statics, 7);
    frame.draw(c);
    const auto relative = relative_program();
    auto d = nv2a_draw(frame, relative, 8);
    frame.draw(d);
    frame.end_pass(); frame.present();
    REQUIRE_MESSAGE(census.observe(frame, err), err);

    const size_t static_count = c.vertex_data->lowering().constants.size();
    REQUIRE(static_count > 0);
    REQUIRE(static_count < 192);
    const auto& slot = census.stats().peak_frame_slot;
    CHECK(slot.vertex_index_run_bytes == round_up_64(80) + round_up_64(6) + 64 +
          round_up_64(c.vertices.size) + round_up_64(d.vertices.size));
    CHECK(slot.nv2a_constant_bytes == round_up_64(16 * static_count) + 3072);
    CHECK(slot.generated_line_index_bytes == 12);
    CHECK(slot.fixed_vertex_uniform_bytes == 384);
    CHECK(slot.fragment_uniform_bytes == 4 * 64);
    CHECK(slot.slot_bytes == slot.vertex_index_run_bytes + slot.nv2a_constant_bytes + 64 + 384 + 256 + 16);
    CHECK(census.stats().peak_slot_bytes == slot.slot_bytes);
    std::ostringstream report; census.write_json(report);
    CHECK(report.str().find("\"nv2a_constant_bytes\":") != std::string::npos);
    CHECK(report.str().find("\"slot_bytes\":" + std::to_string(slot.slot_bytes)) != std::string::npos);
}

TEST_CASE("RHI census counts a line strip's generated indices and a split draw") {
    using namespace rhi;
    FrameCensus census; std::string err;
    FrameList frame; frame.begin_frame(1); frame.begin_pass({}, {});
    // 70,000 non-indexed line-strip vertices: 2*(70000-1)*2 bytes, and two pieces (spec M17-D5).
    auto strip = position_draw(frame, VertexMode::PreTransformed, Prim::LineStrip, 70000);
    frame.draw(strip);
    frame.end_pass(); frame.present();
    REQUIRE_MESSAGE(census.observe(frame, err), err);
    CHECK(census.stats().peak_frame_slot.generated_line_index_bytes == uint64_t(2) * (70000 - 1) * 2);
    CHECK(census.stats().split_draws == 1);
}

TEST_CASE("RHI census reuses an NV2A constant block only for the same program, lowering and non-zero generation") {
    using namespace rhi;
    FrameCensus census; std::string err;
    const auto statics = static_program();
    FrameList frame; frame.begin_frame(1); frame.begin_pass({}, {});
    for (const uint64_t generation : {5u, 5u, 5u, 0u, 0u, 6u}) {
        frame.draw(nv2a_draw(frame, statics, generation));
    }
    frame.end_pass(); frame.present();
    REQUIRE_MESSAGE(census.observe(frame, err), err);
    // Draws 2 and 3 repeat generation 5; generation 0 proves nothing; 6 differs from 0.
    CHECK(census.stats().nv2a_draws == 6);
    CHECK(census.stats().nv2a_constant_block_reuses == 2);
    // The next frame never reuses the previous frame's block.
    FrameList next; next.begin_frame(2); next.begin_pass({}, {});
    next.draw(nv2a_draw(next, statics, 6)); next.end_pass(); next.present();
    REQUIRE_MESSAGE(census.observe(next, err), err);
    CHECK(census.stats().nv2a_constant_block_reuses == 2);
}

TEST_CASE("RHI census records scenes per target size and the live target surfaces (M17-D3)") {
    using namespace rhi;
    FrameCensus census; std::string err;
    FrameList frame; frame.begin_frame(1);
    frame.create_texture(10, {TextureFormat::RGBA8, 320, 240, 1, TextureUsage::ColorTarget});
    frame.create_texture(11, {TextureFormat::D24S8, 320, 240, 1, TextureUsage::DepthTarget});
    frame.create_texture(12, {TextureFormat::RGBA8, 128, 128, 1, TextureUsage::ColorTarget});
    frame.begin_pass({}, {}); frame.end_pass();
    frame.begin_pass(Target{10, 11}, {}); frame.end_pass();
    frame.begin_pass(Target{10, 11}, {}); frame.end_pass();
    frame.begin_pass(Target{12, 0}, {}); frame.end_pass();
    frame.begin_pass({}, {}); frame.end_pass();
    frame.present();
    REQUIRE_MESSAGE(census.observe(frame, err), err);
    FrameList next; next.begin_frame(2);
    next.destroy_texture(10); next.destroy_texture(11);
    next.begin_pass({}, {}); next.end_pass(); next.present();
    REQUIRE_MESSAGE(census.observe(next, err), err);

    const auto& scenes = census.stats().scenes_per_target_size;
    using Size = std::pair<uint32_t, uint32_t>;
    REQUIRE(scenes.size() == 3);
    CHECK(scenes.at(Size{640, 480}).total_passes == 3);
    CHECK(scenes.at(Size{640, 480}).peak_passes_per_frame == 2);
    CHECK(scenes.at(Size{320, 240}).total_passes == 2);
    CHECK(scenes.at(Size{320, 240}).peak_passes_per_frame == 2);
    CHECK(scenes.at(Size{128, 128}).total_passes == 1);
    const auto& sizes = census.stats().target_sizes;
    REQUIRE(sizes.size() == 2);
    CHECK(sizes.at(Size{320, 240}).peak_live_color == 1);
    CHECK(sizes.at(Size{320, 240}).peak_live_depth == 1);
    CHECK(sizes.at(Size{128, 128}).peak_live_color == 1);
    CHECK(sizes.at(Size{128, 128}).peak_live_depth == 0);
    // 4 bytes a pixel for RGBA8 and D24S8 alike.
    CHECK(census.stats().peak_target_surface_bytes == uint64_t(320) * 240 * 4 * 2 + uint64_t(128) * 128 * 4);
    std::ostringstream report; census.write_json(report);
    CHECK(report.str().find("\"scenes_per_target_size\":[") != std::string::npos);
    CHECK(report.str().find("\"width\":320,\"height\":240") != std::string::npos);
}

namespace {
rhi::DrawCall mix_draw(rhi::FrameList& frame) {
    auto draw = position_draw(frame, rhi::VertexMode::FixedFunction, rhi::Prim::TriangleList, 3);
    draw.program.stages[0] = {rhi::StageOp::SelectArg1, rhi::StageArg::Texture, rhi::StageArg::Current,
                              rhi::StageOp::SelectArg1, rhi::StageArg::Texture, rhi::StageArg::Current};
    draw.textures[0].texture = 1;
    return draw;
}
}

TEST_CASE("RHI census windows count state changes between consecutive draws (S9)") {
    using namespace rhi;
    FrameCensus census(4096, {{1, 1}, {2, 2}, {5, 9}});
    std::string err;
    FrameList first; first.begin_frame(1);
    first.create_texture(1, {TextureFormat::RGBA8, 4, 4, 1});
    first.create_texture(2, {TextureFormat::RGBA8, 4, 4, 1});
    first.begin_pass({}, {});
    auto base = mix_draw(first);
    first.draw(base);                                   // no predecessor: counts as nothing but a new slot's block
    auto texture = mix_draw(first); texture.textures[0].texture = 2;
    first.draw(texture);                                // texture change only
    auto blend = mix_draw(first); blend.textures[0].texture = 2; blend.pipeline.blend_enable = true;
    first.draw(blend);                                  // blend change only
    auto depth = blend; depth.vertices = first.allocate(48); depth.pipeline.depth_enable = true;
    first.draw(depth);                                  // depth change only
    auto program = depth; program.vertices = first.allocate(48); program.program.lighting = true;
    first.draw(program);                                // program change only (the vertex uniforms are equal)
    auto uniforms = program; uniforms.vertices = first.allocate(48); uniforms.vertex_uniforms.material_diffuse[0] = 1;
    first.draw(uniforms);                               // uniform buffer change only
    first.end_pass(); first.present();
    REQUIRE_MESSAGE(census.observe(first, err), err);

    FrameList second; second.begin_frame(2); second.begin_pass({}, {});
    auto again = uniforms; again.vertices = second.allocate(48);
    second.draw(again);                                 // identical state, but a new frame writes a new block
    second.end_pass(); second.present();
    REQUIRE_MESSAGE(census.observe(second, err), err);

    const auto& windows = census.windows();
    REQUIRE(windows.size() == 3);
    CHECK(windows[0].first == 1); CHECK(windows[0].last == 1);
    CHECK(windows[0].frames == 1); CHECK(windows[0].draws == 6);
    CHECK(windows[0].mix.transitions == 5);
    CHECK(windows[0].mix.texture_changes == 1);
    CHECK(windows[0].mix.blend_changes == 1);
    CHECK(windows[0].mix.depth_changes == 1);
    CHECK(windows[0].mix.program_changes == 1);
    CHECK(windows[0].mix.uniform_buffer_changes == 2);  // the frame's first draw, and the material change
    CHECK(windows[1].frames == 1); CHECK(windows[1].draws == 1);
    CHECK(windows[1].mix.transitions == 1);             // across the frame boundary
    CHECK(windows[1].mix.texture_changes == 0);
    CHECK(windows[1].mix.program_changes == 0);
    CHECK(windows[1].mix.uniform_buffer_changes == 1);
    CHECK(windows[2].frames == 0); CHECK(windows[2].draws == 0);
    CHECK(census.stats().overall_mix.transitions == 6);
    CHECK(census.stats().overall_mix.uniform_buffer_changes == 3);
    std::ostringstream report; census.write_json(report);
    CHECK(report.str().find("\"windows\":[{\"first\":1,\"last\":1,\"frames\":1,\"draws\":6") != std::string::npos);
}

TEST_CASE("RHI census backend reports its windows") {
    const auto report = std::filesystem::temp_directory_path() /
        ("jsrf-rhi-census-windows-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".json");
    std::string err;
    auto backend = rhi::create_census_backend(report, err, {{1, 1}, {2, 9}});
    REQUIRE_MESSAGE(backend, err);
    REQUIRE(backend->execute(census_frame(1, true, true), err));
    backend->report_statistics();
    backend.reset();
    std::ifstream input(report);
    const std::string text{std::istreambuf_iterator<char>(input), {}};
    input.close();
    std::filesystem::remove(report);
    CHECK(text.find("\"windows\":[{\"first\":1,\"last\":1,\"frames\":1,\"draws\":1") != std::string::npos);
    CHECK(text.find("{\"first\":2,\"last\":9,\"frames\":0,\"draws\":0") != std::string::npos);
}

// ---- M17 Task 23: the full model (exact fragment blocks, uniform reuse, swizzled textures, patched families) ----
namespace {
// A FixedFunction draw that alpha-tests against `reference`: the stage family's fragment block holds the alpha field.
rhi::DrawCall alpha_test_draw(rhi::FrameList& frame, float reference) {
    auto draw = position_draw(frame, rhi::VertexMode::FixedFunction, rhi::Prim::TriangleList, 3);
    draw.program.alpha_test = rhi::CompareFunc::Greater;
    draw.pixel_uniforms.alpha_ref = reference;
    return draw;
}
}

TEST_CASE("RHI census full model sizes fragment blocks from the key's layout and reports reuse apart (M17-D5, D6)") {
    using namespace rhi;
    FrameCensus census; std::string err;
    FrameList frame; frame.begin_frame(1); frame.begin_pass({}, {});
    frame.draw(position_draw(frame, VertexMode::FixedFunction, Prim::TriangleList, 3));   // reads no fragment uniform
    frame.draw(position_draw(frame, VertexMode::FixedFunction, Prim::TriangleList, 3));
    frame.draw(alpha_test_draw(frame, 0.5f));    // alpha field: 16 bytes, a 64-byte block (miss)
    frame.draw(alpha_test_draw(frame, 0.5f));    // equal bytes (hit)
    frame.draw(alpha_test_draw(frame, 0.25f));   // other reference (miss)
    auto combiner = position_draw(frame, VertexMode::FixedFunction, Prim::TriangleList, 3);
    combiner.program.combiners = true;
    combiner.combiner.stage_count = 1;
    combiner.combiner.rgb_inputs[0] = 0x01000000;   // input A names register 1: the stage constant c0
    combiner.combiner.c0[0][0] = 0.5f;
    frame.draw(combiner);                        // another layout (miss)
    frame.end_pass(); frame.present();
    REQUIRE_MESSAGE(census.observe(frame, err), err);

    const auto& full = census.stats().full_slot;
    // S9's fragment figure is an upper bound (64 a draw, 576 for a combiner); the layout's is 64 only where a field
    // exists, and the combiner here reads one register.
    CHECK(census.stats().peak_frame_slot.fragment_uniform_bytes == 5 * 64 + 576);
    CHECK(full.peak_frame.vertex_index_run_bytes == 6 * 64);
    CHECK(full.peak_frame.fragment_uniform_bytes == 4 * 64);
    CHECK(full.peak_frame.fixed_vertex_uniform_bytes == 6 * 384);
    CHECK(full.peak_frame.nv2a_constant_bytes == 0);
    CHECK(full.peak_slot_bytes == 6 * 64 + 4 * 64 + 6 * 384 + 16);
    // Reuse is separate: five fixed blocks and one fragment block need not be written or reserved again.
    CHECK(full.reuse.fixed.blocks == 6); CHECK(full.reuse.fixed.hits == 5);
    CHECK(full.reuse.fixed.bytes == 6 * 384); CHECK(full.reuse.fixed.hit_bytes == 5 * 384);
    CHECK(full.reuse.fragment.blocks == 4); CHECK(full.reuse.fragment.hits == 1);
    CHECK(full.reuse.fragment.hit_bytes == 64);
    CHECK(full.reuse.nv2a.blocks == 0);
    CHECK(full.peak_slot_bytes_with_reuse == full.peak_slot_bytes - 5 * 384 - 64);
    std::ostringstream report; census.write_json(report);
    CHECK(report.str().find("\"full_model\":{") != std::string::npos);
    CHECK(report.str().find("\"peak_slot_bytes_with_reuse\":" + std::to_string(full.peak_slot_bytes_with_reuse)) !=
          std::string::npos);
}

TEST_CASE("RHI census full model never reuses a block across frames and reuses NV2A constants by generation") {
    using namespace rhi;
    FrameCensus census; std::string err;
    const auto statics = static_program();
    for (uint64_t number = 1; number <= 2; ++number) {
        FrameList frame; frame.begin_frame(number); frame.begin_pass({}, {});
        for (const uint64_t generation : {5u, 5u, 6u}) frame.draw(nv2a_draw(frame, statics, generation));
        frame.draw(alpha_test_draw(frame, 0.5f));
        frame.end_pass(); frame.present();
        REQUIRE_MESSAGE(census.observe(frame, err), err);
    }
    const auto& reuse = census.stats().full_slot.reuse;
    CHECK(reuse.nv2a.blocks == 6);
    CHECK(reuse.nv2a.hits == 2);            // the second draw of each frame; the next frame starts again
    CHECK(reuse.fixed.blocks == 2);
    CHECK(reuse.fixed.hits == 0);
    CHECK(reuse.fragment.blocks == 2);
    CHECK(reuse.fragment.hits == 0);
}

TEST_CASE("RHI census full model windows carry the full slot peak and the reuse") {
    using namespace rhi;
    FrameCensus census(4096, {{1, 1}, {2, 2}});
    std::string err;
    FrameList frame; frame.begin_frame(1); frame.begin_pass({}, {});
    frame.draw(alpha_test_draw(frame, 0.5f)); frame.draw(alpha_test_draw(frame, 0.5f));
    frame.end_pass(); frame.present();
    REQUIRE_MESSAGE(census.observe(frame, err), err);
    const auto& windows = census.windows();
    CHECK(windows[0].full_peak.fragment_uniform_bytes == 128);
    CHECK(windows[0].full_peak_slot_bytes == 2 * 64 + 2 * 384 + 2 * 64 + 16);
    CHECK(windows[0].full_peak_slot_bytes_with_reuse == windows[0].full_peak_slot_bytes - 384 - 64);
    CHECK(windows[0].reuse.fragment.hits == 1);
    CHECK(windows[1].full_peak_slot_bytes == 0);
}

namespace {
rhi::FrameList texture_frame(uint64_t number) {
    rhi::FrameList frame; frame.begin_frame(number);
    return frame;
}
// One draw that samples texture `id` at stage 0.
void draw_with_texture(rhi::FrameList& frame, rhi::TextureId id) {
    frame.begin_pass({}, {});
    auto draw = position_draw(frame, rhi::VertexMode::FixedFunction, rhi::Prim::TriangleList, 3);
    draw.program.stages[0] = {rhi::StageOp::SelectArg1, rhi::StageArg::Texture, rhi::StageArg::Current,
                              rhi::StageOp::SelectArg1, rhi::StageArg::Texture, rhi::StageArg::Current};
    draw.textures[0].texture = id;
    frame.draw(draw);
    frame.end_pass();
}
void update_level0(rhi::FrameList& frame, rhi::TextureId id, size_t bytes) {
    const std::vector<uint8_t> pixels(bytes, 0x7F);
    frame.update_texture(id, 0, pixels.data(), pixels.size());
}
}

TEST_CASE("RHI census full model keeps a swizzled revision until the frames that read it retire (M17-D7)") {
    using namespace rhi;
    FrameCensus census; std::string err;
    {   // Frame 1: an 8x8 RGBA8 chain of 4 levels (85 pixels, 340 bytes, a 384-byte allocation) and a 4x4 BC1 (64).
        auto frame = texture_frame(1);
        frame.create_texture(1, {TextureFormat::RGBA8, 8, 8, 4});
        frame.create_texture(2, {TextureFormat::BC1, 4, 4, 1});
        draw_with_texture(frame, 1);
        frame.present();
        REQUIRE_MESSAGE(census.observe(frame, err), err);
    }
    CHECK(census.stats().texture_arena.peak_live_bytes == 384 + 64);
    CHECK(census.stats().texture_arena.peak_bytes == 384 + 64);
    CHECK(census.stats().texture_arena.peak_live_images == 2);
    {   // Frame 2: texture 1 was read by frame 1, which may still be on the GPU: the update is a new revision.
        auto frame = texture_frame(2);
        update_level0(frame, 1, 256);
        frame.present();
        REQUIRE_MESSAGE(census.observe(frame, err), err);
    }
    CHECK(census.stats().texture_arena.peak_bytes == 384 + 64 + 384);
    CHECK(census.stats().texture_arena.peak_images == 3);
    CHECK(census.stats().texture_arena.cow_revisions == 1);
    {   // Frame 3 reads the new revision.
        auto frame = texture_frame(3);
        draw_with_texture(frame, 1);
        frame.present();
        REQUIRE_MESSAGE(census.observe(frame, err), err);
    }
    {   // Frame 4: frame 1's revision is retired (frame N releases epoch N-3), then frame 3's reader forces another.
        auto frame = texture_frame(4);
        update_level0(frame, 1, 256);
        frame.present();
        REQUIRE_MESSAGE(census.observe(frame, err), err);
    }
    CHECK(census.stats().texture_arena.cow_revisions == 2);
    CHECK(census.stats().texture_arena.peak_bytes == 384 + 64 + 384);   // not three revisions at once
    CHECK(census.stats().texture_arena.peak_live_bytes == 384 + 64);
    std::ostringstream report; census.write_json(report);
    CHECK(report.str().find("\"texture_arena\":{") != std::string::npos);
    CHECK(report.str().find("\"peak_bytes\":" + std::to_string(384 + 64 + 384)) != std::string::npos);
}

TEST_CASE("RHI census full model updates an unread texture in place and holds a destroyed one while it is in flight") {
    using namespace rhi;
    FrameCensus census; std::string err;
    auto first = texture_frame(1);
    first.create_texture(1, {TextureFormat::RGBA8, 8, 8, 1});
    update_level0(first, 1, 256);          // never drawn: in place, twice
    update_level0(first, 1, 256);
    draw_with_texture(first, 1);
    first.present();
    REQUIRE_MESSAGE(census.observe(first, err), err);
    CHECK(census.stats().texture_arena.cow_revisions == 0);
    auto second = texture_frame(2);
    second.destroy_texture(1);                              // frame 1 may still read it
    second.create_texture(2, {TextureFormat::RGBA8, 8, 8, 1});
    second.present();
    REQUIRE_MESSAGE(census.observe(second, err), err);
    CHECK(census.stats().texture_arena.peak_live_bytes == 256);
    CHECK(census.stats().texture_arena.peak_bytes == 512);
    CHECK(census.stats().texture_arena.peak_images == 2);
}

TEST_CASE("RHI census full model counts a non-power-of-two sampled texture the renderer would refuse, and no target") {
    using namespace rhi;
    FrameCensus census; std::string err;
    auto frame = texture_frame(1);
    frame.create_texture(1, {TextureFormat::RGBA8, 3, 2, 1});     // padded to 4x2: 32 bytes, a 64-byte allocation
    frame.create_texture(2, {TextureFormat::RGBA8, 64, 64, 1, TextureUsage::ColorTarget});
    frame.present();
    REQUIRE_MESSAGE(census.observe(frame, err), err);
    CHECK(census.stats().texture_arena.sampled_creates == 1);
    CHECK(census.stats().texture_arena.non_power_of_two_creates == 1);
    CHECK(census.stats().texture_arena.peak_bytes == 64);
}

TEST_CASE("RHI census full model counts the bank's programs and the patched families (M17-D10)") {
    using namespace rhi;
    FrameCensus census; std::string err;
    const auto statics = static_program();
    FrameList frame; frame.begin_frame(1); frame.begin_pass({}, {});
    auto a = position_draw(frame, VertexMode::FixedFunction, Prim::TriangleList, 3);
    frame.draw(a);                                          // fixed vertex key, stage fragment key
    auto blended = a; blended.pipeline.blend_enable = true;
    blended.pipeline.src = BlendFactor::SrcAlpha; blended.pipeline.dst = BlendFactor::OneMinusSrcAlpha;
    frame.draw(blended);                                    // same keys, a second blend: one more patched fragment
    auto wide = position_draw(frame, VertexMode::FixedFunction, Prim::TriangleList, 3);
    wide.layout.stride = 32; wide.layout.count = 2;
    wide.layout.attributes[1] = {AttribSlot::Diffuse, AttribType::Float4, 16};
    wide.vertices = frame.allocate(3 * 32);
    frame.draw(wide);                                       // another layout of the fixed program: one more patched vertex
    frame.draw(nv2a_draw(frame, statics, 1));               // a strict NV2A program
    auto combiner = a; combiner.program.combiners = true;
    frame.draw(combiner);                                   // a combiner fragment key
    frame.end_pass(); frame.present();
    REQUIRE_MESSAGE(census.observe(frame, err), err);

    const auto& patched = census.stats().patched;
    CHECK(patched.nv2a_strict_keys == 1);
    CHECK(patched.nv2a_bounded_keys == 0);
    CHECK(patched.stage_keys == 1);
    CHECK(patched.combiner_keys == 1);
    CHECK(patched.vertex_keys == patched.nv2a_strict_keys + patched.nv2a_bounded_keys + patched.fixed_keys);
    CHECK(patched.fragment_keys == patched.stage_keys + patched.combiner_keys);
    CHECK(patched.fixed_keys >= 1);
    // Vertex: (fixed key, layout a), (fixed key, layout wide), the NV2A program at its layout, and the combiner draw's
    // own fixed key at layout a (a combiner reads every output, so its vertex program is not the stage one,
    // FixedVertexKey::stage_fragment).
    CHECK(patched.patched_vertex == 4);
    // Fragment: (stage, opaque), (stage, blend), (combiner, opaque); the NV2A draw adds (stage, opaque) again.
    CHECK(patched.patched_fragment == 3);
    CHECK(patched.peak_frame_patched_vertex == 4);
    CHECK(patched.peak_frame_patched_fragment == 3);
    CHECK(patched.compat_added_fragment_keys == 0);
    std::ostringstream report; census.write_json(report);
    CHECK(report.str().find("\"patched_families\":{") != std::string::npos);
    CHECK(report.str().find("\"patched_vertex\":4") != std::string::npos);
}

TEST_CASE("RHI census full model counts the fragment keys only --gxm-gles2-compat adds (M17-D10)") {
    using namespace rhi;
    FrameCensus census; std::string err;
    auto frame = texture_frame(1);
    frame.create_texture(1, {TextureFormat::RGBA8, 8, 8, 2});      // 2 of 4 levels: a partial chain
    frame.begin_pass({}, {});
    auto draw = position_draw(frame, VertexMode::FixedFunction, Prim::TriangleList, 3);
    draw.program.stages[0] = {StageOp::SelectArg1, StageArg::Texture, StageArg::Current,
                              StageOp::SelectArg1, StageArg::Texture, StageArg::Current};
    draw.textures[0].texture = 1;
    draw.textures[0].sampler.lod_bias = 0.5f;                      // compat samples level 0 only and drops the bias
    frame.draw(draw);
    frame.end_pass(); frame.present();
    REQUIRE_MESSAGE(census.observe(frame, err), err);
    CHECK(census.stats().patched.fragment_keys == 1);
    CHECK(census.stats().patched.compat_added_fragment_keys == 1);
}

TEST_CASE("RHI census counts the vertices the SGX's reuse FIFO shades, as drawn and with the triangles reordered") {
    using namespace rhi;
    FrameList frame;
    frame.begin_frame(1);
    frame.begin_pass({}, {});
    DrawCall draw;
    draw.layout.stride = 16; draw.layout.count = 1;
    draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float4, 0};
    draw.vertices = frame.allocate(64 * 16);
    // An indexed list whose triangles come in a poor order: a 4 x 5 grid of quads, its triangles shuffled.
    std::vector<std::array<uint16_t, 3>> tris;
    for (uint16_t y = 0; y < 5; ++y)
        for (uint16_t x = 0; x < 4; ++x) {
            const uint16_t a = uint16_t(y * 5 + x), b = uint16_t(a + 1), c = uint16_t(a + 5), d = uint16_t(c + 1);
            tris.push_back({a, c, b});
            tris.push_back({b, c, d});
        }
    std::mt19937 rng(3);
    std::shuffle(tris.begin(), tris.end(), rng);
    std::vector<uint16_t> list;
    for (const auto& t : tris) list.insert(list.end(), t.begin(), t.end());
    draw.indices = frame.append(list.data(), list.size() * 2);
    draw.prim = Prim::TriangleList; draw.first = 0; draw.count = uint32_t(list.size());
    frame.draw(draw);
    // A non-indexed strip: every vertex shaded, nothing to reorder.
    DrawCall strip = draw;
    strip.indices = {};
    strip.prim = Prim::TriangleStrip; strip.count = 6;
    frame.draw(strip);
    frame.end_pass(); frame.present();
    FrameCensus census;
    std::string err;
    REQUIRE(census.observe(frame, err));
    const auto& shading = census.stats().shading;
    const FrameCensusShading& indexed = shading[size_t(FrameCensusShadingKind::IndexedList)];
    CHECK(indexed.draws == 1);
    CHECK(indexed.triangles == 40);
    CHECK(indexed.shaded == shaded_vertices(list.data(), list.size()));
    std::vector<uint16_t> reordered = list;
    optimize_for_reuse(reordered.data(), reordered.size());
    CHECK(indexed.shaded_reordered == shaded_vertices(reordered.data(), reordered.size()));
    CHECK(indexed.shaded_reordered < indexed.shaded);
    const FrameCensusShading& plain = shading[size_t(FrameCensusShadingKind::PlainStrip)];
    CHECK(plain.draws == 1);
    CHECK(plain.triangles == 4);
    CHECK(plain.shaded == 6);
    CHECK(plain.shaded_reordered == 6);
    std::ostringstream report; census.write_json(report);
    CHECK(report.str().find("\"shading\":{\"indexed_list\":{\"draws\":1") != std::string::npos);
}

// Spec M27-D1: the vertex shading each program family does. The GPU's vertex time is the vertices it shades times the
// program's cost, and an NV2A program costs tens of times a fixed-function one, so the census splits the shaded
// vertices (the reuse FIFO's count, as drawn) by the family and lowering the renderer's key names.
TEST_CASE("RHI census splits the shaded vertices by vertex program family and lowering") {
    using namespace rhi;
    FrameCensus census(4096, {{1, 1}});
    std::string err;
    const auto statics = static_program();
    FrameList frame; frame.begin_frame(1); frame.begin_pass({}, {});
    frame.draw(position_draw(frame, VertexMode::FixedFunction, Prim::TriangleList, 3));
    frame.draw(position_draw(frame, VertexMode::PreTransformed, Prim::TriangleStrip, 4));
    frame.draw(nv2a_draw(frame, statics, 1, 6));            // its attributes are not proved bounded: strict
    frame.end_pass(); frame.present();
    REQUIRE_MESSAGE(census.observe(frame, err), err);

    const FrameCensusVertexFamilies& families = census.stats().vertex_families;
    CHECK(families.fixed.draws == 2);
    CHECK(families.fixed.shaded == 3 + 4);
    CHECK(families.nv2a_strict.draws == 1);
    CHECK(families.nv2a_strict.shaded == 6);
    CHECK(families.nv2a_bounded.draws == 0);
    CHECK(families.nv2a_bounded.shaded == 0);
    const FrameCensusVertexFamilies& window = census.windows().at(0).vertex_families;
    CHECK(window.fixed.shaded == 7);
    CHECK(window.nv2a_strict.shaded == 6);
    std::ostringstream report; census.write_json(report);
    CHECK(report.str().find("\"vertex_families\":{\"fixed\":{\"draws\":2,\"shaded\":7},\"nv2a_strict\":{\"draws\":1,"
                            "\"shaded\":6},\"nv2a_bounded\":{\"draws\":0,\"shaded\":0}}") != std::string::npos);
}

// Spec M18-D4.16: the census's culling test. A draw whose every vertex lies outside one plane of the clip volume
// (x > w, x < -w, y > w, y < -w, z < 0, z > w) draws no pixel, but the GPU shades its vertices before it culls the
// triangles (the SDK's GPU checklist: culling after shading). The census counts such draws and the vertices they shade.
TEST_CASE("RHI census counts the draws wholly outside one clip plane and the vertices they shade") {
    using namespace rhi;
    FrameList frame;
    frame.begin_frame(1);
    frame.begin_pass({}, {});
    // Fixed function with an identity WORLD x VIEW x PROJECTION: clip = (x, y, z, 1).
    const auto fixed_draw = [&frame](std::vector<std::array<float, 3>> positions) {
        DrawCall draw;
        draw.program.vertex = VertexMode::FixedFunction;
        for (int i = 0; i < 4; ++i) draw.vertex_uniforms.world_view_proj[i * 5] = 1.0f;
        draw.layout.stride = 12; draw.layout.count = 1;
        draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float3, 0};
        draw.vertices = frame.append(positions.data(), positions.size() * 12);
        draw.prim = Prim::TriangleList; draw.first = 0; draw.count = uint32_t(positions.size());
        frame.draw(draw);
    };
    fixed_draw({{0, 0, 0.5f}, {0.5f, 0, 0.5f}, {0, 0.5f, 0.5f}});             // inside
    fixed_draw({{2, 0, 0.5f}, {3, 0, 0.5f}, {2, 0.5f, 0.5f}});             // x > w at every vertex
    fixed_draw({{-2, 0, 0.5f}, {2, 0, 0.5f}, {0, 3, 0.5f}});               // crosses the screen: drawn
    fixed_draw({{0, 0, -1}, {0.5f, 0, -1}, {0, 0.5f, -2}, {0, 0, -1}, {1, 1, -1}, {1, 0, -3}});   // behind the near plane
    // An NV2A draw whose program moves v0 to oPos: window x 1000 on a 640-wide target, right of the screen.
    namespace xt = xshader_test;
    xt::Fields position;
    position.mac = xt::kMacMov;
    position.a_mux = xt::kMuxInput;
    position.out_mask = 15;
    position.out_address = xt::output_address(0);
    position.final = 1;
    const std::vector<uint32_t> words = xt::program({xt::encode(position)});
    std::string reason;
    auto shader = VertexProgramSnapshot::create_microcode(words.data(), words.size(), {}, reason);
    REQUIRE_MESSAGE(bool(shader), reason);
    float constants[192][4] = {};
    DrawCall nv2a;
    nv2a.program.vertex = VertexMode::Nv2a;
    nv2a.vertex_data = VertexDrawData::create(shader, constants, 640, 480, 1.0f, reason);
    REQUIRE_MESSAGE(bool(nv2a.vertex_data), reason);
    nv2a.layout.stride = 16; nv2a.layout.count = 1;
    nv2a.layout.attributes[0] = {AttribSlot::Position, AttribType::Float4, 0};
    const float window[3][4] = {{1000, 100, 0.5f, 1}, {1100, 100, 0.5f, 1}, {1000, 200, 0.5f, 1}};
    nv2a.vertices = frame.append(window, sizeof window);
    nv2a.prim = Prim::TriangleList; nv2a.first = 0; nv2a.count = 3;
    frame.draw(nv2a);
    frame.end_pass(); frame.present();

    FrameCensus census;
    std::string err;
    REQUIRE(census.observe(frame, err));
    const FrameCensusCulling& culling = census.stats().culling;
    CHECK(culling.draws == 5);
    CHECK(culling.unknown == 0);
    CHECK(culling.outside == 3);
    CHECK(culling.shaded == 3 + 3 + 3 + 6 + 3);
    CHECK(culling.outside_shaded == 3 + 6 + 3);
    std::ostringstream report; census.write_json(report);
    CHECK(report.str().find("\"culling\":{\"draws\":5,\"outside\":3,\"unknown\":0,\"shaded\":18,\"outside_shaded\":12}") !=
          std::string::npos);
}

// The SDK's GPU checklist: a primitive whose program discards, followed by one that does not (opaque or blended),
// makes the ISP flush all ("flush all": a stall until the flushed pixels are shaded). The census counts these
// switches with the renderer's own decisions: a draw discards when its compiled alpha compare (the key's
// certified_alpha) is not Always and it runs a fragment program (spec M18-D4.14, D4.15).
TEST_CASE("RHI census counts the pass-type switches from discard to opaque or blended that flush the ISP") {
    using namespace rhi;
    FrameList frame;
    frame.begin_frame(1);
    frame.begin_pass({}, {});
    const auto add = [&frame](CompareFunc alpha, bool blend) {
        DrawCall draw;
        draw.program.vertex = VertexMode::PreTransformed;
        draw.program.stages[0] = {StageOp::SelectArg1, StageArg::Diffuse, StageArg::Current,
                                  StageOp::SelectArg1, StageArg::Diffuse, StageArg::Current};
        draw.program.alpha_test = alpha;
        if (blend) {
            draw.pipeline.blend_enable = true;
            draw.pipeline.src = BlendFactor::SrcAlpha;
            draw.pipeline.dst = BlendFactor::OneMinusSrcAlpha;
        }
        draw.layout.stride = 16; draw.layout.count = 1;
        draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float4, 0};
        const float vertices[3][4] = {{0, 0, 0.5f, 1}, {0.5f, 0, 0.5f, 1}, {0, 0.5f, 0.5f, 1}};
        draw.vertices = frame.append(vertices, sizeof vertices);
        draw.prim = Prim::TriangleList; draw.first = 0; draw.count = 3;
        frame.draw(draw);
    };
    add(CompareFunc::Always, false);    // opaque
    add(CompareFunc::Greater, false);   // masked
    add(CompareFunc::Always, false);    // opaque: a flush
    add(CompareFunc::Greater, false);   // masked
    add(CompareFunc::Greater, true);    // masked (discard wins over blend)
    add(CompareFunc::Always, true);     // blended: a flush
    frame.end_pass(); frame.present();
    FrameCensus census;
    std::string err;
    REQUIRE(census.observe(frame, err));
    const FrameCensusPassTypes& types = census.stats().pass_types;
    CHECK(types.opaque == 2);
    CHECK(types.masked == 3);
    CHECK(types.blended == 1);
    CHECK(types.no_fragment == 0);
    CHECK(types.flush_all == 2);
    CHECK(types.sorted_flush_all == 1);   // opaque, then masked, then blended: one switch, masked to blended
    std::ostringstream report; census.write_json(report);
    CHECK(report.str().find("\"pass_types\":{\"opaque\":2,\"masked\":3,\"blended\":1,\"no_fragment\":0,"
                            "\"flush_all\":2,\"sorted_flush_all\":1}") != std::string::npos);
}
