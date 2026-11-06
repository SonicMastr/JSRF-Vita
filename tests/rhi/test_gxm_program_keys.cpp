#include <doctest/doctest.h>
#include "gxm/m17/program_keys.h"
#include <rhi/vertex_payload.h>
#include "gles2/direct_reads.h"
#include "gles2/gl_formats.h"
#include "../xshader/microcode_builder.h"
#include <cstring>
#include <limits>
#include <unordered_set>

// M17-D10 program keys and the collector's derivation of them (plan Task 12).
using namespace rhi;
using namespace rhi::gxm::m17;

namespace {
namespace xt = xshader_test;

// position = v3 and, when `texture_xy` is set, oT0.xy = v7 (oT0.w stays unwritten, so the combiner's PROJECT2D divide
// can be dropped, M16-D2b). `tag` makes the words differ without changing what the program does.
std::vector<uint32_t> program_words(bool texture_xy, uint32_t tag = 0) {
    xt::Fields position;
    position.mac = xt::kMacMov; position.a_mux = xt::kMuxInput;
    position.input = 3; position.out_mask = 15; position.out_address = xt::output_address(0);
    xt::Fields texture = position;
    texture.input = 7; texture.out_mask = 8 | 4; texture.out_address = xt::output_address(9);
    xt::Fields last = texture;                    // END, writing oD0 so the program ends on a real write
    last.input = uint32_t(8 + tag); last.out_mask = 15; last.out_address = xt::output_address(3); last.final = 1;
    if (texture_xy) return xt::program({xt::encode(position), xt::encode(texture), xt::encode(last)});
    return xt::program({xt::encode(position), xt::encode(last)});
}

std::shared_ptr<const VertexProgramSnapshot> snapshot(const std::vector<uint32_t>& words, bool bounded_lowering) {
    xshader::VertexGlslLimits limits;
    if (bounded_lowering) limits.arithmetic = xshader::VertexArithmetic::Bounded;
    std::string reason;
    auto compiled = VertexProgramSnapshot::create_microcode(words.data(), words.size(), limits, reason);
    REQUIRE_MESSAGE(bool(compiled), reason);
    return compiled;
}

std::shared_ptr<const VertexDrawData> draw_data(const std::shared_ptr<const VertexProgramSnapshot>& compiled,
                                                bool attributes_bounded) {
    float constants[192][4]{};
    std::string reason;
    auto data = VertexDrawData::create(compiled, constants, 640, 480, 1, reason, attributes_bounded);
    REQUIRE_MESSAGE(bool(data), reason);
    return data;
}

// An NV2A combiner draw: stage 0 samples texture 1 as PROJECT2D, the other stages sample nothing.
DrawCall nv2a_combiner_draw(const std::shared_ptr<const VertexDrawData>& data) {
    DrawCall draw;
    draw.program.vertex = VertexMode::Nv2a;
    draw.program.combiners = true;
    draw.program.combiner_textures = 1;
    draw.combiner.texture_modes[0] = 1;           // PS_TEXTUREMODES PROJECT2D
    draw.combiner.stage_count = 1;
    draw.vertex_data = data;
    draw.layout.stride = 16; draw.layout.count = 1;
    draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float4, 0};
    draw.count = 3;
    draw.textures[0].texture = 1;
    return draw;
}

// The M16 opaque two-texture stage material (opaque_alpha.cpp opaque_stage_material): a fixed-function draw whose two
// stages modulate textures 1 and 2 with diffuse and current, alpha test Greater against a small reference.
struct StageVertex { float xyz[3]; uint8_t color[4]; float uv[2][2]; };
DrawCall opaque_stage_draw(FrameList& frame) {
    DrawCall draw;
    draw.program.vertex = VertexMode::FixedFunction;
    draw.program.alpha_test = CompareFunc::Greater;
    draw.program.tex_source[1] = TexSource::UV1;
    for (int i = 0; i < 2; ++i) {
        auto& stage = draw.program.stages[i];
        stage.color_op = stage.alpha_op = StageOp::Modulate;
        stage.color_arg1 = stage.alpha_arg1 = StageArg::Texture;
        stage.color_arg2 = stage.alpha_arg2 = i ? StageArg::Current : StageArg::Diffuse;
    }
    draw.layout.stride = sizeof(StageVertex); draw.layout.count = 4;
    draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float3, 0};
    draw.layout.attributes[1] = {AttribSlot::Diffuse, AttribType::UByte4Norm, 12};
    draw.layout.attributes[2] = {AttribSlot::Tex0, AttribType::Float2, 16};
    draw.layout.attributes[3] = {AttribSlot::Tex1, AttribType::Float2, 24};
    for (int i : {0, 5, 10, 15}) draw.vertex_uniforms.world_view_proj[i] = 1;
    const StageVertex vertices[3] = {{{-1, -1, 0}, {20, 40, 60, 255}, {{0, 0}, {0, 0}}},
                                     {{1, -1, 0}, {60, 40, 20, 255}, {{1, 0}, {1, 0}}},
                                     {{0, 1, 0}, {40, 20, 60, 255}, {{0.5f, 1}, {0.5f, 1}}}};
    draw.vertices = frame.append(vertices, sizeof vertices);
    draw.count = 3;
    draw.textures[0].texture = 1;
    draw.textures[1].texture = 2;
    return draw;
}

// Creates 2x2 RGBA8 textures 1 and 2 with one level of `alpha`.
FrameList texture_frame(uint64_t number, uint8_t alpha_of_texture_2) {
    FrameList frame;
    frame.begin_frame(number);
    for (TextureId id : {1u, 2u}) {
        TextureDesc desc{TextureFormat::RGBA8, 2, 2, 1, TextureUsage::Sampled};
        frame.create_texture(id, desc);
        uint8_t bytes[16];
        std::memset(bytes, 255, sizeof bytes);
        if (id == 2) for (int i = 3; i < 16; i += 4) bytes[i] = alpha_of_texture_2;
        frame.update_texture(id, 0, bytes, sizeof bytes);
    }
    frame.present();
    return frame;
}

