// FrameList record and replay (spec M17-D18; plan Task 32): the file format, the recorder, the replay. Every frame in
// here is synthetic: a recording of the game holds its art (AGENTS rule 3), so nothing in the repository ever does.
#include <doctest/doctest.h>

#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <rhi/vertex_payload.h>

#include "frame_record.h"
#include "frame_recorder.h"
#include "../rhi/rhi_test_helpers.h"
#include "gxm_identities.h"   // path_is_inside_repository
#include "gxm/m17/program_keys.h"   // hash_bytes
#include "../xshader/microcode_builder.h"

namespace fs = std::filesystem;
using namespace host;

namespace {

namespace xt = xshader_test;

// ---------------------------------------------------------------------------------------------------------------
// Synthetic frames.

// A fresh folder under the system temporary directory, removed with the object.
class TempFolder {
public:
    TempFolder() {
        static std::atomic<int> counter{0};
        path_ = fs::temp_directory_path() / ("jsrf_frame_record_test_" + std::to_string(counter++) + "_" +
                                              std::to_string(reinterpret_cast<uintptr_t>(this)));
        fs::remove_all(path_);
        fs::create_directories(path_);
    }
    ~TempFolder() {
        std::error_code ignore;
        fs::remove_all(path_, ignore);
    }
    const fs::path& path() const { return path_; }

private:
    fs::path path_;
};

// A vertex program snapshot as libs/xd3d8/src/shaders.cpp creates one for a shader; `bounded_program` also builds the
// bounded lowering, as a JSRF_FAST_VERTEX_LOWERING build does.
std::shared_ptr<const rhi::VertexProgramSnapshot> nv2a_program(const std::vector<uint32_t>& words, bool bounded_program) {
    xshader::VertexGlslLimits limits;
    limits.constants = 192;
    limits.relative_constants = true;
    if (bounded_program) limits.arithmetic = xshader::VertexArithmetic::Bounded;
    // As libs/xd3d8/src/shaders.cpp does: the inputs the vertex declaration names.
    limits.declared_inputs = 0xFFFF;
    std::string reason;
    const auto program = rhi::VertexProgramSnapshot::create_microcode(words.data(), words.size(), limits, reason);
    REQUIRE_MESSAGE(bool(program), reason);
    return program;
}

// What one draw binds of `program`: the vs144-like constants scaled by `constant_scale`, and the lowering it selects.
std::shared_ptr<const rhi::VertexDrawData> nv2a_data(const std::shared_ptr<const rhi::VertexProgramSnapshot>& program,
                                                     bool attributes_bounded, float constant_scale) {
    std::string reason;
    float constants[192][4]{};
    for (const xt::ConstantValue& c : xt::vs144_like_constants()) {
        float* row = constants[c.reg + 96];
        row[0] = c.x * constant_scale; row[1] = c.y * constant_scale; row[2] = c.z * constant_scale; row[3] = c.w;
    }
    auto data = rhi::VertexDrawData::create(program, constants, 640, 480, 16777215.0f, reason, attributes_bounded, 77);
    REQUIRE_MESSAGE(bool(data), reason);
    return data;
}

// A pre-transformed draw that sets every field of the draw record to a value no other field shares, so that a field
// the format forgot shows as a difference.
rhi::DrawCall distinctive_fixed_draw(rhi::FrameList& frame) {
    rhi::DrawCall d;
    d.pipeline.blend_enable = true;
    d.pipeline.src = rhi::BlendFactor::SrcAlpha;
    d.pipeline.dst = rhi::BlendFactor::OneMinusSrcAlpha;
    d.pipeline.blend_op = rhi::BlendOp::ReverseSubtract;
    d.pipeline.color_write_mask = 0x5;
    d.pipeline.depth_enable = true;
    d.pipeline.depth_func = rhi::CompareFunc::GreaterEqual;
    d.pipeline.depth_write = false;
    d.pipeline.stencil = {true, rhi::CompareFunc::NotEqual, 0x12, 0x34, 0x56, rhi::StencilOp::Invert,
                          rhi::StencilOp::IncrementWrap, rhi::StencilOp::DecrementClamp};
    d.pipeline.cull = rhi::CullMode::Front;
    d.pipeline.front_face = rhi::FrontFace::CounterClockwise;

    d.program.vertex = rhi::VertexMode::PreTransformed;
    d.program.lighting = true;
    d.program.tex_source[0] = rhi::TexSource::CameraSpaceNormal;
    d.program.tex_source[1] = rhi::TexSource::UV1;
    d.program.tex_matrix[0] = true;
    d.program.stages[0] = {rhi::StageOp::BlendTextureAlpha, rhi::StageArg::Diffuse, rhi::StageArg::Texture,
                           rhi::StageOp::SelectArg2, rhi::StageArg::Current, rhi::StageArg::Diffuse};
    d.program.stages[1] = {rhi::StageOp::Modulate, rhi::StageArg::Current, rhi::StageArg::Texture,
                           rhi::StageOp::Modulate, rhi::StageArg::Texture, rhi::StageArg::Current};
    d.program.alpha_test = rhi::CompareFunc::Greater;
    d.program.combiners = true;
    d.program.combiner_textures = 0x3;

    d.layout.stride = 36;
    d.layout.count = 3;
    d.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
    d.layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::UByte4Norm, 16};
    d.layout.attributes[2] = {rhi::AttribSlot::Tex0, rhi::AttribType::Float2, 20};
    d.layout.attributes[5] = {rhi::AttribSlot::PointSize, rhi::AttribType::Float1, 30};   // beyond count: still kept

    d.viewport = {1, 2, 301, 202, 0.125f, 0.875f};
    d.textures[0].texture = 1;
    d.textures[0].sampler = {rhi::Filter::Point, rhi::Filter::Linear, rhi::Filter::Point, false,
                             rhi::AddressMode::Mirror, rhi::AddressMode::Clamp, -0.8f};
    d.textures[1].texture = 2;
    d.textures[1].sampler = {rhi::Filter::Linear, rhi::Filter::Point, rhi::Filter::Linear, true,
                             rhi::AddressMode::Clamp, rhi::AddressMode::Wrap, 1.5f};

