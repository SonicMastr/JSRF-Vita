#include <doctest/doctest.h>
#include <rhi/frame_census.h>
#include <sstream>
#include <rhi/vertex_payload.h>
#include "../xshader/microcode_builder.h"
#include <cstring>
#include <limits>
#include <chrono>
#include <fstream>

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