// A texture with the game's 512 shape: `levels` of a 2^k square, so a partial chain is easy to make.
void create_texture(KeyDeriver& deriver, TextureId id, uint32_t size, uint32_t levels) {
    FrameList frame;
    frame.begin_frame(1);
    frame.create_texture(id, TextureDesc{TextureFormat::RGBA8, size, size, levels, TextureUsage::Sampled});
    frame.present();
    deriver.apply_texture_commands(frame);
}
}  // namespace

TEST_CASE("GXM program keys: an NV2A draw keys the XVS words, the lowering and the primitive class") {
    const auto words = program_words(true);
    auto compiled = snapshot(words, false);
    FrameList frame;
    DrawCall draw = nv2a_combiner_draw(draw_data(compiled, false));
    KeyDeriver deriver;
    const DrawKeys keys = deriver.derive(frame, draw, false);
    CHECK(keys.vertex.family == Family::Nv2aVertex);
    CHECK(keys.vertex.xvs == words);
    CHECK(keys.vertex.lowering == Lowering::Strict);
    CHECK_FALSE(keys.vertex.points);
    CHECK_FALSE(keys.strict_fallback.has_value());
    // The declaration is not in the key (the wrapper declares every used input, M17-D10).
    DrawCall other = draw;
    other.layout.attributes[0].offset = 4; other.layout.stride = 32;
    CHECK(deriver.derive(frame, other, false).vertex == keys.vertex);
    // A point draw is another program (it exports PSIZE and the auxiliary outputs).
    draw.prim = Prim::PointList;
    const DrawKeys points = deriver.derive(frame, draw, false);
    CHECK(points.vertex.points);
    CHECK_FALSE(points.vertex == keys.vertex);
    // One changed word is another program.
    auto changed = snapshot(program_words(true, 1), false);
    CHECK(deriver.derive(frame, nv2a_combiner_draw(draw_data(changed, false)), false).vertex.xvs != words);
}

TEST_CASE("GXM program keys: a bounded draw also yields the strict fallback key") {
    const auto words = program_words(false);
    auto both = snapshot(words, true);
    FrameList frame;
    KeyDeriver deriver;
    DrawCall bounded = nv2a_combiner_draw(draw_data(both, true));
    const DrawKeys keys = deriver.derive(frame, bounded, false);
    REQUIRE(keys.vertex.lowering == Lowering::Bounded);
    REQUIRE(keys.strict_fallback.has_value());
    CHECK(keys.strict_fallback->lowering == Lowering::Strict);
    CHECK(keys.strict_fallback->xvs == words);
    CHECK(keys.strict_fallback->family == Family::Nv2aVertex);
    CHECK_FALSE(keys.strict_fallback->points);
    // Under --gxm-gles2-compat the key and its fallback are the GLES2-arithmetic twins (M17-D1 "vertex arithmetic"):
    // the same program compiled at vitaGL's -O1, whose window tail rounds the depth as GLES2's does.
    const DrawKeys twins = deriver.derive(frame, bounded, true);
    CHECK(twins.vertex.gles2_arithmetic);
    REQUIRE(twins.strict_fallback.has_value());
    CHECK(twins.strict_fallback->gles2_arithmetic);
    CHECK_FALSE(keys.vertex.gles2_arithmetic);
    CHECK_FALSE(keys.strict_fallback->gles2_arithmetic);
    CHECK_FALSE(twins.vertex == keys.vertex);
    CHECK(encode_key(twins.vertex) != encode_key(keys.vertex));
    // derive_ids interns the same twins.
    const DrawKeyIds twin_ids = deriver.derive_ids(frame, bounded, true);
    CHECK(deriver.table().vertex(twin_ids.vertex) == twins.vertex);
    REQUIRE(twin_ids.strict_fallback != 0);
    CHECK(deriver.table().vertex(twin_ids.strict_fallback) == *twins.strict_fallback);
    const DrawKeyIds normal_ids = deriver.derive_ids(frame, bounded, false);
    CHECK(deriver.table().vertex(normal_ids.vertex) == keys.vertex);
    // The same snapshot with bindings that did not qualify keys the strict program and needs no fallback.
    const DrawKeys strict = deriver.derive(frame, nv2a_combiner_draw(draw_data(both, false)), false);
    CHECK(strict.vertex.lowering == Lowering::Strict);
    CHECK_FALSE(strict.strict_fallback.has_value());
    CHECK(strict.vertex == *keys.strict_fallback);
    // A bounded point draw's fallback is a strict point draw.
    bounded.prim = Prim::PointList;
    const DrawKeys points = deriver.derive(frame, bounded, false);
    REQUIRE(points.strict_fallback.has_value());
    CHECK(points.strict_fallback->points);
}