    float seed = 1.0f;
    const auto next = [&seed] { return seed += 0.25f; };
    for (int i = 0; i < 8; ++i) {
        d.combiner.rgb_inputs[i] = 0x10000u + uint32_t(i);
        d.combiner.rgb_outputs[i] = 0x20000u + uint32_t(i);
        d.combiner.alpha_inputs[i] = 0x30000u + uint32_t(i);
        d.combiner.alpha_outputs[i] = 0x40000u + uint32_t(i);
        for (int lane = 0; lane < 4; ++lane) { d.combiner.c0[i][lane] = next(); d.combiner.c1[i][lane] = next(); }
    }
    for (int lane = 0; lane < 4; ++lane) {
        d.combiner.final_c0[lane] = next();
        d.combiner.final_c1[lane] = next();
        d.combiner.fog_color[lane] = next();
        for (int stage = 0; stage < 4; ++stage) d.combiner.bump[stage][lane] = next();
    }
    d.combiner.final_abcd = 0xA1B2C3D4u;
    d.combiner.final_efg = 0x0E0F0A0Bu;
    d.combiner.stage_count = 3;
    d.combiner.flags = rhi::kCombinerMuxMsb | rhi::kCombinerSpecular | 0x00FF0000u;
    for (int i = 0; i < 4; ++i) d.combiner.texture_modes[i] = 7u + uint32_t(i);

    float* vertex_uniforms = reinterpret_cast<float*>(&d.vertex_uniforms);
    for (size_t i = 0; i < sizeof(rhi::VertexUniforms) / sizeof(float); ++i) vertex_uniforms[i] = next();
    d.pixel_uniforms.alpha_ref = 0.5f;
    d.pixel_uniforms.pad[0] = next(); d.pixel_uniforms.pad[1] = next(); d.pixel_uniforms.pad[2] = next();

    // Two indexed triangles over four vertices, and the NaN that a float field can hold.
    float vertices[4][9] = {};
    for (int v = 0; v < 4; ++v) for (int i = 0; i < 9; ++i) vertices[v][i] = float(v * 10 + i) + 0.5f;
    std::memcpy(&vertices[3][2], "\xFF\xFF\xC0\x7F", 4);   // a quiet NaN with a payload: kept by its bits
    d.vertices = frame.append(vertices, sizeof vertices);
    const uint16_t indices[6] = {0, 1, 2, 2, 1, 3};
    d.indices = frame.append(indices, sizeof indices);
    for (int stage = 0; stage < 4; ++stage)
        for (int pair = 0; pair < 2; ++pair) d.vertex_texture_scale[stage][pair] = 0.25f * float(stage * 2 + pair + 1);
    d.prim = rhi::Prim::TriangleList;
    d.first = 0;
    d.count = 6;
    return d;
}

// A NV2A draw of a vs144-like program, one vertex triangle, with a bounded or strict lowering.
rhi::DrawCall nv2a_draw(rhi::FrameList& frame, std::shared_ptr<const rhi::VertexDrawData> data) {
    rhi::DrawCall d;
    d.program.vertex = rhi::VertexMode::Nv2a;
    d.program.combiners = true;
    d.program.combiner_textures = 1;
    d.combiner.texture_modes[0] = 1;
    d.combiner.stage_count = 1;
    d.vertex_data = data;
    const size_t inputs = data->shader().lowered().inputs.size();
    d.layout.count = uint8_t(inputs);
    d.layout.stride = uint16_t(16 * inputs);
    for (size_t i = 0; i < inputs; ++i)
        d.layout.attributes[i] = {rhi::AttribSlot(i), rhi::AttribType::Float4, uint16_t(16 * i)};
    std::vector<uint8_t> vertices(size_t(d.layout.stride) * 3);
    for (size_t i = 0; i < vertices.size(); ++i) vertices[i] = uint8_t(i * 7 + 1);
    d.vertices = frame.append(vertices.data(), vertices.size());
    d.count = 3;
    d.textures[0].texture = 1;
    d.textures[0].sampler.lod_bias = -0.8f;
    d.viewport = {0, 0, 640, 480, 0, 1};
    return d;
}

rhi::ClearOp clear_op(bool color, bool depth, bool stencil, float seed) {
    rhi::ClearOp op;
    op.color = color; op.depth = depth; op.stencil = stencil;
    op.rgba[0] = seed; op.rgba[1] = seed + 0.1f; op.rgba[2] = seed + 0.2f; op.rgba[3] = seed + 0.3f;
    op.z = seed * 2; op.s = uint8_t(seed * 100);
    return op;
}

// One frame with every command kind: a sampled texture updated from the arena and from owned storage (two levels), a
// colour and a depth target, passes on each, a Clear inside a pass, a fixed draw, two NV2A draws that share a program
// (one bounded, one strict) and a second program, a destroy, and the Present.
rhi::FrameList every_command_frame(uint64_t number,
                                   const std::function<void(rhi::DrawCall&)>& tweak_fixed_draw = {}) {
    rhi::FrameList f;
    f.begin_frame(number);
    f.create_texture(1, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 4, 4, 2, rhi::TextureUsage::Sampled});
    f.create_texture(2, rhi::TextureDesc{rhi::TextureFormat::BC1, 8, 8, 1, rhi::TextureUsage::Sampled});
    f.create_texture(3, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 64, 32, 1, rhi::TextureUsage::ColorTarget});
    f.create_texture(4, rhi::TextureDesc{rhi::TextureFormat::D24S8, 64, 32, 1, rhi::TextureUsage::DepthTarget});
    std::vector<uint8_t> level0(4 * 4 * 4), level1(2 * 2 * 4), blocks(4 * 8);
    for (size_t i = 0; i < level0.size(); ++i) level0[i] = uint8_t(i * 3);
    for (size_t i = 0; i < level1.size(); ++i) level1[i] = uint8_t(200 - i);
    for (size_t i = 0; i < blocks.size(); ++i) blocks[i] = uint8_t(i ^ 0x5A);
    f.update_texture(1, 0, f.append(level0.data(), level0.size()));       // from the arena
    f.update_texture(1, 1, level1.data(), level1.size());                  // owned
    f.update_texture(2, 0, blocks.data(), blocks.size());
    f.begin_pass(rhi::Target{3, 4}, clear_op(true, true, true, 0.1f));
    f.clear(clear_op(false, true, false, 0.7f));
    rhi::DrawCall fixed = distinctive_fixed_draw(f);
    if (tweak_fixed_draw) tweak_fixed_draw(fixed);
    f.draw(fixed);
    f.end_pass();
    f.begin_pass(rhi::Target::Backbuffer, clear_op(true, false, true, 0.3f));
    const auto program = nv2a_program(xt::vs144_like_program(), true);
    f.draw(nv2a_draw(f, nv2a_data(program, true, 1.0f)));     // selects the bounded lowering
    f.draw(nv2a_draw(f, nv2a_data(program, false, 3.0f)));    // the same program, the strict one
    f.clear(clear_op(true, true, true, 0.9f));
    f.end_pass();
    f.destroy_texture(2);
    f.present();
    return f;
}

