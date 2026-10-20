// Spec M18-D4.15: a draw whose diffuse alpha is 1.0 at every vertex, whose stages pass that alpha through and whose
// alpha test passes on 1.0 discards no fragment. The stencil shadow volumes are such draws (blend ZERO/ONE ADD, no
// texture, SELECTARG1 DIFFUSE, alpha test GREATER 0): the fixed-function ones carry D3DCOLOR alpha 255 at every vertex,
// the NV2A ones never write oD0.w (its NV2A default is 1).
#include <doctest/doctest.h>
#include <rhi/diffuse_alpha.h>
#include <rhi/vertex_payload.h>

#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "../xshader/microcode_builder.h"

namespace {

// The title's fixed-function shadow volume (replay of frame 1300, draws 482-513): float3 position at 0 and a
// D3DCOLOR diffuse at 12, stride 16; unlit; blend ZERO/ONE ADD; stage 0 SELECTARG1 DIFFUSE for colour and alpha;
// alpha test GREATER with ALPHAREF 0.
rhi::DrawCall fixed_volume() {
    rhi::DrawCall call;
    call.pipeline.blend_enable = true;
    call.pipeline.src = rhi::BlendFactor::Zero;
    call.pipeline.dst = rhi::BlendFactor::One;
    call.pipeline.blend_op = rhi::BlendOp::Add;
    call.program.vertex = rhi::VertexMode::FixedFunction;
    call.program.stages[0] = {rhi::StageOp::SelectArg1, rhi::StageArg::Diffuse, rhi::StageArg::Current,
                              rhi::StageOp::SelectArg1, rhi::StageArg::Diffuse, rhi::StageArg::Current};
    call.program.alpha_test = rhi::CompareFunc::Greater;
    call.pixel_uniforms.alpha_ref = 0.0f;
    call.layout.stride = 16;
    call.layout.count = 2;
    call.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float3, 0};
    call.layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::UByte4Norm, 12};
    return call;
}

// `count` vertices of fixed_volume()'s layout, each with diffuse bytes B, G, R, A = 0, 0, 0, `alpha`.
std::vector<uint8_t> volume_vertices(size_t count, uint8_t alpha) {
    std::vector<uint8_t> bytes(count * 16, 0);
    for (size_t v = 0; v < count; ++v) {
        const float position[3] = {float(v), 1.0f, -2.0f};
        std::memcpy(bytes.data() + v * 16, position, sizeof position);
        bytes[v * 16 + 15] = alpha;
    }
    return bytes;
}

// An NV2A program: mov oPos, v0, then (when `write_alpha`) mov oD0.w, c[1] (END on the last).
std::shared_ptr<const rhi::VertexProgramSnapshot> nv2a_program(bool write_alpha, uint32_t d0_mask = 1) {
    namespace xt = xshader_test;
    xt::Fields position;
    position.mac = xt::kMacMov;
    position.a_mux = xt::kMuxInput;
    position.out_mask = 15;
    position.out_address = xt::output_address(0);
    xt::Fields colour;
    colour.mac = xt::kMacMov;
    colour.a_mux = xt::kMuxConstant;
    colour.constant = 96 + 1;
    colour.out_mask = d0_mask;
    colour.out_address = xt::output_address(3);   // oD0
    colour.final = 1;
    std::vector<uint32_t> words;
    if (write_alpha) {
        words = xt::program({xt::encode(position), xt::encode(colour)});
    } else {
        position.final = 1;
        words = xt::program({xt::encode(position)});
    }
    std::string reason;
    auto snapshot = rhi::VertexProgramSnapshot::create_microcode(words.data(), words.size(), {}, reason);
    REQUIRE_MESSAGE(bool(snapshot), reason);
    return snapshot;
}

rhi::DrawCall nv2a_volume(std::shared_ptr<const rhi::VertexProgramSnapshot> program) {
    rhi::DrawCall call = fixed_volume();
    call.program.vertex = rhi::VertexMode::Nv2a;
    float constants[192][4] = {};
    std::string reason;
    call.vertex_data = rhi::VertexDrawData::create(std::move(program), constants, 640, 480, 1.0f, reason);
    REQUIRE_MESSAGE(bool(call.vertex_data), reason);
    return call;
}

}  // namespace