// Spec M27-D2: with --gxm-native-vertex-math on, a draw the bounded lowering qualifies for keys the native program
// instead, whose fallback is still the strict program; a draw that did not qualify keys the strict program as before.
TEST_CASE("GXM program keys: native vertex math keys the native program for a bounded draw only") {
    const auto words = program_words(false);
    auto both = snapshot(words, true);
    FrameList frame;
    KeyDeriver deriver;
    CHECK_FALSE(deriver.native_vertex_math());
    deriver.set_native_vertex_math(true);
    CHECK(deriver.native_vertex_math());
    DrawCall bounded = nv2a_combiner_draw(draw_data(both, true));
    const DrawKeys keys = deriver.derive(frame, bounded, false);
    CHECK(keys.vertex.lowering == Lowering::Native);
    CHECK(keys.vertex.xvs == words);
    REQUIRE(keys.strict_fallback.has_value());
    CHECK(keys.strict_fallback->lowering == Lowering::Strict);
    const DrawKeyIds ids = deriver.derive_ids(frame, bounded, false);
    CHECK(deriver.table().vertex(ids.vertex) == keys.vertex);
    REQUIRE(ids.strict_fallback != 0);
    CHECK(deriver.table().vertex(ids.strict_fallback) == *keys.strict_fallback);
    // --gxm-gles2-compat removes the documented differences from GLES2 (M17-D1), and native arithmetic is one: compat
    // keys the bounded program, whose bits are GLES2's bounded program's (the M27 review).
    const DrawKeys twins = deriver.derive(frame, bounded, true);
    CHECK(twins.vertex.lowering == Lowering::Bounded);
    CHECK(twins.vertex.gles2_arithmetic);
    CHECK(deriver.table().vertex(deriver.derive_ids(frame, bounded, true).vertex).lowering == Lowering::Bounded);
    // Not qualified: strict, no fallback.
    const DrawKeys strict = deriver.derive(frame, nv2a_combiner_draw(draw_data(both, false)), false);
    CHECK(strict.vertex.lowering == Lowering::Strict);
    CHECK_FALSE(strict.strict_fallback.has_value());
    // Off again: the bounded program.
    deriver.set_native_vertex_math(false);
    CHECK(deriver.derive(frame, bounded, false).vertex.lowering == Lowering::Bounded);
    CHECK(deriver.table().vertex(deriver.derive_ids(frame, bounded, false).vertex).lowering == Lowering::Bounded);
}

TEST_CASE("GXM program keys: a deferred draw is decided from its own arena bytes, as GLES2 decides it") {
    // VertexDrawData::create_deferred leaves the bounded/strict choice to the consumer (the FVL render-thread proof);
    // GLES2 resolves it from the draw's arena range before choosing its pair (gles2/programs.cpp). The GXM keys must
    // resolve it the same way, or every deferred draw would key the strict program.
    const auto both = snapshot(program_words(false), true);
    float constants[192][4]{};
    std::string reason;
    const auto deferred = [&] {
        auto data = VertexDrawData::create_deferred(both, constants, 640, 480, 1, reason);
        REQUIRE_MESSAGE(bool(data), reason);
        return data;
    };
    FrameList frame;
    const float vertices[3][4] = {{1, 2, 3, 4}, {5, 6, 7, 8}, {9, 10, 11, 12}};
    DrawCall draw = nv2a_combiner_draw(deferred());
    draw.vertices = frame.append(vertices, sizeof vertices);
    KeyDeriver deriver;
    const DrawKeys keys = deriver.derive(frame, draw, false);
    CHECK(keys.vertex.lowering == Lowering::Bounded);
    REQUIRE(keys.strict_fallback.has_value());
    CHECK(keys.strict_fallback->lowering == Lowering::Strict);
    CHECK(&draw.vertex_data->lowering() == draw.vertex_data->shader().bounded_lowering());

    // A NaN in a vertex the draw uses keys the strict program and needs no fallback.
    FrameList nan_frame;
    float with_nan[3][4] = {{1, 2, 3, 4}, {5, 6, 7, 8}, {9, 10, 11, 12}};
    with_nan[2][1] = std::numeric_limits<float>::quiet_NaN();
    DrawCall strict = nv2a_combiner_draw(deferred());
    strict.vertices = nan_frame.append(with_nan, sizeof with_nan);
    const DrawKeys strict_keys = deriver.derive(nan_frame, strict, false);
    CHECK(strict_keys.vertex.lowering == Lowering::Strict);
    CHECK_FALSE(strict_keys.strict_fallback.has_value());
}

TEST_CASE("GXM program keys: fixed-function and pre-transformed vertex keys") {
    FrameList frame;
    KeyDeriver deriver;
    DrawCall draw;
    draw.program.vertex = VertexMode::FixedFunction;
    draw.program.lighting = true;
    draw.program.tex_source[1] = TexSource::CameraSpaceNormal;
    draw.program.tex_matrix[0] = true;
    draw.layout.stride = 24; draw.layout.count = 3;
    draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float3, 0};
    draw.layout.attributes[1] = {AttribSlot::Diffuse, AttribType::UByte4Norm, 12};
    draw.layout.attributes[2] = {AttribSlot::Specular, AttribType::Float4, 16};
    draw.count = 3;
    const VertexProgramKey key = deriver.derive(frame, draw, false).vertex;
    CHECK(key.family == Family::FixedVertex);
    CHECK(key.xvs.empty());
    CHECK(key.fixed.mode == VertexMode::FixedFunction);
    CHECK(key.fixed.lighting);
    CHECK(key.fixed.tex_source[1] == TexSource::CameraSpaceNormal);
    CHECK(key.fixed.tex_matrix[0]);
    CHECK_FALSE(key.fixed.tex_matrix[1]);
    CHECK(key.fixed.diffuse_d3dcolor);       // a UByte4Norm colour is a D3DCOLOR
    CHECK_FALSE(key.fixed.specular_d3dcolor);   // a float colour is not
    CHECK_FALSE(key.fixed.point_size_input);
    CHECK_FALSE(key.fixed.points);
    CHECK_FALSE(key.points);

    // A point-size attribute and the primitive class.
    draw.layout.count = 4;
    draw.layout.attributes[3] = {AttribSlot::PointSize, AttribType::Float1, 20};
    draw.prim = Prim::PointList;
    const VertexProgramKey points = deriver.derive(frame, draw, false).vertex;
    CHECK(points.fixed.point_size_input);
    CHECK(points.fixed.points);
    CHECK(points.points);

    // A pre-transformed draw has no lighting and no matrices (M17-D9a): bits the source does not read are not in the
    // key, and UV1 is the only source that matters.
    DrawCall pre = draw;
    pre.prim = Prim::TriangleList;
    pre.program.vertex = VertexMode::PreTransformed;
    pre.program.tex_source[0] = TexSource::UV0;
    pre.program.tex_source[1] = TexSource::UV1;
    DrawCall pre_other = pre;
    pre_other.program.lighting = false;
    pre_other.program.tex_matrix[0] = false;
    pre_other.program.tex_source[0] = TexSource::CameraSpaceNormal;   // reads as UV0
    const VertexProgramKey a = deriver.derive(frame, pre, false).vertex;
    CHECK(a.fixed.mode == VertexMode::PreTransformed);
    CHECK(a == deriver.derive(frame, pre_other, false).vertex);
    pre_other.program.tex_source[1] = TexSource::UV0;
    CHECK_FALSE(a == deriver.derive(frame, pre_other, false).vertex);
}