FrameRecord every_command_record(uint64_t number) {
    FrameRecord r;
    r.recorder = rhi::gxm::m17::current_build_identity();
    r.alive = {{1, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 4, 4, 2, rhi::TextureUsage::Sampled}},
               {9, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 16, 8, 1, rhi::TextureUsage::ColorTarget}},
               {12, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 4, 4, 1, rhi::TextureUsage::ColorTarget}}};
    r.sampled.push_back({1, {{0, std::vector<uint8_t>(64, 0x11)}, {1, std::vector<uint8_t>(16, 0x22)}}});
    r.targets.push_back({kBackBufferTarget, 640, 480, "", std::vector<uint8_t>(size_t(640) * 480 * 4, 0x33)});
    r.targets.push_back({9, 16, 8, "", std::vector<uint8_t>(size_t(16) * 8 * 4, 0x44)});
    r.targets.push_back({12, 4, 4, "the null renderer cannot read back colour", {}});
    r.frame = every_command_frame(number);
    return r;
}

std::vector<uint8_t> serialized(const FrameRecord& record) {
    std::string err;
    std::vector<uint8_t> bytes = serialize_frame_record(record, err);
    REQUIRE_MESSAGE(!bytes.empty(), err);
    return bytes;
}

// Puts the checksum of everything before it into the last eight bytes, so a test can damage the body and still reach
// the parser.
void fix_checksum(std::vector<uint8_t>& bytes) {
    const uint64_t sum = rhi::gxm::m17::hash_bytes(bytes.data(), bytes.size() - 8);
    for (int i = 0; i < 8; ++i) bytes[bytes.size() - 8 + size_t(i)] = uint8_t(sum >> (8 * i));
}

// memcmp is exact for the padding-free records, whatever a field means (floats compare by their bits).
template <class T>
bool same_bytes(const T& a, const T& b) {
    static_assert(std::is_trivially_copyable_v<T>);
    return std::memcmp(&a, &b, sizeof(T)) == 0;
}

// The records with padding between their fields are compared field by field.
bool same_desc(const rhi::TextureDesc& a, const rhi::TextureDesc& b) {
    return a.format == b.format && a.width == b.width && a.height == b.height && a.mip_levels == b.mip_levels &&
           a.usage == b.usage;
}