TEST_CASE("diffuse alpha: the colour is kept when nothing is written or the blend is ZERO/ONE ADD") {
    rhi::PipelineState p;
    CHECK_FALSE(rhi::colour_kept(p));   // blending off, every channel written
    p.color_write_mask = 0;
    CHECK(rhi::colour_kept(p));
    p.color_write_mask = 0xF;
    p.blend_enable = true;
    p.src = rhi::BlendFactor::Zero;
    p.dst = rhi::BlendFactor::One;
    p.blend_op = rhi::BlendOp::Add;
    CHECK(rhi::colour_kept(p));
    p.blend_op = rhi::BlendOp::Subtract;   // 0 - dst changes the colour
    CHECK_FALSE(rhi::colour_kept(p));
    p.blend_op = rhi::BlendOp::Add;
    p.src = rhi::BlendFactor::SrcAlpha;
    CHECK_FALSE(rhi::colour_kept(p));
}

TEST_CASE("diffuse alpha: the stage chain's alpha is 1 when its diffuse alpha is, through SELECT, MODULATE and CURRENT") {
    rhi::ProgramKey key = fixed_volume().program;
    CHECK(rhi::stage_alpha_one_when_diffuse_one(key));
    // No active stage: the fragment's alpha is the diffuse alpha (stage_source.cpp: current = frag_diffuse).
    rhi::ProgramKey none;
    CHECK(rhi::stage_alpha_one_when_diffuse_one(none));
    // A second stage that selects CURRENT for alpha, or leaves alpha alone (Disable), keeps it (frame 1300 draws 320-323).
    rhi::ProgramKey second = key;
    second.stages[1] = {rhi::StageOp::SelectArg1, rhi::StageArg::Texture, rhi::StageArg::Current,
                        rhi::StageOp::SelectArg2, rhi::StageArg::Texture, rhi::StageArg::Current};
    CHECK(rhi::stage_alpha_one_when_diffuse_one(second));
    second.stages[1].alpha_op = rhi::StageOp::Disable;
    CHECK(rhi::stage_alpha_one_when_diffuse_one(second));
    // DIFFUSE x CURRENT is 1 x 1.
    rhi::ProgramKey modulated = key;
    modulated.stages[0].alpha_op = rhi::StageOp::Modulate;
    modulated.stages[0].alpha_arg2 = rhi::StageArg::Current;
    CHECK(rhi::stage_alpha_one_when_diffuse_one(modulated));
    // Any alpha that reads the texture is not known.
    rhi::ProgramKey textured = key;
    textured.stages[0].alpha_arg1 = rhi::StageArg::Texture;
    CHECK_FALSE(rhi::stage_alpha_one_when_diffuse_one(textured));
    rhi::ProgramKey lerped = key;
    lerped.stages[0].alpha_op = rhi::StageOp::BlendTextureAlpha;
    CHECK_FALSE(rhi::stage_alpha_one_when_diffuse_one(lerped));
    rhi::ProgramKey later = second;
    later.stages[1].alpha_op = rhi::StageOp::Modulate;   // TEXTURE x CURRENT
    CHECK_FALSE(rhi::stage_alpha_one_when_diffuse_one(later));
    // A disabled colour op ends the chain: a later stage's texture alpha is never computed.
    rhi::ProgramKey ended = key;
    ended.stages[0].color_op = rhi::StageOp::Disable;
    ended.stages[1] = textured.stages[0];
    CHECK(rhi::stage_alpha_one_when_diffuse_one(ended));
    rhi::ProgramKey combined = key;
    combined.combiners = true;
    CHECK_FALSE(rhi::stage_alpha_one_when_diffuse_one(combined));
}

TEST_CASE("diffuse alpha: GREATER passes alpha 1 for a reference byte up to 254, GREATER_EQUAL always; nothing else") {
    CHECK(rhi::alpha_test_passes_one(rhi::CompareFunc::Greater, 0.0f));
    CHECK(rhi::alpha_test_passes_one(rhi::CompareFunc::Greater, 254.0f / 255.0f));
    CHECK_FALSE(rhi::alpha_test_passes_one(rhi::CompareFunc::Greater, 1.0f));
    CHECK(rhi::alpha_test_passes_one(rhi::CompareFunc::GreaterEqual, 1.0f));
    CHECK_FALSE(rhi::alpha_test_passes_one(rhi::CompareFunc::Less, 0.0f));
    CHECK_FALSE(rhi::alpha_test_passes_one(rhi::CompareFunc::NotEqual, 0.0f));   // passes, but not certified
    CHECK_FALSE(rhi::alpha_test_passes_one(rhi::CompareFunc::Always, 0.0f));     // no test: D4.14's rule
    CHECK_FALSE(rhi::alpha_test_passes_one(rhi::CompareFunc::Greater, std::numeric_limits<float>::quiet_NaN()));
    CHECK_FALSE(rhi::alpha_test_passes_one(rhi::CompareFunc::Greater, -1.0f));
}