TEST_CASE("GXM program keys: read bits are masked to the sampled stages") {
    auto compiled = snapshot(program_words(true), false);
    FrameList frame;
    KeyDeriver deriver;
    create_texture(deriver, 1, 64, 7);
    create_texture(deriver, 2, 64, 7);
    DrawCall draw = nv2a_combiner_draw(draw_data(compiled, false));
    draw.textures[0].sampler.lod_bias = -0.75f;
    const FragmentProgramKey base = deriver.derive(frame, draw, false).fragment;
    CHECK(base.family == Family::Combiner);
    CHECK(base.reads[0].bias == BiasForm::ControlWord);
    // Stages 1 to 3 sample nothing, so a sampler or texture bound there is in no source.
    DrawCall noisy = draw;
    noisy.textures[1].texture = 2;
    noisy.textures[1].sampler.lod_bias = -0.8f;
    noisy.textures[2].sampler.u = AddressMode::Mirror;
    noisy.textures[3].sampler.mipmaps = false;
    const FragmentProgramKey same = deriver.derive(frame, noisy, false).fragment;
    for (size_t stage = 1; stage < 4; ++stage) CHECK(same.reads[stage] == StageReadBits{});
    CHECK(same == base);
    CHECK(hash_key(same) == hash_key(base));
    CHECK(encode_key(same) == encode_key(base));
    // A change in a sampled stage does change the key.
    DrawCall different = draw;
    different.textures[0].sampler.lod_bias = -0.8f;
    CHECK_FALSE(deriver.derive(frame, different, false).fragment == base);
}

TEST_CASE("GXM program keys: bias forms follow M17-D8") {
    auto compiled = snapshot(program_words(true), false);
    FrameList frame;
    KeyDeriver deriver;
    create_texture(deriver, 1, 64, 7);           // a whole chain
    DrawCall draw = nv2a_combiner_draw(draw_data(compiled, false));
    draw.textures[0].sampler.lod_bias = -0.8f;   // the game's bias: not an eighth
    CHECK(deriver.derive(frame, draw, false).fragment.reads[0].bias == BiasForm::ShaderBias);
    draw.textures[0].sampler.lod_bias = -0.75f;
    CHECK(deriver.derive(frame, draw, false).fragment.reads[0].bias == BiasForm::ControlWord);
    draw.textures[0].sampler.lod_bias = 0;
    CHECK(deriver.derive(frame, draw, false).fragment.reads[0].bias == BiasForm::Dropped);
    // The white texture drops any bias.
    draw.textures[0].texture = 0;
    draw.textures[0].sampler.lod_bias = -0.8f;
    CHECK(deriver.derive(frame, draw, false).fragment.reads[0].bias == BiasForm::Dropped);
    // A single-level texture with equal filters drops it as well, on the bound mip count (mipmaps == false).
    draw.textures[0].texture = 1;
    draw.textures[0].sampler.mipmaps = false;
    CHECK(deriver.derive(frame, draw, false).fragment.reads[0].bias == BiasForm::Dropped);
}

TEST_CASE("GXM program keys: unit_q follows oTn.w and fixed-function coordinates keep the divide") {
    auto writes_xy = snapshot(program_words(true), false);
    FrameList frame;
    KeyDeriver deriver;
    REQUIRE(gles2::unwritten_texture_w(writes_xy->program()) == 15);   // no program writes any oTn.w
    DrawCall draw = nv2a_combiner_draw(draw_data(writes_xy, false));
    CHECK(deriver.derive(frame, draw, false).fragment.reads[0].unit_q);
    // BUMPENVMAP after stage 0 offsets its coordinates without a divide, so unit_q has nothing to drop there.
    DrawCall bump = draw;
    bump.combiner.texture_modes[0] = 0;
    bump.combiner.texture_modes[1] = 6;
    bump.program.combiner_textures = 2;
    bump.textures[1].texture = 1;
    CHECK_FALSE(deriver.derive(frame, bump, false).fragment.reads[1].unit_q);
    // A fixed-function vertex program may emit any w (a texture matrix gives w = 0): the divide stays.
    DrawCall fixed = draw;
    fixed.program.vertex = VertexMode::FixedFunction;
    fixed.vertex_data.reset();
    CHECK_FALSE(deriver.derive(frame, fixed, false).fragment.reads[0].unit_q);
}