bool same_clear(const rhi::ClearOp& a, const rhi::ClearOp& b) {
    return a.color == b.color && same_bytes(a.rgba, b.rgba) && a.depth == b.depth && same_bytes(a.z, b.z) &&
           a.stencil == b.stencil && a.s == b.s;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The format.

TEST_CASE("a frame with every command and field round-trips command for command and byte for byte") {
    const FrameRecord original = every_command_record(42);
    REQUIRE(rhi::validate(original.frame) == "");
    const std::vector<uint8_t> bytes = serialized(original);

    FrameRecord back;
    std::string err;
    REQUIRE_MESSAGE(parse_frame_record(bytes.data(), bytes.size(), back, err), err);
    CHECK(back.frame_number() == 42);
    CHECK(compare_frames(original.frame, back.frame) == "");

    // The commands and every record, checked here without the encoder's help.
    const rhi::FrameList& a = original.frame;
    const rhi::FrameList& b = back.frame;
    CHECK(a.commands() == b.commands());
    CHECK(a.arena() == b.arena());
    REQUIRE(a.pass_count() == b.pass_count());
    for (size_t i = 0; i < a.pass_count(); ++i) {
        CHECK(a.pass_target(i) == b.pass_target(i));
        CHECK(same_clear(a.pass_clear(i), b.pass_clear(i)));
    }
    REQUIRE(a.clears().size() == b.clears().size());
    for (size_t i = 0; i < a.clears().size(); ++i) CHECK(same_clear(a.clears()[i], b.clears()[i]));
    REQUIRE(a.texture_creates().size() == b.texture_creates().size());
    for (size_t i = 0; i < a.texture_creates().size(); ++i) {
        CHECK(a.texture_creates()[i].id == b.texture_creates()[i].id);
        CHECK(same_desc(a.texture_creates()[i].desc, b.texture_creates()[i].desc));
    }
    REQUIRE(a.texture_updates().size() == b.texture_updates().size());
    for (size_t i = 0; i < a.texture_updates().size(); ++i) {
        const rhi::TextureUpdate& x = a.texture_updates()[i];
        const rhi::TextureUpdate& y = b.texture_updates()[i];
        CHECK(x.id == y.id);
        CHECK(x.mip == y.mip);
        REQUIRE(x.data.size == y.data.size);
        CHECK(std::memcmp(a.texture_bytes(x), b.texture_bytes(y), x.data.size) == 0);
        CHECK((x.pixels != nullptr) == (y.pixels != nullptr));   // owned storage stays owned, arena stays arena
    }
    CHECK(a.texture_destroys() == b.texture_destroys());

    REQUIRE(a.draws().size() == b.draws().size());
    for (size_t i = 0; i < a.draws().size(); ++i) {
        const rhi::DrawCall& x = a.draws()[i];
        const rhi::DrawCall& y = b.draws()[i];
        CAPTURE(i);
        CHECK(same_bytes(x.pipeline, y.pipeline));
        CHECK(same_bytes(x.program, y.program));
        CHECK(x.layout.stride == y.layout.stride);
        CHECK(x.layout.count == y.layout.count);
        for (int slot = 0; slot < 8; ++slot) CHECK(same_bytes(x.layout.attributes[slot], y.layout.attributes[slot]));
        CHECK(same_bytes(x.viewport, y.viewport));
        for (int stage = 0; stage < 4; ++stage) {
            CHECK(x.textures[stage].texture == y.textures[stage].texture);
            const rhi::Sampler& s = x.textures[stage].sampler;
            const rhi::Sampler& t = y.textures[stage].sampler;
            CHECK(s.min == t.min); CHECK(s.mag == t.mag); CHECK(s.mip == t.mip); CHECK(s.mipmaps == t.mipmaps);
            CHECK(s.u == t.u); CHECK(s.v == t.v); CHECK(same_bytes(s.lod_bias, t.lod_bias));
        }
        CHECK(same_bytes(x.combiner, y.combiner));
        CHECK(same_bytes(x.vertex_uniforms, y.vertex_uniforms));
        CHECK(same_bytes(x.pixel_uniforms, y.pixel_uniforms));
        CHECK(x.vertices.offset == y.vertices.offset);
        CHECK(x.vertices.size == y.vertices.size);
        CHECK(x.indices.offset == y.indices.offset);
        CHECK(x.indices.size == y.indices.size);
        CHECK(same_bytes(x.vertex_texture_scale, y.vertex_texture_scale));
        CHECK(x.prim == y.prim);
        CHECK(x.first == y.first);
        CHECK(x.count == y.count);
        CHECK((x.vertex_data != nullptr) == (y.vertex_data != nullptr));
    }

    // The NV2A draws: the program, the constants a draw bound and which lowering it selected.
    for (size_t i : {size_t(1), size_t(2)}) {
        const rhi::VertexDrawData& x = *a.draws()[i].vertex_data;
        const rhi::VertexDrawData& y = *b.draws()[i].vertex_data;
        CHECK(x.shader().microcode() == y.shader().microcode());
        CHECK(x.shader().lowered().source == y.shader().lowered().source);
        CHECK(x.shader().lowered().constants == y.shader().lowered().constants);
        CHECK((x.shader().bounded_lowering() != nullptr) == (y.shader().bounded_lowering() != nullptr));
        CHECK((&x.lowering() == x.shader().bounded_lowering()) == (&y.lowering() == y.shader().bounded_lowering()));
        REQUIRE(x.constants().size() == y.constants().size());
        for (size_t c = 0; c < x.constants().size(); ++c) CHECK(same_bytes(x.constants()[c], y.constants()[c]));
        CHECK(same_bytes(x.width(), y.width()));
        CHECK(same_bytes(x.height(), y.height()));
        CHECK(same_bytes(x.depth_scale(), y.depth_scale()));
        CHECK(x.constant_generation() == y.constant_generation());
    }
    // The two NV2A draws of one program share one rebuilt program, as they shared one in the recorder, and they
    // took different lowerings from it.
    CHECK(b.draws()[1].vertex_data->shader_snapshot() == b.draws()[2].vertex_data->shader_snapshot());
    CHECK(&b.draws()[1].vertex_data->lowering() == b.draws()[1].vertex_data->shader().bounded_lowering());
    CHECK(&b.draws()[2].vertex_data->lowering() == &b.draws()[2].vertex_data->shader().lowered());

    // The rest of the record.
    CHECK(back.recorder.emitter_sha256 == original.recorder.emitter_sha256);
    CHECK(back.recorder.format == original.recorder.format);
    CHECK(back.recorder.fast_vertex_lowering == original.recorder.fast_vertex_lowering);
    CHECK(back.recorder.cg_options_mask == original.recorder.cg_options_mask);
    REQUIRE(back.alive.size() == 3);
    CHECK(back.alive[1].id == 9);
    CHECK(same_desc(back.alive[1].desc, original.alive[1].desc));
    REQUIRE(back.sampled.size() == 1);
    REQUIRE(back.sampled[0].levels.size() == 2);
    CHECK(back.sampled[0].levels[1].mip == 1);
    CHECK(back.sampled[0].levels[1].bytes == original.sampled[0].levels[1].bytes);
    REQUIRE(back.targets.size() == 3);
    CHECK(back.targets[0].id == kBackBufferTarget);
    CHECK(back.targets[0].rgba == original.targets[0].rgba);
    CHECK(back.targets[1].width == 16);
    CHECK(back.targets[1].rgba == original.targets[1].rgba);
    CHECK(back.targets[2].unavailable == "the null renderer cannot read back colour");
    CHECK(back.targets[2].rgba.empty());
    CHECK(back.targets[2].width == 4);

    // Writing what was read gives the same bytes: nothing was lost and nothing is made up.
    CHECK(serialized(back) == bytes);
}

TEST_CASE("compare_frames names the first difference, and sees one in every part of a frame") {
    const rhi::FrameList base = every_command_frame(7);
    CHECK(compare_frames(base, base) == "");
    CHECK(compare_frames(base, every_command_frame(7)) == "");   // built again: equal by value, not by identity

    {
        rhi::FrameList other = every_command_frame(8);
        CHECK(compare_frames(base, other) == "frame numbers differ: 7 and 8");
    }
    {
        rhi::FrameList other;   // a shorter frame
        other.begin_frame(7);
        other.present();
        const std::string why = compare_frames(base, other);
        CHECK_FALSE(why.empty());
        CHECK(why.find("command counts differ") != std::string::npos);
    }
    {
        // One arena byte, in the first draw's vertices.
        rhi::FrameList other = every_command_frame(7);
        other.arena_bytes(other.draws()[0].vertices)[3] ^= 0x10;
        const std::string why = compare_frames(base, other);
        CHECK_FALSE(why.empty());
        CHECK(why.find("arena") != std::string::npos);
    }
    // Every group of fields of a draw: a change in one is found and named.
    struct Change {
        const char* field;
        std::function<void(rhi::DrawCall&)> apply;
    };
    const Change changes[] = {
        {"pipeline", [](rhi::DrawCall& d) { d.pipeline.stencil.ref ^= 1; }},
        {"program", [](rhi::DrawCall& d) { d.program.tex_matrix[1] = !d.program.tex_matrix[1]; }},
        {"layout", [](rhi::DrawCall& d) { d.layout.attributes[7].offset = 3; }},   // an attribute beyond `count`
        {"viewport", [](rhi::DrawCall& d) { d.viewport.max_z = 0.5f; }},
        {"textures", [](rhi::DrawCall& d) { d.textures[3].sampler.lod_bias = 2.0f; }},
        {"combiner", [](rhi::DrawCall& d) { d.combiner.bump[3][3] += 1.0f; }},
        {"vertex uniforms", [](rhi::DrawCall& d) { d.vertex_uniforms.ambient[3] += 1.0f; }},
        {"pixel uniforms", [](rhi::DrawCall& d) { d.pixel_uniforms.pad[2] += 1.0f; }},
        {"vertex texture scale", [](rhi::DrawCall& d) { d.vertex_texture_scale[3][1] += 1.0f; }},
        {"primitive", [](rhi::DrawCall& d) { d.prim = rhi::Prim::TriangleStrip; }},
    };
    for (const Change& change : changes) {
        CAPTURE(change.field);
        const rhi::FrameList other = every_command_frame(7, change.apply);
        CHECK(compare_frames(base, other) == std::string("draw 0 differs in ") + change.field);
    }
    {
        // The bits of a float, not its value: -0.0 equals 0.0, and a NaN does not equal itself.
        const rhi::FrameList zero = every_command_frame(7, [](rhi::DrawCall& d) { d.viewport.x = 0.0f; });
        const rhi::FrameList negative = every_command_frame(7, [](rhi::DrawCall& d) { d.viewport.x = -0.0f; });
        CHECK(compare_frames(zero, negative) == "draw 0 differs in viewport");
    }
    {
        // A different vertex program or constant in an NV2A draw, and vertex data on one draw but not the other.
        rhi::FrameList other;
        other.begin_frame(1);
        other.begin_pass(rhi::Target::Backbuffer, clear_op(true, false, false, 0.5f));
        const auto program = nv2a_program(xt::vs144_like_program(), true);
        other.draw(nv2a_draw(other, nv2a_data(program, true, 1.0f)));
        other.end_pass();
        other.present();
        rhi::FrameList same_program = other;
        CHECK(compare_frames(other, same_program) == "");
        rhi::FrameList scaled;
        scaled.begin_frame(1);
        scaled.begin_pass(rhi::Target::Backbuffer, clear_op(true, false, false, 0.5f));
        scaled.draw(nv2a_draw(scaled, nv2a_data(program, true, 2.0f)));
        scaled.end_pass();
        scaled.present();
        CHECK(compare_frames(other, scaled) == "draw 0 differs in vertex data");
    }
}

TEST_CASE("a file of another format version is refused by name, before anything else is read") {
    std::vector<uint8_t> bytes = serialized(every_command_record(5));
    REQUIRE(std::memcmp(bytes.data(), kFrameRecordMagic, 8) == 0);
    CHECK(bytes[8] == kFrameRecordFormat);
    bytes[8] = uint8_t(kFrameRecordFormat + 1);   // no checksum fix: the version is judged first
    FrameRecord record;
    std::string err;
    CHECK_FALSE(parse_frame_record(bytes.data(), bytes.size(), record, err));
    CHECK(err == "frame record format version 2 is not supported (this build reads version 1)");
    CHECK(record.frame.commands().empty());   // untouched
}

TEST_CASE("a file that is not a recording, a truncated one and a damaged one are refused") {
    const std::vector<uint8_t> good = serialized(every_command_record(5));
    FrameRecord record;
    std::string err;

    CHECK_FALSE(parse_frame_record(nullptr, 0, record, err));
    CHECK(err == "not a frame record (too short)");
    std::vector<uint8_t> bad = good;
    bad[0] = 'X';
    CHECK_FALSE(parse_frame_record(bad.data(), bad.size(), record, err));
    CHECK(err == "not a frame record (bad magic)");

    // A byte flipped anywhere in the body: the checksum catches it.
    bad = good;
    bad[good.size() / 2] ^= 0x01;
    CHECK_FALSE(parse_frame_record(bad.data(), bad.size(), record, err));
    CHECK(err == "frame record checksum mismatch (the file is damaged or truncated)");

    // Every shorter length, including one byte short: never a crash, always a refusal.
    for (size_t length = 0; length < good.size(); length += (length < 400 ? 1 : 997)) {
        CHECK_FALSE(parse_frame_record(good.data(), length, record, err));
        CHECK_FALSE(err.empty());
    }
    CHECK_FALSE(parse_frame_record(good.data(), good.size() - 1, record, err));

    // A well-formed envelope round the wrong content: damage a byte, fix the checksum, and the parser must still
    // refuse or accept without crashing, for every position. (Under a sanitizer this also finds a bad read.)
    size_t refused = 0, accepted = 0;
    for (size_t position = 12; position + 8 < good.size(); position += (position < 2000 ? 1 : 211)) {
        bad = good;
        bad[position] ^= 0xFF;
        fix_checksum(bad);
        (parse_frame_record(bad.data(), bad.size(), record, err) ? accepted : refused)++;
    }
    CHECK(refused > 100);   // most single-byte changes are caught by a length, an enum range or validate()
    CHECK(accepted > 0);    // and the data bytes (pixels, vertices) are accepted: they have no invalid values
}

TEST_CASE("a value the build does not know is named, not guessed") {
    FrameRecord record = every_command_record(5);
    std::string err;
    std::vector<uint8_t> bytes = serialized(record);
    // Find the pre-transformed draw's primitive: the last byte before `first` and `count`, which are the last two u32
    // of the first draw's record. Easier and exact: write a record whose frame has a known enum and patch the byte
    // that holds it by searching for its unique neighbours.
    FrameRecord small;
    small.recorder = record.recorder;
    small.frame.begin_frame(1);
    small.frame.begin_pass(rhi::Target::Backbuffer, clear_op(true, false, false, 0.5f));
    rhi::DrawCall d;
    d.program.stages[0].color_op = rhi::StageOp::SelectArg1;
    d.program.stages[0].color_arg1 = rhi::StageArg::Diffuse;
    d.layout.stride = 16;
    d.layout.count = 1;
    d.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
    const float vertex[12] = {};
    d.vertices = small.frame.append(vertex, sizeof vertex);
    d.prim = rhi::Prim::TriangleList;
    d.count = 3;
    small.frame.draw(d);
    small.frame.end_pass();
    small.frame.present();
    bytes = serialized(small);
    // The primitive is followed by first and count (two u32), EndPass, Present and the checksum (u64).
    const size_t prim_at = bytes.size() - 8 - 2 - 8 - 1;
    REQUIRE(bytes[prim_at] == uint8_t(rhi::Prim::TriangleList));
    bytes[prim_at] = 99;
    fix_checksum(bytes);
    CHECK_FALSE(parse_frame_record(bytes.data(), bytes.size(), record, err));
    CHECK(err.find("unknown primitive 99") != std::string::npos);
}

// ---------------------------------------------------------------------------------------------------------------
// Names, folders, files.

TEST_CASE("recording file names sort by frame number, and a folder lists them in order") {
    CHECK(frame_record_file_name(7) == "frame_0000000000000007.jfrec");
    CHECK(frame_record_file_name(18446744073709551615ull) == "frame_18446744073709551615.jfrec");

    TempFolder folder;
    for (uint64_t number : {12ull, 3ull, 100ull, 20ull}) {
        std::string err;
        REQUIRE_MESSAGE(write_frame_record_file(folder.path(), every_command_record(number), err), err);
    }
    std::ofstream(folder.path() / "notes.txt") << "stray";
    std::ofstream(folder.path() / "frame_5.jfrec") << "a name that is not the recorder's";
    std::vector<fs::path> files;
    std::string err;
    REQUIRE_MESSAGE(list_frame_records(folder.path(), files, err), err);
    REQUIRE(files.size() == 4);
    CHECK(files[0].filename() == frame_record_file_name(3));
    CHECK(files[1].filename() == frame_record_file_name(12));
    CHECK(files[2].filename() == frame_record_file_name(20));
    CHECK(files[3].filename() == frame_record_file_name(100));
    // No half-written file is left behind.
    for (const auto& entry : fs::directory_iterator(folder.path())) CHECK(entry.path().extension() != ".tmp");

    FrameRecord back;
    REQUIRE_MESSAGE(read_frame_record_file(files[1], back, err), err);
    CHECK(back.frame_number() == 12);
    CHECK(compare_frames(back.frame, every_command_frame(12)) == "");
    CHECK_FALSE(read_frame_record_file(folder.path() / "no_such.jfrec", back, err));
    CHECK(err.find("no_such.jfrec") != std::string::npos);
    CHECK_FALSE(list_frame_records(folder.path() / "no_such_folder", files, err));
}

TEST_CASE("recordings refuse a folder inside the repository, and one that is not a folder") {
    FrameRecord record = every_command_record(1);
    std::string err;
    const fs::path inside = fs::path(__FILE__).parent_path();   // this source file's own folder
    REQUIRE(path_is_inside_repository(inside));
    CHECK_FALSE(write_frame_record_file(inside, record, err));
    CHECK(err.find("inside the repository") != std::string::npos);
    CHECK_FALSE(fs::exists(inside / frame_record_file_name(1)));
    CHECK_FALSE(fs::exists(inside / (frame_record_file_name(1) + ".tmp")));

    TempFolder folder;
    CHECK_FALSE(write_frame_record_file(folder.path() / "missing", record, err));
    CHECK(err.find("not a folder") != std::string::npos);
    CHECK(write_frame_record_file(folder.path(), record, err));
}

// ---------------------------------------------------------------------------------------------------------------
// The recorder.

namespace {

// The null backend, plus colour it can read back: pixel (x, y) of surface `id` is a known function of all three, and
// every read is logged in order with the frames, so a test sees that colour is read before the frame runs.
class ColourBackend : public rhi::NullBackend {
public:
    std::vector<std::string> events;

    bool execute(const rhi::FrameList& frame, std::string& err) override {
        events.push_back("execute " + std::to_string(frame.frame_number()));
        const bool ok = NullBackend::execute(frame, err);
        if (ok) {
            for (const rhi::TextureCreate& create : frame.texture_creates())
                if (create.desc.usage == rhi::TextureUsage::ColorTarget) targets_[create.id] = create.desc;
            for (const rhi::TextureId id : frame.texture_destroys()) targets_.erase(id);
        }
        return ok;
    }
    bool read_color_image(rhi::TextureId target, rhi::ColorImage& image, std::string& err) override {
        events.push_back("read " + std::to_string(target));
        uint32_t width = 640, height = 480;
        if (target != 0) {
            const auto found = targets_.find(target);
            if (found == targets_.end()) {
                err = "texture " + std::to_string(target) + " is not a live colour target";
                return false;
            }
            width = found->second.width;
            height = found->second.height;
        }
        image.width = width;
        image.height = height;
        image.rgba.resize(size_t(width) * height * 4);
        for (uint32_t y = 0; y < height; ++y)
            for (uint32_t x = 0; x < width; ++x) {
                uint8_t* p = &image.rgba[(size_t(y) * width + x) * 4];
                p[0] = uint8_t(target * 31 + x); p[1] = uint8_t(y * 7); p[2] = uint8_t(x ^ y); p[3] = 255;
            }
        return true;
    }

private:
    std::map<rhi::TextureId, rhi::TextureDesc> targets_;
};

// Hands the fake to the recorder and keeps a view of it: the wrapper owns the backend, the test reads its events.
struct Recording {
    std::unique_ptr<rhi::Backend> backend;
    ColourBackend* inner = nullptr;
    std::vector<std::string> log;
};

Recording make_recording(const fs::path& folder, RecordRange range) {
    Recording r;
    auto inner = std::make_unique<ColourBackend>();
    r.inner = inner.get();
    std::string err;
    r.backend = create_recording_backend(std::move(inner), folder, range,
                                         [&r](const std::string& line) { r.log.push_back(line); }, err);
    REQUIRE_MESSAGE(r.backend, err);
    return r;
}

std::vector<uint8_t> bytes_of(size_t size, uint8_t seed) {
    std::vector<uint8_t> bytes(size);
    for (size_t i = 0; i < size; ++i) bytes[i] = uint8_t(seed + i * 5);
    return bytes;
}

// A draw that samples `texture` in stage 0 and is otherwise the rhi tests' plain triangle.
rhi::DrawCall sampling_draw(rhi::FrameList& f, rhi::TextureId texture) {
    rhi::DrawCall d = rhi_test::color_draw(f, rhi_test::full_screen_triangle(1, 1, 1, 1));
    d.program.stages[0].color_arg1 = rhi::StageArg::Texture;
    d.textures[0].texture = texture;
    return d;
}

rhi::ClearOp colour_clear(float r) {
    rhi::ClearOp op;
    op.color = true; op.rgba[0] = r; op.rgba[1] = 0; op.rgba[2] = 0; op.rgba[3] = 1;
    return op;
}

// Frame 1 creates texture 1 (two levels), 2 (one) and the 8x8 colour target 5, fills them and writes both surfaces.
rhi::FrameList first_frame() {
    rhi::FrameList f;
    f.begin_frame(1);
    f.create_texture(1, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 4, 4, 2});
    f.create_texture(2, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 8, 8, 1});
    f.create_texture(5, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 8, 8, 1, rhi::TextureUsage::ColorTarget});
    const std::vector<uint8_t> level0 = bytes_of(64, 1), level1 = bytes_of(16, 2), other = bytes_of(256, 3);
    f.update_texture(1, 0, f.append(level0.data(), level0.size()));
    f.update_texture(1, 1, level1.data(), level1.size());
    f.update_texture(2, 0, other.data(), other.size());
    f.begin_pass(rhi::Target{5, 0}, colour_clear(0.25f));
    f.draw(rhi_test::color_draw(f, rhi_test::full_screen_triangle(0, 1, 0, 1)));
    f.end_pass();
    f.begin_pass(rhi::Target::Backbuffer, colour_clear(0.5f));
    f.end_pass();
    f.present();
    return f;
}

