#include <doctest/doctest.h>
#include "gxm/vertex_bank.h"
#include "gxm/fixed_vertices.h"
#include "gxm/vertex_keys.h"
#include "gxm/diagnostic_support.h"
#include "../xshader/microcode_builder.h"

namespace {
std::vector<uint32_t> vertex_words() {
    xshader_test::Fields position;
    position.mac = xshader_test::kMacMov; position.a_mux = xshader_test::kMuxInput;
    position.input = 3; position.out_mask = 15; position.out_address = 0;
    auto color = position; color.input = 7; color.out_address = xshader_test::output_address(3); color.final = 1;
    return xshader_test::program({xshader_test::encode(position), xshader_test::encode(color), xshader_test::encode({})});
}
TEST_CASE("GXM vertex bank layout and fragment pairs have a copied bounded preflight registry") {
    rhi::GxmVertexBankEntry entry;
    rhi::gxm::VertexKey key; key.entry = &entry; key.bindings.stride = 32;
    key.bindings.count = 1; key.bindings.attributes[0] = {3,0,rhi::AttribType::Float4,1};
    rhi::gxm::VertexKeys live;
    REQUIRE(live.add(key)); CHECK(live.size() == 1);
    CHECK(live.add(key) == std::optional<unsigned>{0});
    auto proposed = live;
    for (unsigned i = 1; i < rhi::gxm::kMaxVertexPrograms; ++i) {
        auto changed = key; changed.bindings.stride = uint16_t(32+i);
        REQUIRE(proposed.add(changed) == std::optional<unsigned>{i});
    }
    auto extra = key; extra.fragment = rhi::gxm::VertexFragment::Point;
    CHECK_FALSE(proposed.add(extra)); CHECK(proposed.size() == rhi::gxm::kMaxVertexPrograms);
    CHECK(live.size() == 1); CHECK(live.add(extra) == std::optional<unsigned>{1});
    extra = key; extra.blend.mask = 7;
    CHECK(live.add(extra) == std::optional<unsigned>{2});
    extra = key; extra.bindings.attributes[0].stream = 1;
    CHECK(live.add(extra) == std::optional<unsigned>{3});
}
}
TEST_CASE("GXM fixed defaults and compact bindings preserve typed attributes without expansion") {
    using namespace rhi;
    const auto defaults=gxm::fixed_vertex_defaults();
    CHECK(defaults[0]==std::array<float,4>{0,0,0,1});
    CHECK(defaults[1]==std::array<float,4>{0,0,0,0});
    CHECK(defaults[2]==std::array<float,4>{1,1,1,1});
    CHECK(defaults[3]==std::array<float,4>{0,0,0,0});
    for (unsigned i=4;i<8;++i) CHECK(defaults[i]==std::array<float,4>{0,0,0,1});
    CHECK(defaults[8][0]==1);
    VertexLayout layout{}; layout.stride=25; layout.count=2;
    layout.attributes[0]={AttribSlot::Position,AttribType::Float3,1};
    layout.attributes[1]={AttribSlot::Diffuse,AttribType::UByte4Norm,17};
    gxm::VertexBindingPlan plan; std::string reason;
    REQUIRE(gxm::fixed_vertex_binding_plan(layout,plan,reason));
    CHECK(plan.stride==25); REQUIRE(plan.count==9);
    CHECK(plan.attributes[0].stream==0); CHECK(plan.attributes[0].offset==1);
    CHECK(plan.attributes[0].type==AttribType::Float3);
    CHECK(plan.attributes[2].stream==0); CHECK(plan.attributes[2].type==AttribType::UByte4Norm);
    for (unsigned i : {1u,3u,4u,5u,6u,7u,8u}) {
        CHECK(plan.attributes[i].stream==1);
        CHECK(plan.attributes[i].offset==gxm::kFixedDefaultsOffset+16*i);
    }
    auto bad=layout; bad.attributes[1].slot=AttribSlot::Position;
    CHECK_FALSE(gxm::fixed_vertex_binding_plan(bad,plan,reason)); CHECK(plan.count==0);
    bad=layout; bad.attributes[0].offset=20;
    CHECK_FALSE(gxm::fixed_vertex_binding_plan(bad,plan,reason));
    bad=layout; bad.attributes[1].slot=AttribSlot::PointSize;
    CHECK_FALSE(gxm::fixed_vertex_binding_plan(bad,plan,reason));
    bad.attributes[1].type=AttribType::Float1;
    CHECK(gxm::fixed_vertex_binding_plan(bad,plan,reason));
    gxm::VertexKey fixed; fixed.fixed_function=true; fixed.bindings=plan;
    auto native=fixed; native.fixed_function=false;
    CHECK_FALSE(fixed==native);
    gxm::VertexKeys keys;
    REQUIRE(keys.add(fixed)==0); REQUIRE(keys.add(native)==1);
    for (unsigned i=2;i<32;++i) { fixed.bindings.stride=uint16_t(25+i); REQUIRE(keys.add(fixed)==i); }
    fixed.bindings.stride=100; auto proposed=keys;
    CHECK_FALSE(proposed.add(fixed)); CHECK(keys.size()==32); CHECK(keys.add(native)==1);
}
TEST_CASE("GXM vertex bank matches every owned word rather than decoded instructions") {
    auto words = vertex_words();
    alignas(16) const uint8_t gxp[32]{};
    const rhi::GxmVertexBankEntry entries[] = {{nullptr,words.size(),gxp,sizeof gxp},
        {words.data(),words.size(),nullptr,sizeof gxp}, {words.data(),words.size(),gxp,sizeof gxp}};
    const rhi::GxmVertexBank bank{entries,3};
    std::string reason;
    auto snapshot = rhi::VertexProgramSnapshot::create_microcode(words.data(),words.size(),{},reason);
    REQUIRE_MESSAGE(bool(snapshot),reason);
    CHECK(rhi::gxm::match_vertex_bank(bank,*snapshot) == &entries[2]);
    CHECK_FALSE(rhi::gxm::match_vertex_bank({},*snapshot));
    auto different = words; different.back() ^= 0x80000000u;
    auto other = rhi::VertexProgramSnapshot::create_microcode(different.data(),different.size(),{},reason);
    REQUIRE(bool(other)); REQUIRE(other->program().code.size() == snapshot->program().code.size());
    CHECK_FALSE(rhi::gxm::match_vertex_bank(bank,*other));
    auto no_words = rhi::VertexProgramSnapshot::create(snapshot->program(),{},reason);
    REQUIRE(bool(no_words)); CHECK_FALSE(rhi::gxm::match_vertex_bank(bank,*no_words));
}
TEST_CASE("GXM vertex bank lookup cache releases deleted shaders and checks replacement ownership") {
    const auto words = vertex_words(); alignas(16) const uint8_t gxp[32]{};
    const rhi::GxmVertexBankEntry entry{words.data(),words.size(),gxp,sizeof gxp};
    const rhi::GxmVertexBank bank{&entry,1};
    rhi::gxm::VertexBankMatches cache;
    std::string reason;
    auto snapshot = rhi::VertexProgramSnapshot::create_microcode(words.data(),words.size(),{},reason);
    REQUIRE(bool(snapshot)); std::weak_ptr<const rhi::VertexProgramSnapshot> lifetime = snapshot;
    CHECK(cache.match(bank,snapshot) == &entry); CHECK(cache.match(bank,snapshot) == &entry);
    CHECK_FALSE(cache.match({},snapshot)); CHECK(cache.match(bank,snapshot) == &entry);
    snapshot.reset(); CHECK(lifetime.expired()); // lookup cache must not retain source/IR allocations
    auto changed = words; changed.back() ^= 0x80000000u;
    auto replacement = rhi::VertexProgramSnapshot::create_microcode(changed.data(),changed.size(),{},reason);
    REQUIRE(bool(replacement)); CHECK_FALSE(cache.match(bank,replacement));
}
TEST_CASE("GXM vertex bank maps compact inputs and supplies undeclared float4 zero without expansion") {
    const auto words = vertex_words();
    xshader::VertexGlslLimits limits; limits.declared_inputs = uint16_t(1u << 3);
    std::string reason;
    auto snapshot = rhi::VertexProgramSnapshot::create_microcode(words.data(),words.size(),limits,reason);
    REQUIRE(bool(snapshot)); CHECK(snapshot->lowered().inputs == std::vector<uint8_t>{3});
    rhi::VertexLayout layout{}; layout.stride = 21; layout.count = 1;
    layout.attributes[0] = {rhi::AttribSlot::Position,rhi::AttribType::Float3,1};
    rhi::gxm::VertexBindingPlan plan;
    REQUIRE_MESSAGE(rhi::gxm::vertex_binding_plan(*snapshot,layout,plan,reason),reason);
    REQUIRE(plan.count == 2); CHECK(plan.stride == 21);
    CHECK(plan.attributes[0].input == 3); CHECK(plan.attributes[0].stream == 0);
    CHECK(plan.attributes[0].type == rhi::AttribType::Float3); CHECK(plan.attributes[0].offset == 1);
    CHECK(plan.attributes[1].input == 7); CHECK(plan.attributes[1].stream == 1);
    CHECK(plan.attributes[1].type == rhi::AttribType::Float4); CHECK(plan.attributes[1].offset == 0);
    auto changed = plan; changed.stride = 25; CHECK_FALSE(changed == plan);
    changed = plan; changed.attributes[0].type = rhi::AttribType::UByte4Norm; CHECK_FALSE(changed == plan);
    changed = plan; changed.attributes[0].offset = 2; CHECK_FALSE(changed == plan);
    changed = plan; changed.attributes[1].stream = 0; CHECK_FALSE(changed == plan);
    CHECK(plan == plan);
    layout.attributes[0].offset = 20;
    CHECK_FALSE(rhi::gxm::vertex_binding_plan(*snapshot,layout,plan,reason)); CHECK(plan.count == 0);
    layout.attributes[0].offset = 1; layout.attributes[0].slot = rhi::AttribSlot::Diffuse;
    CHECK_FALSE(rhi::gxm::vertex_binding_plan(*snapshot,layout,plan,reason));
}
TEST_CASE("GXM vertex bank entry lowers target conversion and UV scaling in native Cg") {
    const auto words = vertex_words(); xshader::Program program; std::string reason;
    REQUIRE(xshader::decode(words.data(),words.size(),program,reason));
    xshader::VertexCg cg;
    REQUIRE_MESSAGE(rhi::gxm::build_vertex_cg(program,cg,reason),reason);
    CHECK(cg.inputs == std::vector<uint8_t>{3,7}); CHECK(cg.auxiliary_outputs);
    CHECK(cg.source.find("nv_input_3 : ATTR3") != std::string::npos);
    CHECK(cg.source.find("nv_input_7 : ATTR7") != std::string::npos);
    CHECK(cg.source.find("uniform float4 rhi_target;") != std::string::npos);
    CHECK(cg.source.find("uniform float2 rhi_uv_scale_3;") != std::string::npos);
    CHECK(cg.source.find("window.z / rhi_target.z") != std::string::npos);
    CHECK(cg.source.find("floor(abs(window.xy * 16.0))") != std::string::npos);
    CHECK(cg.source.find("nv_uv3.xy *= rhi_uv_scale_3;") != std::string::npos);
    CHECK(cg.source.find("nv2a_vertex(") != std::string::npos);
    CHECK(cg.source.find("vec4") == std::string::npos);
    CHECK(cg.source.find(" : POSITION") != std::string::npos);
}
TEST_CASE("GXM vertex bank Cg keeps the M16 named constants its runtime binds by name") {
    // vertex_programs_vita.cpp finds nv_constant_<slot> and nv_constants by name and writes them into the default
    // uniform buffer, so this diagnostic bank keeps them out of M17's BUFFER[0] (M17-D6 is the M17 wrapper's layout).
    xshader_test::Fields position;
    position.mac = xshader_test::kMacMov; position.a_mux = xshader_test::kMuxInput;
    position.input = 3; position.out_mask = 15; position.out_address = 0;
    xshader_test::Fields color;
    color.mac = xshader_test::kMacMov; color.a_mux = xshader_test::kMuxConstant; color.constant = 100;
    color.out_mask = 15; color.out_address = xshader_test::output_address(3); color.final = 1;
    const auto words = xshader_test::program({xshader_test::encode(position), xshader_test::encode(color)});
    xshader::Program program; std::string reason;
    REQUIRE(xshader::decode(words.data(),words.size(),program,reason));
    xshader::VertexCg cg;
    REQUIRE_MESSAGE(rhi::gxm::build_vertex_cg(program,cg,reason),reason);
    CHECK(cg.source.find("uniform float4 nv_constant_100;") != std::string::npos);   // biased slot: c[4]
    CHECK(cg.source.find("BUFFER[") == std::string::npos);
    CHECK(cg.source.find("#pragma") == std::string::npos);
}
TEST_CASE("GXM vertex bank diagnostic admits owned compact NV2A draws while retaining pipeline rejection") {
    const auto words = vertex_words(); std::string reason;
    auto snapshot = rhi::VertexProgramSnapshot::create_microcode(words.data(),words.size(),{},reason);
    REQUIRE(bool(snapshot)); float constants[192][4]{};
    auto data = rhi::VertexDrawData::create(snapshot,constants,640,480,1,reason);
    REQUIRE(bool(data));
    rhi::FrameList frame; frame.begin_frame(1); frame.begin_pass({},{});
    rhi::DrawCall draw; draw.program.vertex = rhi::VertexMode::Nv2a; draw.vertex_data = data;
    draw.layout.stride = 21; draw.layout.count = 2;
    draw.layout.attributes[0] = {rhi::AttribSlot::Position,rhi::AttribType::Float4,1};
    draw.layout.attributes[1] = {rhi::AttribSlot(1),rhi::AttribType::UByte4Norm,17};
    draw.vertices = frame.allocate(3*21); draw.count = 3;
    SUBCASE("owned program") {
        frame.draw(draw); frame.end_pass(); frame.present();
        const auto error = rhi::gxm::diagnostic_error(frame);
        CHECK_MESSAGE(error.empty(),error);
    }
    SUBCASE("live inherited UV1 source does not select a pixel program") {
        draw.program.tex_source[1] = rhi::TexSource::UV1;
        frame.draw(draw); frame.end_pass(); frame.present();
        CHECK_MESSAGE(rhi::gxm::diagnostic_error(frame).empty(), rhi::gxm::diagnostic_error(frame));
    }
    SUBCASE("fixed lighting texgen and matrices do not modify programmable outputs") {
        draw.program.lighting = true;
        draw.program.tex_source[0] = rhi::TexSource::CameraSpaceNormal;
        draw.program.tex_source[1] = rhi::TexSource::UV1;
        draw.program.tex_matrix[0] = draw.program.tex_matrix[1] = true;
        frame.draw(draw); frame.end_pass(); frame.present();
        CHECK_MESSAGE(rhi::gxm::diagnostic_error(frame).empty(), rhi::gxm::diagnostic_error(frame));
    }
    SUBCASE("unsupported pipeline remains rejected") {
        draw.pipeline.depth_func = rhi::CompareFunc(255);
        frame.draw(draw); frame.end_pass(); frame.present();
        CHECK_FALSE(rhi::gxm::diagnostic_error(frame).empty());
    }
    SUBCASE("unsupported pixel stage remains rejected") {
        draw.program.tex_source[1] = rhi::TexSource::UV1;
        draw.program.stages[0].color_op = rhi::StageOp(255);
        frame.draw(draw); frame.end_pass(); frame.present();
        CHECK_FALSE(rhi::gxm::diagnostic_error(frame).empty());
    }
}