TEST_CASE("GXM program keys: Mirror on a colour target is a fold bit and Wrap and Clamp are not") {
    auto compiled = snapshot(program_words(true), false);
    FrameList target_frame;
    target_frame.begin_frame(1);
    target_frame.create_texture(5, TextureDesc{TextureFormat::RGBA8, 640, 480, 1, TextureUsage::ColorTarget});
    target_frame.present();
    KeyDeriver deriver;
    deriver.apply_texture_commands(target_frame);
    FrameList frame;
    DrawCall draw = nv2a_combiner_draw(draw_data(compiled, false));
    draw.textures[0].texture = 5;
    draw.textures[0].sampler.u = AddressMode::Mirror;
    draw.textures[0].sampler.v = AddressMode::Clamp;
    const StageReadBits bits = deriver.derive(frame, draw, false).fragment.reads[0];
    CHECK(bits.fold_u);
    CHECK_FALSE(bits.fold_v);
    // The same Mirror on a sampled (swizzled) texture is native.
    create_texture(deriver, 6, 64, 1);
    draw.textures[0].texture = 6;
    CHECK_FALSE(deriver.derive(frame, draw, false).fragment.reads[0].fold_u);
}

TEST_CASE("GXM program keys: the certified alpha compare is Always only when the certificate passes") {
    FrameList frame;
    KeyDeriver deriver;
    deriver.apply_texture_commands(texture_frame(1, 255));
    DrawCall draw = opaque_stage_draw(frame);
    const DrawKeys certified = deriver.derive(frame, draw, false);
    CHECK(certified.fragment.family == Family::Stage);
    CHECK(certified.fragment.certified_alpha == CompareFunc::Always);
    // The stage program carries the compare, where build_stage_source reads it (stage_source.h values[12]).
    CHECK(certified.fragment.stage.values.back() == uint8_t(CompareFunc::Always));

    // A texture with one transparent texel, uploaded in a later frame, withdraws it.
    deriver.apply_texture_commands(texture_frame(2, 254));
    FrameList later;
    DrawCall uncertified_draw = opaque_stage_draw(later);
    const DrawKeys uncertified = deriver.derive(later, uncertified_draw, false);
    CHECK(uncertified.fragment.certified_alpha == CompareFunc::Greater);
    CHECK(uncertified.fragment.stage.values.back() == uint8_t(CompareFunc::Greater));
    CHECK_FALSE(uncertified.fragment == certified.fragment);

    // A vertex with a transparent colour fails opaque_stage_vertices.
    deriver.apply_texture_commands(texture_frame(3, 255));
    FrameList scan;
    DrawCall transparent = opaque_stage_draw(scan);
    scan.arena_bytes(transparent.vertices)[12 + 3] = 0;   // vertex 0's diffuse alpha
    CHECK(deriver.derive(scan, transparent, false).fragment.certified_alpha == CompareFunc::Greater);

    // A material the certificate does not cover (a different alpha test) is never certified.
    DrawCall other_material = draw;
    other_material.program.alpha_test = CompareFunc::GreaterEqual;
    CHECK(deriver.derive(frame, other_material, false).fragment.certified_alpha == CompareFunc::GreaterEqual);
}

// Spec M27-D3: a draw whose UVs reach only the opaque blocks of a texture with cut-outs is certified as well.
TEST_CASE("GXM program keys: a draw that samples only opaque texels of a texture with cut-outs is certified") {
    FrameList textures;
    textures.begin_frame(1);
    TextureDesc desc{TextureFormat::RGBA8, 8, 8, 1, TextureUsage::Sampled};
    std::vector<uint8_t> texels(8 * 8 * 4, 255);
    texels[(7 * 8 + 7) * 4 + 3] = 0;   // texel (7, 7): block (1, 1) holds a cut-out
    for (TextureId id : {1u, 2u}) {
        textures.create_texture(id, desc);
        textures.update_texture(id, 0, texels.data(), texels.size());
    }
    textures.present();
    KeyDeriver deriver;
    deriver.apply_texture_commands(textures);

    FrameList frame;
    DrawCall whole = opaque_stage_draw(frame);   // UVs over [0, 1]: reaches the cut-out
    whole.textures[0].sampler.u = whole.textures[0].sampler.v = AddressMode::Clamp;
    whole.textures[1].sampler = whole.textures[0].sampler;
    CHECK(deriver.derive(frame, whole, false).fragment.certified_alpha == CompareFunc::Greater);

    DrawCall corner = whole;
    const StageVertex vertices[3] = {{{-1, -1, 0}, {20, 40, 60, 255}, {{0, 0}, {0, 0}}},
                                     {{1, -1, 0}, {60, 40, 20, 255}, {{0.25f, 0}, {0.25f, 0}}},
                                     {{0, 1, 0}, {40, 20, 60, 255}, {{0.1f, 0.25f}, {0.1f, 0.25f}}}};
    corner.vertices = frame.append(vertices, sizeof vertices);
    const DrawKeys keys = deriver.derive(frame, corner, false);
    CHECK(keys.fragment.certified_alpha == CompareFunc::Always);
    CHECK(keys.fragment.stage.values.back() == uint8_t(CompareFunc::Always));
    // With wrap addressing the same UVs read the far edge's texels as well: not certified.
    DrawCall wrapped = corner;
    wrapped.textures[0].sampler.u = wrapped.textures[0].sampler.v = AddressMode::Wrap;
    CHECK(deriver.derive(frame, wrapped, false).fragment.certified_alpha == CompareFunc::Greater);
    // Under --gxm-gles2-compat a texture bound at two stages is sampled with the later stage's addressing at both
    // (M17-D1), which the stage's own sampler does not show: compat certifies whole opaque textures only.
    CHECK(deriver.derive(frame, corner, true).fragment.certified_alpha == CompareFunc::Greater);
    // A UV far from the origin (|u| above 64) is not certified by region: one texel of margin no longer bounds the
    // interpolation's rounding there.
    DrawCall far = corner;
    StageVertex shifted[3];
    std::memcpy(shifted, frame.bytes(corner.vertices), sizeof shifted);
    for (StageVertex& v : shifted) { v.uv[0][0] += 100; v.uv[1][0] += 100; }
    far.vertices = frame.append(shifted, sizeof shifted);
    CHECK(deriver.derive(frame, far, false).fragment.certified_alpha == CompareFunc::Greater);
}