// Frame 2: a back-buffer pass that keeps the colour it holds, a draw sampling texture 1 and one sampling target 5, a
// new level for texture 1 and a texture created and sampled in the same frame.
rhi::FrameList second_frame() {
    rhi::FrameList f;
    f.begin_frame(2);
    f.create_texture(7, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 2, 2, 1});
    const std::vector<uint8_t> fresh = bytes_of(64, 9), seven = bytes_of(16, 4);
    f.update_texture(1, 0, fresh.data(), fresh.size());
    f.update_texture(7, 0, seven.data(), seven.size());
    f.begin_pass(rhi::Target::Backbuffer, rhi::ClearOp{});
    f.draw(sampling_draw(f, 1));
    f.draw(sampling_draw(f, 5));
    f.draw(sampling_draw(f, 7));
    f.end_pass();
    f.present();
    return f;
}

// Frame 3: a pass on target 5 that keeps its colour, a draw sampling texture 1, texture 2 destroyed.
rhi::FrameList third_frame() {
    rhi::FrameList f;
    f.begin_frame(3);
    f.begin_pass(rhi::Target{5, 0}, rhi::ClearOp{});
    f.draw(sampling_draw(f, 1));
    f.end_pass();
    f.begin_pass(rhi::Target::Backbuffer, colour_clear(0.75f));
    f.end_pass();
    f.destroy_texture(2);
    f.present();
    return f;
}

