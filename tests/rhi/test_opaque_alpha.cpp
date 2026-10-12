#include <doctest/doctest.h>
#include "gles2/opaque_alpha.h"
#include <array>
#include <cstring>
#include <limits>

namespace {
using namespace rhi;
using namespace rhi::gles2;
struct Vertex { float xyz[3]; uint8_t color[4]; float uv[2][2]; };
struct Scene {
    DrawCall draw;
    std::vector<uint8_t> arena;
    Scene() {
        draw.program.vertex = VertexMode::FixedFunction;
        draw.program.alpha_test = CompareFunc::Greater;
        draw.program.tex_source[1] = TexSource::UV1;
        for (int i = 0; i < 2; ++i) {
            auto& stage = draw.program.stages[i];
            stage.color_op = stage.alpha_op = StageOp::Modulate;
            stage.color_arg1 = stage.alpha_arg1 = StageArg::Texture;
            stage.color_arg2 = stage.alpha_arg2 = i ? StageArg::Current : StageArg::Diffuse;
        }
        draw.layout = {sizeof(Vertex),4,{{AttribSlot::Position,AttribType::Float3,0},
            {AttribSlot::Diffuse,AttribType::UByte4Norm,12}, {AttribSlot::Tex0,AttribType::Float2,16},
            {AttribSlot::Tex1,AttribType::Float2,24}}};
        for (int i : {0,5,10,15}) draw.vertex_uniforms.world_view_proj[i] = 1;
        const Vertex verts[3] = {{{-1,-1,0},{20,40,60,255},{{0,0},{0,0}}},
                                {{1,-1,0},{60,40,20,255},{{1,0},{1,0}}},
                                {{0,1,0},{40,20,60,255},{{0.5f,1},{0.5f,1}}}};
        arena.resize(sizeof verts + 1);
        std::memcpy(arena.data()+1,verts,sizeof verts);
        draw.vertices={1,sizeof verts}; draw.count=3;
    }
    void set_float(size_t offset, float value) { std::memcpy(arena.data()+1+offset,&value,4); }
};
}
TEST_CASE("Opaque alpha: exact RGBA and compressed block alpha certificates") {
    std::array<uint8_t,16> data{}; data.fill(255);
    CHECK(opaque_texture_level(TextureFormat::RGBA8,2,2,data.data(),data.size()));
    data[7]=254; CHECK_FALSE(opaque_texture_level(TextureFormat::RGBA8,2,2,data.data(),data.size()));
    data.fill(255); CHECK_FALSE(opaque_texture_level(TextureFormat::RGBA8,2,2,data.data(),15));
    CHECK_FALSE(opaque_texture_level(TextureFormat::D24S8,2,2,data.data(),16));
    CHECK_FALSE(opaque_texture_level(TextureFormat::RGBA8,0,2,data.data(),16));
    CHECK_FALSE(opaque_texture_level(TextureFormat::RGBA8,0xffffffffu,0xffffffffu,data.data(),16));
    CHECK_FALSE(opaque_texture_level(TextureFormat::RGBA8,2,2,nullptr,16));
    data.fill(0); // BC1 equal endpoints: selector 3 is transparent.
    CHECK(opaque_texture_level(TextureFormat::BC1,4,4,data.data(),8));
    data[4]=3; CHECK_FALSE(opaque_texture_level(TextureFormat::BC1,4,4,data.data(),8));
    data[0]=1; CHECK(opaque_texture_level(TextureFormat::BC1,4,4,data.data(),8));
    data[0]=0; CHECK_FALSE(opaque_texture_level(TextureFormat::BC1,1,1,data.data(),8));
    data.fill(255); CHECK(opaque_texture_level(TextureFormat::BC2,4,4,data.data(),16));
    data[3]=0xef; CHECK_FALSE(opaque_texture_level(TextureFormat::BC2,4,4,data.data(),16));
}
TEST_CASE("Opaque alpha: uploads clear old certificates and targets never qualify") {
    TextureDesc desc{TextureFormat::RGBA8,2,2,2,TextureUsage::Sampled};
    std::array<uint8_t,16> bytes{}; bytes.fill(255); TextureAlphaLevels state;
    CHECK_FALSE(state.all_opaque(desc));
    state.update(desc,0,bytes.data(),16); CHECK_FALSE(state.all_opaque(desc));
    state.update(desc,1,bytes.data(),4); CHECK(state.all_opaque(desc));
    bytes[3]=0; state.update(desc,0,bytes.data(),16); CHECK_FALSE(state.all_opaque(desc));
    bytes[3]=255; state.update(desc,0,bytes.data(),16); CHECK(state.all_opaque(desc));
    state.update(desc,1,bytes.data(),3); CHECK_FALSE(state.all_opaque(desc));
    state.update(desc,1,bytes.data(),4); desc.usage=TextureUsage::ColorTarget; CHECK_FALSE(state.all_opaque(desc));
    desc.usage=TextureUsage::Sampled; desc.mip_levels=33; CHECK_FALSE(state.all_opaque(desc));
    state.update(desc,32,bytes.data(),4); desc.mip_levels=0; CHECK_FALSE(state.all_opaque(desc));
}
TEST_CASE("Opaque alpha: unaligned finite fixed material passes without changing draw state") {
    Scene scene;
    CHECK(opaque_stage_material(scene.draw)); CHECK(opaque_stage_vertices(scene.arena,scene.draw));
    CHECK(scene.draw.program.alpha_test==CompareFunc::Greater);
    scene.draw.pixel_uniforms.alpha_ref=0.5f; CHECK(opaque_stage_material(scene.draw));
    scene.draw.pixel_uniforms.alpha_ref=0.5001f; CHECK_FALSE(opaque_stage_material(scene.draw));
    scene.draw.pixel_uniforms.alpha_ref=0; scene.draw.program.lighting=true; CHECK_FALSE(opaque_stage_material(scene.draw));
    scene.draw.program.lighting=false; scene.draw.program.tex_matrix[0]=true; CHECK_FALSE(opaque_stage_material(scene.draw));
    scene.draw.program.tex_matrix[0]=false; scene.draw.program.vertex=VertexMode::PreTransformed;
    CHECK_FALSE(opaque_stage_material(scene.draw));
}
TEST_CASE("Opaque alpha: one uncertain vertex rejects the entire draw") {
    Scene scene;
    SUBCASE("translucent last vertex") { scene.arena[1+2*sizeof(Vertex)+15]=254; }
    SUBCASE("float color") { scene.draw.layout.attributes[1].type=AttribType::Float4; }
    SUBCASE("NaN UV") { scene.set_float(16,std::numeric_limits<float>::quiet_NaN()); }
    SUBCASE("infinite position") { scene.set_float(0,std::numeric_limits<float>::infinity()); }
    SUBCASE("negative w") { scene.draw.vertex_uniforms.world_view_proj[15]=-1; }
    SUBCASE("zero w") { scene.draw.vertex_uniforms.world_view_proj[15]=0; }
    SUBCASE("cancellation at w") { scene.draw.vertex_uniforms.world_view_proj[3]=1; }
    SUBCASE("NaN matrix") { scene.draw.vertex_uniforms.world_view_proj[0]=std::numeric_limits<float>::quiet_NaN(); }
    SUBCASE("invalid arena range") { scene.draw.vertices.size+=1; }
    SUBCASE("invalid attribute") { scene.draw.layout.attributes[2].offset=31; }
    SUBCASE("zero stride") { scene.draw.layout.stride=0; }
    SUBCASE("duplicate slot") { scene.draw.layout.attributes[3].slot=AttribSlot::Tex0; }
    SUBCASE("NaN LOD") { scene.draw.textures[0].sampler.lod_bias=std::numeric_limits<float>::quiet_NaN(); }
    CHECK_FALSE(opaque_stage_vertices(scene.arena,scene.draw));
}