// Spec M27-D3: a resident run's summary is kept until resident_epoch() moves, so the render thread scans a run drawn every
// frame once; the recorder notes a write before the game changes resident bytes, which starts the summaries again.
TEST_CASE("GXM program keys: the region certificate keeps a resident run's summary until the resident epoch moves") {
    FrameList textures;
    textures.begin_frame(1);
    TextureDesc desc{TextureFormat::RGBA8, 8, 8, 1, TextureUsage::Sampled};
    std::vector<uint8_t> texels(8 * 8 * 4, 255);
    texels[(7 * 8 + 7) * 4 + 3] = 0;
    for (TextureId id : {1u, 2u}) {
        textures.create_texture(id, desc);
        textures.update_texture(id, 0, texels.data(), texels.size());
    }
    textures.present();
    KeyDeriver deriver;
    deriver.apply_texture_commands(textures);

    StageVertex memory[3] = {{{-1, -1, 0}, {20, 40, 60, 255}, {{0, 0}, {0, 0}}},
                             {{1, -1, 0}, {60, 40, 20, 255}, {{0.25f, 0}, {0.25f, 0}}},
                             {{0, 1, 0}, {40, 20, 60, 255}, {{0.1f, 0.25f}, {0.1f, 0.25f}}}};
    set_resident_memory(memory, sizeof memory);
    FrameList frame;
    DrawCall draw = opaque_stage_draw(frame);
    for (auto& binding : draw.textures) binding.sampler.u = binding.sampler.v = AddressMode::Clamp;
    draw.vertices = resident_range(memory, sizeof memory);
    CHECK(deriver.derive(frame, draw, false).fragment.certified_alpha == CompareFunc::Always);
    // A transform whose w is negative fails per draw, from the kept summary.
    DrawCall behind = draw;
    behind.vertex_uniforms.world_view_proj[15] = -1;
    CHECK(deriver.derive(frame, behind, false).fragment.certified_alpha == CompareFunc::Greater);
    // The game writes the buffer (the recorder notes it first): a UV now reaches the cut-out, and the next draw sees it.
    memory[2].uv[0][0] = memory[2].uv[0][1] = 1;
    note_resident_write();
    CHECK(deriver.derive(frame, draw, false).fragment.certified_alpha == CompareFunc::Greater);
    set_resident_memory(nullptr, 0);
}

TEST_CASE("GXM program keys: compat changes the read bits of a partial-chain texture") {
    auto compiled = snapshot(program_words(true), false);
    FrameList frame;
    KeyDeriver deriver;
    create_texture(deriver, 1, 512, 8);          // the game's partial chain: 512 squared with 8 of 10 levels
    DrawCall draw = nv2a_combiner_draw(draw_data(compiled, false));
    draw.textures[0].sampler.lod_bias = -0.8f;
    const DrawKeys normal = deriver.derive(frame, draw, false);
    const DrawKeys compat = deriver.derive(frame, draw, true);
    // GXM samples the supplied levels, so the bias is read in the compiled; GLES2 samples level 0 only, where the
    // bias cannot change the result and drops.
    CHECK(normal.fragment.reads[0].bias == BiasForm::ShaderBias);
    CHECK(compat.fragment.reads[0].bias == BiasForm::Dropped);
    CHECK_FALSE(normal.fragment == compat.fragment);
    // The vertex program differs only in its GLES2-arithmetic bit (M17-D1 "vertex arithmetic").
    VertexProgramKey twin = normal.vertex;
    twin.gles2_arithmetic = true;
    CHECK(compat.vertex == twin);
    // A whole chain is sampled alike in both modes.
    create_texture(deriver, 2, 512, 10);
    draw.textures[0].texture = 2;
    CHECK(deriver.derive(frame, draw, false).fragment == deriver.derive(frame, draw, true).fragment);
}

TEST_CASE("GXM program keys: compat gives both bindings of a shared texture the later stage's filters, each its own bias") {
    auto compiled = snapshot(program_words(true), false);
    FrameList frame;
    KeyDeriver deriver;
    create_texture(deriver, 1, 64, 7);
    DrawCall draw = nv2a_combiner_draw(draw_data(compiled, false));
    draw.combiner.texture_modes[1] = 1;
    draw.program.combiner_textures = 3;
    draw.textures[1].texture = 1;
    draw.textures[0].sampler.lod_bias = -0.8f;
    draw.textures[1].sampler.lod_bias = -0.75f;
    // The LOD bias is each stage's own shader uniform on GLES2 (program_inputs.cpp lod_bias_inputs), only the texture's
    // filters and addressing are shared (direct_reads.cpp lod_free_stages): stage 0 keeps -0.8, which is no exact
    // eighth, so it stays a shader bias in compat too instead of taking stage 1's -0.75 as a control-word bias.
    CHECK(deriver.derive(frame, draw, false).fragment.reads[0].bias == BiasForm::ShaderBias);
    const DrawKeys compat = deriver.derive(frame, draw, true);
    CHECK(compat.fragment.reads[0].bias == BiasForm::ShaderBias);
    CHECK(compat.fragment.reads[1].bias == BiasForm::ControlWord);   // stage 1's own -0.75
    // A later stage with no bias does not drop stage 0's bias.
    draw.textures[1].sampler.lod_bias = 0.0f;
    CHECK(deriver.derive(frame, draw, true).fragment.reads[0].bias == BiasForm::ShaderBias);
    CHECK(deriver.derive(frame, draw, true).fragment.reads[1].bias == BiasForm::Dropped);
    // The filters are the later stage's: with mipmaps off there it is one level with min == mag, where no bias reads.
    draw.textures[1].sampler.mipmaps = false;
    CHECK(deriver.derive(frame, draw, false).fragment.reads[0].bias == BiasForm::ShaderBias);
    CHECK(deriver.derive(frame, draw, true).fragment.reads[0].bias == BiasForm::Dropped);
}