FrameRecord read_record(const fs::path& folder, uint64_t frame) {
    FrameRecord record;
    std::string err;
    REQUIRE_MESSAGE(read_frame_record_file(folder / frame_record_file_name(frame), record, err), err);
    return record;
}

}  // namespace

TEST_CASE("the recorder writes the frames of its range with the state they start from, and no others") {
    TempFolder folder;
    Recording r = make_recording(folder.path(), RecordRange{2, 3});
    std::string err;
    const rhi::FrameList frames[] = {first_frame(), second_frame(), third_frame()};
    for (const rhi::FrameList& frame : frames) REQUIRE_MESSAGE(r.backend->execute(frame, err), err);

    std::vector<fs::path> files;
    REQUIRE_MESSAGE(list_frame_records(folder.path(), files, err), err);
    REQUIRE(files.size() == 2);
    CHECK(files[0].filename() == frame_record_file_name(2));
    CHECK(files[1].filename() == frame_record_file_name(3));

    // Frame 2 starts from frame 1's state: its textures, their old bytes, and the colour its surfaces hold.
    const FrameRecord two = read_record(folder.path(), 2);
    CHECK(compare_frames(two.frame, frames[1]) == "");
    REQUIRE(two.alive.size() == 3);   // 1, 2 and 5; texture 7 is created by the frame itself
    CHECK(two.alive[0].id == 1);
    CHECK(two.alive[1].id == 2);
    CHECK(two.alive[2].id == 5);
    CHECK(two.alive[2].desc.usage == rhi::TextureUsage::ColorTarget);
    REQUIRE(two.sampled.size() == 1);   // texture 1 only: 2 is not drawn, 5 is a target, 7 has no start state
    CHECK(two.sampled[0].id == 1);
    REQUIRE(two.sampled[0].levels.size() == 2);
    CHECK(two.sampled[0].levels[0].bytes == bytes_of(64, 1));   // before frame 2's own update
    CHECK(two.sampled[0].levels[1].bytes == bytes_of(16, 2));
    REQUIRE(two.targets.size() == 2);   // the back buffer (the pass keeps it) then target 5 (a draw samples it)
    CHECK(two.targets[0].id == kBackBufferTarget);
    CHECK(two.targets[0].width == 640);
    CHECK(two.targets[0].unavailable.empty());
    CHECK(two.targets[0].rgba[(5 * 640 + 9) * 4 + 0] == 9);
    CHECK(two.targets[0].rgba[(5 * 640 + 9) * 4 + 1] == 35);
    CHECK(two.targets[1].id == 5);
    CHECK(two.targets[1].width == 8);
    CHECK(two.targets[1].rgba[(3 * 8 + 2) * 4 + 0] == uint8_t(5 * 31 + 2));
    CHECK(two.recorder.emitter_sha256 == rhi::gxm::m17::current_build_identity().emitter_sha256);

    // Frame 3 starts from frame 2's: texture 7 exists, texture 1's level 0 is the new one, and only target 5 is read
    // (the back buffer pass clears).
    const FrameRecord three = read_record(folder.path(), 3);
    CHECK(compare_frames(three.frame, frames[2]) == "");
    REQUIRE(three.alive.size() == 4);
    CHECK(three.alive[3].id == 7);
    REQUIRE(three.sampled.size() == 1);
    CHECK(three.sampled[0].levels[0].bytes == bytes_of(64, 9));
    CHECK(three.sampled[0].levels[1].bytes == bytes_of(16, 2));
    REQUIRE(three.targets.size() == 1);
    CHECK(three.targets[0].id == 5);

    // The colour was read before each frame it belongs to ran, and nothing was read for frames outside the range.
    const std::vector<std::string> expected = {"execute 1", "read 0", "read 5", "execute 2", "read 5", "execute 3"};
    CHECK(r.inner->events == expected);
    REQUIRE(r.log.size() == 2);
    CHECK(r.log[0] == "frame record: frame 2 written (3 textures alive, 1 sampled, 2 target colours)");
    r.backend->report_statistics();
    REQUIRE(r.log.size() == 3);
    CHECK(r.log[2] == "frame record: 2 frames written to " + folder.path().string() + ", 0 that cannot be replayed "
                      "(colour history unavailable)");
}