TEST_CASE("diffuse alpha: a fixed-function volume is proved from its D3DCOLOR alpha bytes, all 255") {
    rhi::DrawCall call = fixed_volume();
    CHECK(rhi::wants_diffuse_alpha_proof(call));
    std::vector<uint8_t> bytes = volume_vertices(5, 255);
    call.vertices.size = uint32_t(bytes.size());
    CHECK(rhi::prove_diffuse_alpha(call, bytes.data()));
    CHECK(call.diffuse_alpha_one);
    CHECK(rhi::alpha_test_certified(call));

    // One vertex at 254 refuses the proof.
    rhi::DrawCall low = fixed_volume();
    bytes[2 * 16 + 15] = 254;
    low.vertices.size = uint32_t(bytes.size());
    CHECK_FALSE(rhi::prove_diffuse_alpha(low, bytes.data()));
    CHECK_FALSE(low.diffuse_alpha_one);
    CHECK_FALSE(rhi::alpha_test_certified(low));

    // A draw the rule could not use is not scanned: its colour changes.
    rhi::DrawCall drawn = fixed_volume();
    drawn.pipeline.blend_enable = false;
    const std::vector<uint8_t> opaque = volume_vertices(3, 255);
    drawn.vertices.size = uint32_t(opaque.size());
    CHECK_FALSE(rhi::wants_diffuse_alpha_proof(drawn));
    CHECK_FALSE(rhi::prove_diffuse_alpha(drawn, opaque.data()));

    // A lit draw's alpha is its material's, not its vertices': not proved from bytes.
    rhi::DrawCall lit = fixed_volume();
    lit.program.lighting = true;
    lit.vertices.size = uint32_t(opaque.size());
    CHECK_FALSE(rhi::prove_diffuse_alpha(lit, opaque.data()));
    // A partial vertex at the run's end is no vertex; a run shorter than one vertex proves nothing.
    rhi::DrawCall empty = fixed_volume();
    empty.vertices.size = 15;
    CHECK_FALSE(rhi::prove_diffuse_alpha(empty, opaque.data()));
    // No diffuse attribute: the default the GPU reads is not this proof's.
    rhi::DrawCall bare = fixed_volume();
    bare.layout.count = 1;
    bare.vertices.size = uint32_t(opaque.size());
    CHECK_FALSE(rhi::prove_diffuse_alpha(bare, opaque.data()));
}

TEST_CASE("diffuse alpha: a lit fixed-function draw is proved by a material alpha of at least 1") {
    rhi::DrawCall lit = fixed_volume();
    lit.program.lighting = true;
    lit.vertex_uniforms.material_diffuse[3] = 1.0f;   // fixed_vertex_cg: alpha = saturate(material_diffuse.a)
    CHECK(rhi::diffuse_alpha_is_one(lit));
    CHECK(rhi::alpha_test_certified(lit));
    lit.vertex_uniforms.material_diffuse[3] = 2.0f;
    CHECK(rhi::diffuse_alpha_is_one(lit));
    lit.vertex_uniforms.material_diffuse[3] = 0.999f;
    CHECK_FALSE(rhi::diffuse_alpha_is_one(lit));
    lit.vertex_uniforms.material_diffuse[3] = std::numeric_limits<float>::quiet_NaN();
    CHECK_FALSE(rhi::diffuse_alpha_is_one(lit));
    // An unlit draw needs the producer's proof.
    CHECK_FALSE(rhi::diffuse_alpha_is_one(fixed_volume()));
}

TEST_CASE("diffuse alpha: an NV2A program that never writes oD0.w leaves the default alpha 1") {
    CHECK_FALSE(nv2a_program(false)->writes_diffuse_alpha());
    CHECK(nv2a_program(true, 1)->writes_diffuse_alpha());   // mov oD0.w
    CHECK(nv2a_program(true, 15)->writes_diffuse_alpha());  // mov oD0.xyzw
    CHECK_FALSE(nv2a_program(true, 14)->writes_diffuse_alpha());   // mov oD0.xyz: alpha stays 1

    const rhi::DrawCall untouched = nv2a_volume(nv2a_program(false));
    CHECK(rhi::diffuse_alpha_is_one(untouched));
    CHECK(rhi::alpha_test_certified(untouched));
    const rhi::DrawCall written = nv2a_volume(nv2a_program(true, 15));
    CHECK_FALSE(rhi::diffuse_alpha_is_one(written));
    CHECK_FALSE(rhi::alpha_test_certified(written));
    // An NV2A draw is never proved from its bytes (its alpha is the program's).
    rhi::DrawCall scanned = nv2a_volume(nv2a_program(true, 15));
    const std::vector<uint8_t> bytes = volume_vertices(3, 255);
    scanned.vertices.size = uint32_t(bytes.size());
    CHECK_FALSE(rhi::prove_diffuse_alpha(scanned, bytes.data()));
}