TEST_CASE("GXM program keys: the stage family keys its sampled stages and the combiner family does not") {
    FrameList frame;
    KeyDeriver deriver;
    deriver.apply_texture_commands(texture_frame(1, 255));
    create_texture(deriver, 1, 64, 7);           // a whole chain, so its bias is read; texture 2 has one level
    DrawCall draw = opaque_stage_draw(frame);
    draw.textures[0].sampler.lod_bias = -0.8f;
    draw.textures[2].sampler.lod_bias = -0.8f;   // stages 2 and 3 do not exist in the stage family
    const FragmentProgramKey key = deriver.derive(frame, draw, false).fragment;
    CHECK(key.family == Family::Stage);
    CHECK(key.reads[0].bias == BiasForm::ShaderBias);
    CHECK(key.reads[1].bias == BiasForm::Dropped);   // texture 2 has bias 0
    CHECK(key.reads[2] == StageReadBits{});
    CHECK(key.reads[3] == StageReadBits{});
    CHECK(key.combiner.words == gles2::CombinerKey{}.words);   // the unused half stays zero, so equal draws compare equal
}

TEST_CASE("GXM program keys: texture state outlives the frame that created it and ends at a destroy") {
    FrameList frame;
    KeyDeriver deriver;
    deriver.apply_texture_commands(texture_frame(1, 255));
    DrawCall draw = opaque_stage_draw(frame);
    CHECK(deriver.derive(frame, draw, false).fragment.certified_alpha == CompareFunc::Always);
    FrameList destroy;
    destroy.begin_frame(2);
    destroy.destroy_texture(2);
    destroy.present();
    deriver.apply_texture_commands(destroy);
    // An unknown texture is never opaque.
    CHECK(deriver.derive(frame, draw, false).fragment.certified_alpha == CompareFunc::Greater);
}

TEST_CASE("GXM program keys: walk applies a frame's texture commands at their position") {
    KeyDeriver deriver;
    FrameList frame;
    frame.begin_frame(1);
    frame.begin_pass({}, {});
    DrawCall before = opaque_stage_draw(frame);
    frame.draw(before);                          // textures 1 and 2 do not exist yet
    frame.end_pass();
    for (TextureId id : {1u, 2u}) {
        frame.create_texture(id, TextureDesc{TextureFormat::RGBA8, 2, 2, 1, TextureUsage::Sampled});
        const uint8_t opaque[16] = {255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255};
        frame.update_texture(id, 0, opaque, sizeof opaque);
    }
    frame.begin_pass({}, {});
    frame.draw(before);
    frame.end_pass();
    frame.present();
    std::vector<CompareFunc> compares;
    deriver.walk(frame, [&](const DrawCall& draw) {
        compares.push_back(deriver.derive(frame, draw, false).fragment.certified_alpha);
    });
    REQUIRE(compares.size() == 2);
    CHECK(compares[0] == CompareFunc::Greater);
    CHECK(compares[1] == CompareFunc::Always);
}

TEST_CASE("GXM program keys: apply_uploads gives every draw of the frame the textures the renderer will have") {
    // The renderer (like GLES2) creates and uploads every texture of a frame before its first draw and destroys after its
    // last, so keys derived for the frame must see the uploaded state, not the state at the draw's command position.
    // The texture is transparent when the first pass draws and opaque after an update that follows it in command order.
    FrameList frame;
    frame.begin_frame(1);
    frame.create_texture(1, TextureDesc{TextureFormat::RGBA8, 2, 2, 1, TextureUsage::Sampled});
    frame.create_texture(2, TextureDesc{TextureFormat::RGBA8, 2, 2, 1, TextureUsage::Sampled});
    uint8_t transparent[16], opaque[16];
    std::memset(transparent, 0, sizeof transparent);
    std::memset(opaque, 255, sizeof opaque);
    frame.update_texture(1, 0, opaque, sizeof opaque);
    frame.update_texture(2, 0, transparent, sizeof transparent);
    frame.begin_pass({}, {});
    const DrawCall draw = opaque_stage_draw(frame);
    frame.draw(draw);
    frame.end_pass();
    frame.update_texture(2, 0, opaque, sizeof opaque);   // after the draw in command order
    frame.destroy_texture(2);                            // and gone by the end of the frame
    frame.present();

    KeyDeriver in_order;
    std::vector<CompareFunc> walked;
    in_order.walk(frame, [&](const DrawCall& d) { walked.push_back(in_order.derive(frame, d, false).fragment.certified_alpha); });
    REQUIRE(walked.size() == 1);
    CHECK(walked[0] == CompareFunc::Greater);            // command order: texture 2 was still transparent here

    KeyDeriver up_front;
    up_front.apply_uploads(frame);
    CHECK(up_front.derive(frame, draw, false).fragment.certified_alpha == CompareFunc::Always);   // the final upload
    // A destroy comes after the draws: texture 2 is known until apply_destroys.
    up_front.apply_destroys(frame);
    CHECK(up_front.derive(frame, draw, false).fragment.certified_alpha == CompareFunc::Greater);   // unknown: not opaque
    // The two halves together are apply_texture_commands' result for a frame without a draw before its textures.
    KeyDeriver both;
    both.apply_uploads(frame);
    both.apply_destroys(frame);
    CHECK(both.derive(frame, draw, false).fragment.certified_alpha == CompareFunc::Greater);
}