TEST_CASE("a surface no earlier pass wrote is not read, and is not in the recording") {
    TempFolder folder;
    Recording r = make_recording(folder.path(), RecordRange{1, 1});
    rhi::FrameList f;
    f.begin_frame(1);
    f.create_texture(5, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 8, 8, 1, rhi::TextureUsage::ColorTarget});
    f.begin_pass(rhi::Target::Backbuffer, rhi::ClearOp{});   // keeps the back buffer, which nothing has written yet
    f.end_pass();
    f.begin_pass(rhi::Target{5, 0}, rhi::ClearOp{});         // keeps target 5, created just now
    f.end_pass();
    f.present();
    std::string err;
    REQUIRE_MESSAGE(r.backend->execute(f, err), err);
    CHECK(r.inner->events == std::vector<std::string>{"execute 1"});
    const FrameRecord record = read_record(folder.path(), 1);
    CHECK(record.alive.empty());
    CHECK(record.targets.empty());
}

TEST_CASE("a surface the frame writes before it reads is not read from the renderer") {
    TempFolder folder;
    Recording r = make_recording(folder.path(), RecordRange{2, 2});
    std::string err;
    REQUIRE_MESSAGE(r.backend->execute(first_frame(), err), err);
    rhi::FrameList f;
    f.begin_frame(2);
    f.begin_pass(rhi::Target{5, 0}, colour_clear(0.1f));     // clears target 5 ...
    f.end_pass();
    f.begin_pass(rhi::Target::Backbuffer, colour_clear(0.2f));
    f.draw(sampling_draw(f, 5));                              // ... so sampling it reads the frame's own contents
    f.end_pass();
    f.present();
    REQUIRE_MESSAGE(r.backend->execute(f, err), err);
    CHECK(r.inner->events == std::vector<std::string>{"execute 1", "execute 2"});
    CHECK(read_record(folder.path(), 2).targets.empty());
}