TEST_CASE("Opaque alpha: missing color uses the fixed shader's opaque white default") {
    Scene scene;
    scene.draw.layout={28,3,{{AttribSlot::Position,AttribType::Float3,0},
        {AttribSlot::Tex0,AttribType::Float2,12},{AttribSlot::Tex1,AttribType::Float2,20}}};
    const float packed[3][7]={{-1,-1,0,0,0,0,0},{1,-1,0,1,0,1,0},{0,1,0,0.5f,1,0.5f,1}};
    scene.arena.resize(sizeof packed+1);
    std::memcpy(scene.arena.data()+1,packed,sizeof packed);
    scene.draw.vertices={1,sizeof packed};
    CHECK(opaque_stage_vertices(scene.arena,scene.draw));
    scene.set_float(2*28+24,std::numeric_limits<float>::quiet_NaN());
    CHECK_FALSE(opaque_stage_vertices(scene.arena,scene.draw));
}

TEST_CASE("Opaque alpha: packed coordinate classifications match the generic padded record") {
    Scene scene;
    auto packed = scene.draw;
    packed.layout={28,3,{{AttribSlot::Position,AttribType::Float3,0},
        {AttribSlot::Tex0,AttribType::Float2,12},{AttribSlot::Tex1,AttribType::Float2,20}}};
    auto padded=packed; padded.layout.stride=32;
    const uint32_t values[]={0,0x80000000,1,0x80000001,0x007fffff,0x00800000,0x3f800000,
        0x45800000,0x45800001,0x49742400,0x49742401,0x7f7fffff,0x7f800000,0xff800000,0x7fc12345,0x7f812345};
    const float vertex[7]={0,0,0,0,0,0,0};
    for (uint32_t alignment=0;alignment<4;++alignment) {
        packed.vertices={alignment,28}; padded.vertices={alignment,32};
        for (size_t field=0;field<7;++field) for (uint32_t bits:values) {
            std::vector<uint8_t> tight(28+alignment),wide(32+alignment);
            std::memcpy(tight.data()+alignment,vertex,28); std::memcpy(wide.data()+alignment,vertex,28);
            std::memcpy(tight.data()+alignment+field*4,&bits,4);
            std::memcpy(wide.data()+alignment+field*4,&bits,4);
            CHECK(opaque_stage_vertices(tight,packed)==opaque_stage_vertices(wide,padded));
        }
    }
}