TEST_CASE("GXM program keys: equality, encoding and hashing use every field") {
    VertexProgramKey vertex;
    vertex.family = Family::Nv2aVertex;
    vertex.xvs = {0x2078u | (1u << 16), 1, 2, 3, 4};
    auto changed = vertex;
    CHECK(changed == vertex);
    CHECK(hash_key(changed) == hash_key(vertex));
    changed.xvs.back() ^= 0x80000000u;
    CHECK_FALSE(changed == vertex);
    CHECK(encode_key(changed) != encode_key(vertex));
    changed = vertex; changed.lowering = Lowering::Bounded;
    CHECK_FALSE(changed == vertex);
    changed = vertex; changed.points = true;
    CHECK_FALSE(changed == vertex);
    changed = vertex; changed.xvs.push_back(0);
    CHECK_FALSE(changed == vertex);
    // Encodings of keys that differ in length cannot collide by prefix: a key's byte string is self-delimiting.
    CHECK(encode_key(changed).size() != encode_key(vertex).size());

    FragmentProgramKey fragment;
    fragment.family = Family::Combiner;
    auto other = fragment;
    CHECK(other == fragment);
    other.reads[2].fold_v = true;
    CHECK_FALSE(other == fragment);
    CHECK(encode_key(other) != encode_key(fragment));
    other = fragment; other.reads[3].bias = BiasForm::ShaderBias;
    CHECK_FALSE(other == fragment);
    other = fragment; other.reads[1].unit_q = true;
    CHECK_FALSE(other == fragment);
    other = fragment; other.combiner.words[41] = 1;
    CHECK_FALSE(other == fragment);
    other = fragment; other.certified_alpha = CompareFunc::Never;
    CHECK_FALSE(other == fragment);
    other = fragment; other.family = Family::Stage;
    CHECK_FALSE(other == fragment);

    // The std::hash specialisations agree with the key hash and make the keys usable in a set.
    std::unordered_set<FragmentProgramKey> set;
    set.insert(fragment); set.insert(fragment); set.insert(other);
    CHECK(set.size() == 2);
    std::unordered_set<VertexProgramKey> vertices;
    vertices.insert(vertex); vertices.insert(vertex);
    CHECK(vertices.size() == 1);

    // The fixed-function key's stage_fragment byte is part of the key.
    VertexProgramKey fixed;
    fixed.family = Family::FixedVertex;
    auto staged = fixed;
    staged.fixed.stage_fragment = true;
    CHECK_FALSE(staged == fixed);
    CHECK(encode_key(staged) != encode_key(fixed));
    // So is its gles2_arithmetic byte (--gxm-gles2-compat's twin, M17-D1 "vertex arithmetic"), the key's last.
    auto twin = fixed;
    twin.fixed.gles2_arithmetic = true;
    CHECK_FALSE(twin == fixed);
    CHECK(encode_key(twin) != encode_key(fixed));
    CHECK(encode_key(twin).size() == 13);
    CHECK(encode_key(twin).back() == 1);
}

TEST_CASE("GXM program keys: under --gxm-gles2-compat a fixed-function key asks for GLES2's vertex arithmetic") {
    // M17-D1 "vertex arithmetic": the bank's fixed-function programs sum v * M as r3 + z r2 + y r1 + x r0 (psp2cgc -O3,
    // fast math), GLES2's (vitaGL's -O1 compile of fixed.vert.glsl) as ((x r0 + y r1) + z r2) + r3, so positions and
    // depths differ in their last bits. Compat derives the twin compiled GLES2's way. A pre-transformed program does
    // no arithmetic on positions or coordinates, so it has no twin.
    FrameList frame;
    DrawCall draw;
    draw.program.vertex = VertexMode::FixedFunction;
    KeyDeriver deriver;
    CHECK_FALSE(deriver.derive(frame, draw, false).vertex.fixed.gles2_arithmetic);
    CHECK(deriver.derive(frame, draw, true).vertex.fixed.gles2_arithmetic);
    draw.program.vertex = VertexMode::PreTransformed;
    CHECK_FALSE(deriver.derive(frame, draw, true).vertex.fixed.gles2_arithmetic);
    // derive_ids interns the same keys.
    draw.program.vertex = VertexMode::FixedFunction;
    const DrawKeyIds compat = deriver.derive_ids(frame, draw, true);
    const DrawKeyIds normal = deriver.derive_ids(frame, draw, false);
    CHECK(compat.vertex != normal.vertex);
    CHECK(deriver.table().vertex(compat.vertex) == deriver.derive(frame, draw, true).vertex);
    CHECK(deriver.table().vertex(normal.vertex) == deriver.derive(frame, draw, false).vertex);
}

TEST_CASE("GXM program keys: a fixed-function key says whether the fragment program is a stage one") {
    // A stage program reads COLOR0 and TEXCOORD0/1.xy only, so the vertex program writes only those
    // (fixed_vertex_cg.h); a combiner program reads every output.
    for (const VertexMode mode : {VertexMode::FixedFunction, VertexMode::PreTransformed}) {
        DrawCall draw;
        draw.program.vertex = mode;
        draw.program.combiners = false;
        KeyDeriver deriver;
        FrameList frame;
        CHECK(deriver.derive(frame, draw, false).vertex.fixed.stage_fragment);
        draw.program.combiners = true;
        CHECK_FALSE(deriver.derive(frame, draw, false).vertex.fixed.stage_fragment);
    }
}

TEST_CASE("GXM program keys: whole_chain agrees with the GLES2 rule it restates") {
    for (uint32_t size : {1u, 2u, 3u, 64u, 512u})
        for (uint32_t levels = 1; levels <= 11; ++levels) {
            TextureDesc desc{TextureFormat::RGBA8, size, size, levels, TextureUsage::Sampled};
            CHECK(has_whole_mip_chain(desc) == gles2::whole_mip_chain(desc));
        }
    TextureDesc wide{TextureFormat::RGBA8, 256, 4, 5, TextureUsage::Sampled};
    CHECK(has_whole_mip_chain(wide) == gles2::whole_mip_chain(wide));
}