TEST_CASE("a renderer that cannot read colour back leaves the target unavailable, with its reason") {
    TempFolder folder;
    std::string err;
    std::vector<std::string> log;
    auto backend = create_recording_backend(rhi::create_null_backend(), folder.path(), RecordRange{2, 2},
                                            [&log](const std::string& line) { log.push_back(line); }, err);
    REQUIRE_MESSAGE(backend, err);
    CHECK(std::string(backend->name()) == "null");
    REQUIRE_MESSAGE(backend->execute(first_frame(), err), err);
    REQUIRE_MESSAGE(backend->execute(second_frame(), err), err);
    const FrameRecord record = read_record(folder.path(), 2);
    REQUIRE(record.targets.size() == 2);
    for (const TargetColour& target : record.targets) {
        CHECK(target.unavailable == "the null renderer cannot read back colour");
        CHECK(target.rgba.empty());
    }
    CHECK(record.targets[1].width == 8);   // its size is kept, so the file still says what was needed
    REQUIRE(log.size() == 1);
    CHECK(log[0] == "frame record: frame 2 written (3 textures alive, 1 sampled, 2 target colours, 2 unavailable: "
                    "cannot be replayed)");
    backend->report_statistics();
    CHECK(log.back().find("1 that cannot be replayed") != std::string::npos);
}

TEST_CASE("an invalid frame is left to the renderer to refuse, and is not recorded") {
    TempFolder folder;
    Recording r = make_recording(folder.path(), RecordRange{1, 1});
    rhi::FrameList f;
    f.begin_frame(1);   // no Present
    std::string err;
    CHECK_FALSE(r.backend->execute(f, err));
    CHECK(err == "a frame must end with Present");
    std::vector<fs::path> files;
    REQUIRE(list_frame_records(folder.path(), files, err));
    CHECK(files.empty());
}

TEST_CASE("a recording backend refuses what it cannot record into") {
    TempFolder folder;
    std::string err;
    CHECK_FALSE(create_recording_backend(nullptr, folder.path(), RecordRange{1, 2}, {}, err));
    CHECK(err == "--record-frames: there is no renderer to record");
    CHECK_FALSE(create_recording_backend(rhi::create_null_backend(), folder.path(), RecordRange{0, 2}, {}, err));
    CHECK(err == "--record-frames: frame numbers start at 1");
    CHECK_FALSE(create_recording_backend(rhi::create_null_backend(), folder.path(), RecordRange{5, 4}, {}, err));
    CHECK(err == "--record-frames: the last frame is before the first");
    CHECK_FALSE(create_recording_backend(rhi::create_null_backend(), folder.path(), RecordRange{1, 10001}, {}, err));
    CHECK(err == "--record-frames: at most 10000 frames can be recorded at once");
    CHECK(create_recording_backend(rhi::create_null_backend(), folder.path(), RecordRange{1, 10000}, {}, err));
    CHECK_FALSE(create_recording_backend(rhi::create_null_backend(), fs::path(__FILE__).parent_path(), RecordRange{1, 2},
                                         {}, err));
    CHECK(err.rfind("--record-dir: ", 0) == 0);
    CHECK(err.find("inside the repository") != std::string::npos);
    CHECK_FALSE(create_recording_backend(rhi::create_null_backend(), folder.path() / "missing", RecordRange{1, 2}, {},
                                         err));
    CHECK(err.find("is not a folder") != std::string::npos);
}

TEST_CASE("the frame queue keeps every probed and recorded frame") {
    const RecordRange range{3, 5};
    CHECK(frames_to_keep({}, nullptr).empty());
    CHECK(frames_to_keep({9, 4, 1}, nullptr) == std::vector<uint64_t>{1, 4, 9});
    CHECK(frames_to_keep({9, 4, 1}, &range) == std::vector<uint64_t>{1, 3, 4, 5, 9});
    const RecordRange bad{0, 2};
    CHECK(frames_to_keep({7}, &bad) == std::vector<uint64_t>{7});   // an unusable range keeps nothing (the host refuses it)
}

TEST_CASE("the recording backend passes everything else through to the renderer") {
    TempFolder folder;
    Recording r = make_recording(folder.path(), RecordRange{100, 100});
    CHECK(std::string(r.backend->name()) == "null");
    CHECK_FALSE(r.backend->supports_nv2a_vertices());
    std::string err;
    REQUIRE_MESSAGE(r.backend->execute(first_frame(), err), err);
    rhi::ColorImage image;
    REQUIRE_MESSAGE(r.backend->read_color_image(5, image, err), err);   // the wrapper itself is readable
    CHECK(image.width == 8);
    CHECK_FALSE(r.backend->read_color_image(99, image, err));
    CHECK(err == "texture 99 is not a live colour target");
    std::vector<fs::path> files;
    REQUIRE(list_frame_records(folder.path(), files, err));
    CHECK(files.empty());
}
