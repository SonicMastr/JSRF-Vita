#include <doctest/doctest.h>
#include "gxm/m17/uniform_plan.h"
#include "../xshader/microcode_builder.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

// M17-D6 uniform block planner (plan Task 13).
using namespace rhi;
using namespace rhi::gxm::m17;

namespace {
namespace xt = xshader_test;

constexpr size_t round_up_64(size_t bytes) { return (bytes + 63) / 64 * 64; }

// ---- NV2A programs and draws ----

std::vector<uint32_t> static_words() { return xt::vs144_like_program(); }

std::vector<uint32_t> relative_words() {
    // arl a0, v15 ; mov oD0, c[a0 + 0] ; mov oPos, v0 (END)
    xt::Fields arl;
    arl.mac = xt::kMacArl; arl.a_mux = xt::kMuxInput; arl.input = 15;
    xt::Fields read;
    read.mac = xt::kMacMov; read.a_mux = xt::kMuxConstant; read.relative = 1;
    read.constant = 96; read.out_mask = 15; read.out_address = xt::output_address(3);
    xt::Fields position;
    position.mac = xt::kMacMov; position.a_mux = xt::kMuxInput;
    position.out_mask = 15; position.out_address = 0; position.final = 1;
    return xt::program({xt::encode(arl), xt::encode(read), xt::encode(position)});
}

std::shared_ptr<const VertexProgramSnapshot> snapshot(const std::vector<uint32_t>& words, bool relative,
                                                      bool bounded_lowering = false) {
    xshader::VertexGlslLimits limits;
    if (relative) { limits.constants = 192; limits.relative_constants = true; }
    if (bounded_lowering) limits.arithmetic = xshader::VertexArithmetic::Bounded;
    std::string reason;
    auto shader = VertexProgramSnapshot::create_microcode(words.data(), words.size(), limits, reason);
    REQUIRE_MESSAGE(bool(shader), reason);
    return shader;
}

std::shared_ptr<const VertexDrawData> draw_data(const std::shared_ptr<const VertexProgramSnapshot>& shader,
                                                uint64_t generation, bool attributes_bounded = false,
                                                float first_constant = 0) {
    float constants[192][4]{};
    for (auto slot : shader->lowered().constants) constants[slot][0] = first_constant + float(slot);
    std::string reason;
    auto data = VertexDrawData::create(shader, constants, 640, 480, 1, reason, attributes_bounded, generation);
    REQUIRE_MESSAGE(bool(data), reason);
    return data;
}

// ---- fragment keys ----

constexpr uint32_t kStageCount = 34, kFlags = 35, kTextureModes = 36, kTextures = 40, kAlpha = 41;
constexpr uint32_t kFinalAbcd = 32, kFinalEfg = 33;
constexpr uint32_t kUniqueC0 = 2, kUniqueC1 = 4;

// One combiner input byte: register in bits 0-3, bit 4 alpha channel, mapping in bits 5-7 (combiner_source.cpp).
constexpr uint32_t input_byte(uint32_t reg) { return reg; }
constexpr uint32_t four_inputs(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return a << 24 | b << 16 | c << 8 | d; }
constexpr uint32_t kC0 = 1, kC1 = 2, kFog = 3, kR0 = 12;

FragmentProgramKey combiner_key(uint32_t stages) {
    FragmentProgramKey key;
    key.family = Family::Combiner;
    key.combiner.words[kStageCount] = stages;
    key.certified_alpha = CompareFunc::Always;
    key.combiner.words[kAlpha] = uint32_t(CompareFunc::Always);
    return key;
}

void set_stage_inputs(FragmentProgramKey& key, uint32_t stage, uint32_t rgb_in, uint32_t alpha_in) {
    key.combiner.words[stage * 4] = rgb_in;
    key.combiner.words[stage * 4 + 2] = alpha_in;
}

// Stage `index` samples a PROJECT2D texture.
void sample_stage(FragmentProgramKey& key, unsigned index, BiasForm bias = BiasForm::Dropped) {
    key.combiner.words[kTextureModes + index] = 1;
    key.combiner.words[kTextures] |= 1u << index;
    key.reads[index].bias = bias;
}

FragmentProgramKey stage_key(CompareFunc alpha) {
    FragmentProgramKey key;
    key.family = Family::Stage;
    key.stage.values[0] = uint8_t(StageOp::SelectArg1);
    key.stage.values[1] = uint8_t(StageArg::Texture);
    key.stage.values[2] = uint8_t(StageArg::Current);
    key.stage.values[12] = uint8_t(alpha);
    key.certified_alpha = alpha;
    return key;
}

bool has_field(const std::vector<FieldRef>& layout, FieldId id, uint8_t index) {
    for (const auto& field : layout)
        if (field.id == id && field.index == index) return true;
    return false;
}
const FieldRef* find_field(const std::vector<FieldRef>& layout, FieldId id, uint8_t index) {
    for (const auto& field : layout)
        if (field.id == id && field.index == index) return &field;
    return nullptr;
}

float float_at(const Block& block, size_t offset) {
    REQUIRE(block.data != nullptr);
    REQUIRE(offset + 4 <= block.data_bytes);
    float value;
    std::memcpy(&value, block.data + offset, 4);
    return value;
}

}  // namespace

TEST_CASE("uniform plan: equal generation, snapshot and lowering reuse the NV2A block") {
    UniformPlanner planner;
    const auto shader = snapshot(static_words(), false);
    const auto first = draw_data(shader, 7);
    const auto second = draw_data(shader, 7);

    const Block a = planner.nv2a_constants(*first, false);
    CHECK_FALSE(a.reuse);
    const Block b = planner.nv2a_constants(*second, false);
    CHECK(b.reuse);
    CHECK(b.bytes == a.bytes);

    // A different generation writes a new block, and the block after that compares against it.
    const auto third = draw_data(shader, 8);
    CHECK_FALSE(planner.nv2a_constants(*third, false).reuse);
    CHECK(planner.nv2a_constants(*third, false).reuse);
}

TEST_CASE("uniform plan: a different snapshot under the same generation writes a new NV2A block") {
    UniformPlanner planner;
    // Two snapshots of one program are two objects: the generation alone says the constants are equal, but a block is
    // only reused for the program that owns it (the constant list is the program's).
    const auto one = snapshot(static_words(), false);
    const auto other = snapshot(static_words(), false);
    REQUIRE(one.get() != other.get());
    CHECK_FALSE(planner.nv2a_constants(*draw_data(one, 5), false).reuse);
    CHECK_FALSE(planner.nv2a_constants(*draw_data(other, 5), false).reuse);
    // Back on the first program the block of the second is no help.
    CHECK_FALSE(planner.nv2a_constants(*draw_data(one, 5), false).reuse);
}

TEST_CASE("uniform plan: the bounded and the strict lowering of one snapshot do not share an NV2A block") {
    UniformPlanner planner;
    const auto shader = snapshot(static_words(), false, true);
    REQUIRE(shader->bounded_lowering() != nullptr);
    const auto strict = draw_data(shader, 3, false);
    const auto bounded = draw_data(shader, 3, true);
    REQUIRE(&strict->lowering() != &bounded->lowering());
    CHECK_FALSE(planner.nv2a_constants(*strict, false).reuse);
    CHECK_FALSE(planner.nv2a_constants(*bounded, true).reuse);
    CHECK(planner.nv2a_constants(*bounded, true).reuse);
}

TEST_CASE("uniform plan: generation 0 means unknown and never reuses") {
    UniformPlanner planner;
    const auto shader = snapshot(static_words(), false);
    CHECK_FALSE(planner.nv2a_constants(*draw_data(shader, 0), false).reuse);
    CHECK_FALSE(planner.nv2a_constants(*draw_data(shader, 0), false).reuse);
    CHECK_FALSE(planner.nv2a_constants(*draw_data(shader, 0), false).reuse);
}

TEST_CASE("uniform plan: restart_reuse forgets every block, so no block is reused across frames") {
    UniformPlanner planner;
    const auto shader = snapshot(static_words(), false);
    CHECK_FALSE(planner.nv2a_constants(*draw_data(shader, 9), false).reuse);
    CHECK(planner.nv2a_constants(*draw_data(shader, 9), false).reuse);
    planner.restart_reuse();
    CHECK_FALSE(planner.nv2a_constants(*draw_data(shader, 9), false).reuse);

    const VertexUniforms uniforms{};
    CHECK_FALSE(planner.fixed_block(uniforms).reuse);
    CHECK(planner.fixed_block(uniforms).reuse);
    planner.restart_reuse();
    CHECK_FALSE(planner.fixed_block(uniforms).reuse);

    DrawCall draw;
    auto key = stage_key(CompareFunc::Greater);
    CHECK_FALSE(planner.fragment_block(key, draw).reuse);
    CHECK(planner.fragment_block(key, draw).reuse);
    planner.restart_reuse();
    CHECK_FALSE(planner.fragment_block(key, draw).reuse);
}

TEST_CASE("uniform plan: relative-addressed blocks are 3072 bytes and static ones 16 bytes a binding, rounded to 64") {
    UniformPlanner planner;
    const auto relative = snapshot(relative_words(), true);
    REQUIRE(relative->lowered().relative_constants);
    const auto relative_data = draw_data(relative, 1);
    const Block big = planner.nv2a_constants(*relative_data, false);
    CHECK(big.bytes == 3072);
    CHECK(big.align == 64);

    const auto statics = snapshot(static_words(), false);
    const auto static_data = draw_data(statics, 2);
    const size_t bindings = static_data->lowering().constants.size();
    REQUIRE(bindings > 0);
    REQUIRE(bindings < 192);
    const Block small = planner.nv2a_constants(*static_data, false);
    CHECK(small.bytes == round_up_64(16 * bindings));
    CHECK(small.bytes % 64 == 0);
    CHECK(small.data_bytes == 16 * bindings);
    CHECK(small.align == 64);
}

TEST_CASE("uniform plan: a bounded relative-addressed program reads a zero row, the 192 registers and a zero row") {
    // xshader glsl_vertex.cpp padded_constants: the bounded Cg declares nv_constants[194] and reads register K at row
    // K + 1; every relative read outside c[-96..95] lands on row 0 or 193, which must hold zeros (facts section 4).
    UniformPlanner planner;
    const auto relative = snapshot(relative_words(), true, true);
    REQUIRE(relative->bounded_lowering() != nullptr);
    float registers[192][4];
    for (unsigned slot = 0; slot < 192; ++slot)
        for (unsigned lane = 0; lane < 4; ++lane) registers[slot][lane] = float(1000 * slot + lane + 1);   // no zero
    std::string reason;
    const auto data = VertexDrawData::create(relative, registers, 640, 480, 1, reason, true, 4);
    REQUIRE_MESSAGE(bool(data), reason);
    REQUIRE(data->lowering().arithmetic == xshader::VertexArithmetic::Bounded);

    const Block block = planner.nv2a_constants(*data, true);
    CHECK(block.zero_before == 16);
    CHECK(block.zero_after == 16);
    CHECK(block.data_bytes == 3072);
    CHECK(block.bytes == 3136);   // 194 rows, 3,104 bytes, rounded to 64
    CHECK(block.bytes % block.align == 0);

    // What the GPU reads: copy_block writes every byte of the 194 rows over a slot full of garbage.
    std::vector<uint8_t> slot(block.bytes, 0xA5);
    copy_block(block, slot.data());
    const auto row = [&](size_t index, size_t lane) {
        float value;
        std::memcpy(&value, slot.data() + 16 * index + 4 * lane, sizeof value);
        return value;
    };
    for (size_t lane = 0; lane < 4; ++lane) {
        CHECK(row(0, lane) == 0.0f);
        CHECK(std::signbit(row(0, lane)) == false);       // +0, what nv_constant_at returns outside the file
        CHECK(row(193, lane) == 0.0f);
        CHECK(std::signbit(row(193, lane)) == false);
    }
    for (size_t slot_index = 0; slot_index < 192; ++slot_index)
        for (size_t lane = 0; lane < 4; ++lane) CHECK(row(slot_index + 1, lane) == registers[slot_index][lane]);

    // A bounded key's strict fallback (spec M17-D11) binds the strict program, which reads the 192-entry array.
    const Block strict = planner.nv2a_constants(*data, false);
    CHECK_FALSE(strict.reuse);   // same draw, other layout: not the block written above
    CHECK(strict.zero_before == 0);
    CHECK(strict.zero_after == 0);
    CHECK(strict.bytes == 3072);
    CHECK_FALSE(planner.nv2a_constants(*data, true).reuse);   // and back
    CHECK(planner.nv2a_constants(*data, true).reuse);

    // A bounded program without relative addressing keeps its static bindings unpadded.
    const auto statics = snapshot(static_words(), false, true);
    const auto static_data = draw_data(statics, 5, true);
    REQUIRE(&static_data->lowering() != &statics->lowered());
    const Block plain = planner.nv2a_constants(*static_data, true);
    CHECK(plain.zero_before == 0);
    CHECK(plain.zero_after == 0);
    CHECK(plain.data_bytes == 16 * static_data->constants().size());
}

TEST_CASE("uniform plan: copy_block writes the payload of an unpadded block as it is") {
    UniformPlanner planner;
    const auto shader = snapshot(static_words(), false);
    const auto data = draw_data(shader, 4, false, 100.0f);
    const Block block = planner.nv2a_constants(*data, false);
    std::vector<uint8_t> slot(block.bytes, 0xA5);
    copy_block(block, slot.data());
    CHECK(std::memcmp(slot.data(), block.data, block.data_bytes) == 0);
    if (block.data_bytes < block.bytes) CHECK(slot[block.data_bytes] == 0xA5);   // the padding is not the program's
}

TEST_CASE("uniform plan: the NV2A payload is the draw's constants in binding order") {
    UniformPlanner planner;
    const auto shader = snapshot(static_words(), false);
    const auto data = draw_data(shader, 4, false, 100.0f);
    const Block block = planner.nv2a_constants(*data, false);
    REQUIRE(block.data != nullptr);
    REQUIRE(block.data_bytes == 16 * data->constants().size());
    for (size_t i = 0; i < data->constants().size(); ++i)
        CHECK(float_at(block, 16 * i) == data->constants()[i][0]);
}

TEST_CASE("uniform plan: a program with no constants plans no NV2A block and counts nothing") {
    UniformPlanner planner;
    xt::Fields position;
    position.mac = xt::kMacMov; position.a_mux = xt::kMuxInput;
    position.out_mask = 15; position.out_address = 0; position.final = 1;
    const auto shader = snapshot(xt::program({xt::encode(position)}), false);
    REQUIRE(shader->lowered().constants.empty());
    const Block block = planner.nv2a_constants(*draw_data(shader, 6), false);
    CHECK(block.bytes == 0);
    CHECK_FALSE(block.reuse);
    CHECK(planner.stats().nv2a.total() == 0);
}

TEST_CASE("uniform plan: the fixed block is VertexUniforms with world_view_proj's z column doubled") {
    // fixed_vertex_cg.h: the program's clip z is z - w because the CPU writes the z column times 2.
    UniformPlanner planner;
    VertexUniforms uniforms{};
    for (int i = 0; i < 16; ++i) uniforms.world_view_proj[i] = float(i) + 0.25f;
    for (int i = 0; i < 16; ++i) uniforms.world_view[i] = float(100 + i);
    uniforms.ambient[3] = 7.0f;
    const Block block = planner.fixed_block(uniforms);
    REQUIRE(block.data_bytes == sizeof(VertexUniforms));
    VertexUniforms written;
    std::memcpy(&written, block.data, sizeof written);
    for (int i = 0; i < 16; ++i)
        CHECK(written.world_view_proj[i] == (i % 4 == 2 ? 2.0f : 1.0f) * uniforms.world_view_proj[i]);
    CHECK(std::memcmp(written.world_view, uniforms.world_view, sizeof uniforms.world_view) == 0);
    CHECK(written.ambient[3] == 7.0f);
    // The same uniforms reuse the block; a changed z entry does not.
    CHECK(planner.fixed_block(uniforms).reuse);
    uniforms.world_view_proj[6] = -1.0f;
    CHECK_FALSE(planner.fixed_block(uniforms).reuse);
}

TEST_CASE("uniform plan: fixed reuse compares against the host copy") {
    UniformPlanner planner;
    VertexUniforms uniforms{};
    for (int i = 0; i < 16; ++i) uniforms.world_view_proj[i] = float(i);
    uniforms.light_direction[1] = 0.5f;

    // The block is the struct with world_view_proj's z column doubled (fixed_vertex_cg.h).
    const auto as_written = [](VertexUniforms values) {
        for (int row = 0; row < 4; ++row) values.world_view_proj[4 * row + 2] *= 2.0f;
        return values;
    };
    const Block first = planner.fixed_block(uniforms);
    CHECK_FALSE(first.reuse);
    CHECK(first.bytes == 384);
    CHECK(first.data_bytes == sizeof(VertexUniforms));
    VertexUniforms expected = as_written(uniforms);
    CHECK(std::memcmp(first.data, &expected, sizeof expected) == 0);

    CHECK(planner.fixed_block(uniforms).reuse);

    uniforms.ambient[3] = 1.0f;   // the very last float
    const Block changed = planner.fixed_block(uniforms);
    CHECK_FALSE(changed.reuse);
    expected = as_written(uniforms);
    CHECK(std::memcmp(changed.data, &expected, sizeof expected) == 0);
    CHECK(planner.fixed_block(uniforms).reuse);

    // Bit patterns, not float equality: -0 is a different block from +0.
    VertexUniforms zero{}, negative_zero{};
    negative_zero.material_diffuse[0] = -0.0f;
    planner.restart_reuse();
    CHECK_FALSE(planner.fixed_block(zero).reuse);
    CHECK_FALSE(planner.fixed_block(negative_zero).reuse);
}

TEST_CASE("uniform plan: fragment reuse compares against the host copy of the last block") {
    UniformPlanner planner;
    auto key = combiner_key(1);
    set_stage_inputs(key, 0, four_inputs(kC0, kR0, kC1, 0), 0);
    DrawCall draw;
    draw.combiner.c0[0][0] = 0.25f;
    draw.combiner.c1[0][1] = 0.75f;

    const Block first = planner.fragment_block(key, draw);
    CHECK_FALSE(first.reuse);
    CHECK(float_at(first, 0) == 0.25f);        // c0
    CHECK(float_at(first, 16 + 4) == 0.75f);   // c1.y
    CHECK(planner.fragment_block(key, draw).reuse);

    draw.combiner.c0[0][2] = 1.0f;
    CHECK_FALSE(planner.fragment_block(key, draw).reuse);
    CHECK(planner.fragment_block(key, draw).reuse);

    // A value the program does not read cannot make a new block.
    draw.combiner.c0[3][0] = 9.0f;
    draw.combiner.final_c0[0] = 9.0f;
    draw.combiner.bump[1][0] = 9.0f;
    CHECK(planner.fragment_block(key, draw).reuse);
}

TEST_CASE("uniform plan: fragment reuse needs the same layout, not only the same bytes") {
    UniformPlanner planner;
    DrawCall draw;   // every uniform zero, so both blocks are 16 zero bytes
    auto reads_c0 = combiner_key(1);
    set_stage_inputs(reads_c0, 0, four_inputs(kC0, kR0, 0, 0), 0);
    auto reads_c1 = combiner_key(1);
    set_stage_inputs(reads_c1, 0, four_inputs(kC1, kR0, 0, 0), 0);
    REQUIRE(fragment_layout(reads_c0) != fragment_layout(reads_c1));
    CHECK_FALSE(planner.fragment_block(reads_c0, draw).reuse);
    CHECK_FALSE(planner.fragment_block(reads_c1, draw).reuse);
    CHECK(planner.fragment_block(reads_c1, draw).reuse);
    // A key with the same layout shares the block: the program reads the same registers.
    const FragmentProgramKey copy = reads_c1;
    CHECK(planner.fragment_block(copy, draw).reuse);
}

TEST_CASE("uniform plan: the fragment block holds the alpha threshold and the LOD bias of a ShaderBias stage") {
    UniformPlanner planner;
    auto key = stage_key(CompareFunc::Greater);
    key.reads[0].bias = BiasForm::ShaderBias;
    DrawCall draw;
    draw.pixel_uniforms.alpha_ref = 128.0f / 255.0f;
    draw.textures[0].sampler.lod_bias = -0.8f;
    draw.textures[1].sampler.lod_bias = 3.3f;   // stage 1 is not sampled: not written

    const auto layout = fragment_layout(key);
    const FieldRef* alpha = find_field(layout, FieldId::AlphaThreshold, 0);
    const FieldRef* bias = find_field(layout, FieldId::LodBias, 0);
    REQUIRE(alpha != nullptr);
    REQUIRE(bias != nullptr);
    CHECK(*alpha == FieldRef{FieldId::AlphaThreshold, 0, 0, 4});   // one float
    CHECK(*bias == FieldRef{FieldId::LodBias, 0, 4, 4});            // right after it

    const Block block = planner.fragment_block(key, draw);
    // Greater 128 keeps byte >= 129: the threshold of 129, the smallest alpha whose byte is 129.
    CHECK(float_at(block, alpha->offset) == alpha_byte_threshold(129));
    CHECK(float_at(block, bias->offset) == -0.8f);
    CHECK(block.bytes == 64);
}

namespace {
// The alpha test's byte as spec M17-D1 defines it, in float32 steps: floor(f32(f32(alpha * 255) + 0.5)).
int reference_byte(float alpha) {
    const float scaled = alpha * 255.0f;
    const float shifted = scaled + 0.5f;
    return int(std::floor(shifted));
}
float float_bits(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}
}  // namespace

TEST_CASE("uniform plan: each alpha threshold is the first float whose byte reaches it") {
    // reference_byte rises with alpha, so these two checks per k prove `alpha >= t[k]` is `byte >= k` for every float:
    // t[k] has the byte and the float just below it does not.
    float previous = -1.0f;
    for (int k = 1; k <= 255; ++k) {
        const float threshold = alpha_byte_threshold(k);
        CAPTURE(k);
        CHECK(threshold > previous);
        CHECK(threshold > 0.0f);
        CHECK(threshold <= 1.0f);
        CHECK(reference_byte(threshold) >= k);
        CHECK(reference_byte(std::nextafter(threshold, 0.0f)) < k);
        previous = threshold;
    }
    // Below 1 and above 255 the thresholds sit outside the clamped alpha range [0, 1].
    CHECK(alpha_byte_threshold(0) == -1.0f);
    CHECK(alpha_byte_threshold(-5) == -1.0f);
    CHECK(alpha_byte_threshold(256) == 2.0f);
    CHECK(alpha_byte_threshold(1000) == 2.0f);
    // The half-byte points and their neighbours, and a stride through every float in [0, 1].
    std::vector<float> alphas;
    for (int k = 0; k <= 255; ++k) {
        for (const float centre : {float(k) / 255.0f, (float(k) - 0.5f) / 255.0f, (float(k) + 0.5f) / 255.0f}) {
            if (centre < 0.0f || centre > 1.0f) continue;
            float value = centre;
            for (int step = 0; step < 4; ++step) value = std::nextafter(value, 0.0f);
            for (int step = 0; step < 9; ++step, value = std::nextafter(value, 2.0f))
                if (value >= 0.0f && value <= 1.0f) alphas.push_back(value);
        }
    }
    for (uint32_t bits = 0; bits <= 0x3F800000u; bits += 1009) alphas.push_back(float_bits(bits));
    std::vector<float> thresholds;
    for (int k = 1; k <= 255; ++k) thresholds.push_back(alpha_byte_threshold(k));
    size_t checked = 0;
    for (const float alpha : alphas) {
        const int byte = reference_byte(alpha);
        // The thresholds alpha reaches (they ascend, so a search counts them): byte of them.
        const auto above = int(std::upper_bound(thresholds.begin(), thresholds.end(), alpha) - thresholds.begin());
        if (above != byte) {
            FAIL_CHECK("alpha " << alpha << ": byte " << byte << ", thresholds reached " << above);
            break;
        }
        ++checked;
    }
    CHECK(checked > 1000000);
}

TEST_CASE("uniform plan: the reference byte of every ALPHAREF is the byte xd3d8 wrote") {
    for (int byte = 0; byte <= 255; ++byte) {
        CAPTURE(byte);
        CHECK(alpha_reference_byte(float(byte) / 255.0f) == byte);   // draw_state.cpp: (rs & 0xFF) / 255.0f
    }
}

TEST_CASE("uniform plan: the alpha thresholds keep exactly the pixels the byte compare keeps") {
    // Every compare, every ALPHAREF, and alphas at, between and around every byte: the decision the program makes from
    // the block (gles2::native_cg_alpha_test's keep conditions) against the byte compare of spec M17-D1.
    std::vector<float> alphas = {0.0f, 1.0f};
    for (int k = 0; k <= 255; ++k)
        for (const float centre : {float(k) / 255.0f, (float(k) + 0.5f) / 255.0f}) {
            float value = centre;
            for (int step = 0; step < 2; ++step) value = std::nextafter(value, 0.0f);
            for (int step = 0; step < 5; ++step, value = std::nextafter(value, 2.0f))
                if (value >= 0.0f && value <= 1.0f) alphas.push_back(value);
        }
    UniformPlanner planner;
    size_t decisions = 0;
    for (const CompareFunc compare : {CompareFunc::Never, CompareFunc::Less, CompareFunc::Equal, CompareFunc::LessEqual,
                                      CompareFunc::Greater, CompareFunc::NotEqual, CompareFunc::GreaterEqual}) {
        const auto key = stage_key(compare);
        const auto layout = fragment_layout(key);
        const FieldRef* field = find_field(layout, FieldId::AlphaThreshold, 0);
        REQUIRE(field != nullptr);
        const bool pair = compare == CompareFunc::Equal || compare == CompareFunc::NotEqual;
        CHECK(field->size == (pair ? 8 : 4));
        for (int reference = 0; reference <= 255; ++reference) {
            DrawCall draw;
            draw.pixel_uniforms.alpha_ref = float(reference) / 255.0f;
            const Block block = planner.fragment_block(key, draw);
            const float low = float_at(block, field->offset);
            const float high = pair ? float_at(block, field->offset + 4) : 0.0f;
            for (const float alpha : alphas) {
                const int byte = reference_byte(alpha);
                bool expected = false, kept = false;
                switch (compare) {
                    case CompareFunc::Never: expected = false; kept = alpha >= low; break;
                    case CompareFunc::Less: expected = byte < reference; kept = alpha < low; break;
                    case CompareFunc::Equal: expected = byte == reference; kept = alpha >= low && alpha < high; break;
                    case CompareFunc::LessEqual: expected = byte <= reference; kept = alpha < low; break;
                    case CompareFunc::Greater: expected = byte > reference; kept = alpha >= low; break;
                    case CompareFunc::NotEqual: expected = byte != reference; kept = alpha < low || alpha >= high; break;
                    case CompareFunc::GreaterEqual: expected = byte >= reference; kept = alpha >= low; break;
                    case CompareFunc::Always: break;
                }
                if (kept != expected) {
                    FAIL_CHECK("compare " << int(compare) << " ALPHAREF " << reference << " alpha " << alpha);
                    return;
                }
                ++decisions;
            }
        }
    }
    CHECK(decisions > 7 * 256 * 1000);
}

TEST_CASE("uniform plan: fragment blocks are rounded up to 64 bytes") {
    UniformPlanner planner;
    DrawCall draw;
    auto key = combiner_key(1);
    // Five float4 fields: c0, c1, final c0, final c1, fog colour = 80 bytes, which reserves 128.
    set_stage_inputs(key, 0, four_inputs(kC0, kC1, kFog, 0), 0);
    key.combiner.words[kFinalAbcd] = four_inputs(kC0, kC1, 0, 0);
    // Stage 8 reads: reg 1 and 2 are final_c0 and final_c1. A final combiner needs a non-zero word to run.
    key.combiner.words[kFinalEfg] = 1u << 24;   // e = reg 1 (final_c0)
    const auto layout = fragment_layout(key);
    REQUIRE(has_field(layout, FieldId::FinalC0, 0));
    REQUIRE(has_field(layout, FieldId::FinalC1, 0));
    REQUIRE(has_field(layout, FieldId::FogColor, 0));
    CHECK(fragment_layout_bytes(layout) == 80);
    const Block block = planner.fragment_block(key, draw);
    CHECK(block.bytes == 128);
    CHECK(block.data_bytes == 80);

    // One field is 16 bytes and still reserves a whole cache line.
    auto small = combiner_key(1);
    set_stage_inputs(small, 0, four_inputs(kC0, kR0, 0, 0), 0);
    CHECK(planner.fragment_block(small, draw).bytes == 64);
}

TEST_CASE("uniform plan: a fragment program that reads no uniform plans no block") {
    UniformPlanner planner;
    DrawCall draw;
    auto key = combiner_key(1);
    set_stage_inputs(key, 0, four_inputs(kR0, kR0, 0, 0), 0);
    CHECK(fragment_layout(key).empty());
    const Block block = planner.fragment_block(key, draw);
    CHECK(block.bytes == 0);
    CHECK_FALSE(block.reuse);
    CHECK(block.data == nullptr);
    CHECK(planner.stats().fragment.total() == 0);
}

TEST_CASE("uniform plan: fragment_layout includes the LOD bias for ShaderBias stages and nothing the key does not read") {
    auto key = combiner_key(1);
    set_stage_inputs(key, 0, four_inputs(kC0, kR0, 0, 0), 0);
    key.combiner.words[kAlpha] = uint32_t(CompareFunc::Greater);
    key.certified_alpha = CompareFunc::Greater;
    sample_stage(key, 0, BiasForm::ShaderBias);
    sample_stage(key, 1, BiasForm::ControlWord);   // the bias is in the control word: no uniform
    sample_stage(key, 2, BiasForm::Dropped);
    key.reads[3].bias = BiasForm::ShaderBias;      // stage 3 is not sampled: its bits mean nothing

    const auto layout = fragment_layout(key);
    CHECK(has_field(layout, FieldId::StageC0, 0));
    CHECK(has_field(layout, FieldId::AlphaThreshold, 0));
    CHECK(has_field(layout, FieldId::LodBias, 0));
    CHECK_FALSE(has_field(layout, FieldId::LodBias, 1));
    CHECK_FALSE(has_field(layout, FieldId::LodBias, 2));
    CHECK_FALSE(has_field(layout, FieldId::LodBias, 3));
    CHECK_FALSE(has_field(layout, FieldId::StageC1, 0));
    CHECK_FALSE(has_field(layout, FieldId::FinalC0, 0));
    CHECK_FALSE(has_field(layout, FieldId::FogColor, 0));
    CHECK_FALSE(has_field(layout, FieldId::Bump, 1));
    CHECK(layout.size() == 3);

    // Fixed order and offsets: c0, the alpha threshold (one float for Greater), then the run of LOD bias lanes; the
    // field of stage n is lane n.
    CHECK(layout[0] == FieldRef{FieldId::StageC0, 0, 0, 16});
    CHECK(layout[1] == FieldRef{FieldId::AlphaThreshold, 0, 16, 4});
    CHECK(layout[2] == FieldRef{FieldId::LodBias, 0, 20, 4});
    CHECK(fragment_layout_bytes(layout) == 32);

    // Stage 2 on ShaderBias gets lane 2 of the same run.
    key.reads[2].bias = BiasForm::ShaderBias;
    key.reads[0].bias = BiasForm::Dropped;
    const auto lanes = fragment_layout(key);
    const FieldRef* lane = find_field(lanes, FieldId::LodBias, 2);
    REQUIRE(lane != nullptr);
    CHECK(lane->offset == 20 + 4 * 2);
    CHECK(lane->size == 4);

    // Equal and NotEqual compare against two thresholds: a float2, on a 64-bit boundary.
    key.combiner.words[kAlpha] = uint32_t(CompareFunc::Equal);
    key.certified_alpha = CompareFunc::Equal;
    const auto pair = fragment_layout(key);
    CHECK(pair[1] == FieldRef{FieldId::AlphaThreshold, 0, 16, 8});
    CHECK(find_field(pair, FieldId::LodBias, 2)->offset == 24 + 4 * 2);
}

TEST_CASE("uniform plan: combiner registers are named by the stage only when the unique flags say so") {
    auto key = combiner_key(3);
    set_stage_inputs(key, 0, four_inputs(kR0, kR0, 0, 0), 0);
    set_stage_inputs(key, 2, four_inputs(kC0, kC1, 0, 0), 0);
    {
        const auto shared = fragment_layout(key);
        CHECK(has_field(shared, FieldId::StageC0, 0));
        CHECK(has_field(shared, FieldId::StageC1, 0));
        CHECK(shared.size() == 2);
    }
    key.combiner.words[kFlags] = kUniqueC0 | kUniqueC1;
    const auto unique = fragment_layout(key);
    CHECK(has_field(unique, FieldId::StageC0, 2));
    CHECK(has_field(unique, FieldId::StageC1, 2));
    CHECK_FALSE(has_field(unique, FieldId::StageC0, 0));
    CHECK(unique.size() == 2);
}

TEST_CASE("uniform plan: stages beyond the stage count and alpha inputs are read as the source reads them") {
    auto key = combiner_key(1);
    set_stage_inputs(key, 0, four_inputs(kR0, kR0, 0, 0), four_inputs(kC1 | 16, 0, 0, 0));   // alpha input: c1.a
    set_stage_inputs(key, 1, four_inputs(kC0, 0, 0, 0), 0);                                    // stage 1 does not run
    const auto layout = fragment_layout(key);
    CHECK(has_field(layout, FieldId::StageC1, 0));
    CHECK_FALSE(has_field(layout, FieldId::StageC0, 0));
}

TEST_CASE("uniform plan: the final combiner reads final c0 and c1, and a plain final reads nothing") {
    auto key = combiner_key(1);
    set_stage_inputs(key, 0, four_inputs(kR0, kR0, 0, 0), 0);
    key.combiner.words[kFinalAbcd] = four_inputs(kC0, 0, 0, 0);
    key.combiner.words[kFinalEfg] = 0;
    CHECK(has_field(fragment_layout(key), FieldId::FinalC0, 0));
    CHECK_FALSE(has_field(fragment_layout(key), FieldId::StageC0, 0));

    // abcd == 0 and efg == 0 is the plain "final = r0" path, which reads no register.
    key.combiner.words[kFinalAbcd] = 0;
    CHECK(fragment_layout(key).empty());

    // The final's alpha input g (efg bits 8-15) reads a register too.
    key.combiner.words[kFinalEfg] = kC1 << 8;
    CHECK(has_field(fragment_layout(key), FieldId::FinalC1, 0));
}

TEST_CASE("uniform plan: bump coefficients are read by BUMPENVMAP stages after stage 0") {
    auto key = combiner_key(1);
    set_stage_inputs(key, 0, four_inputs(kR0, kR0, 0, 0), 0);
    key.combiner.words[kTextureModes + 0] = 1; key.combiner.words[kTextures] |= 1;
    for (unsigned stage = 1; stage < 4; ++stage) { key.combiner.words[kTextureModes + stage] = 6; }
    key.combiner.words[kTextures] |= 1u << 1;   // stage 1 samples
    key.combiner.words[kTextures] |= 1u << 3;   // stage 3 samples; stage 2 has no texture bound
    const auto layout = fragment_layout(key);
    CHECK(has_field(layout, FieldId::Bump, 1));
    CHECK_FALSE(has_field(layout, FieldId::Bump, 2));
    CHECK(has_field(layout, FieldId::Bump, 3));

    // Stage 0 in BUMPENVMAP mode has no previous stage to offset it, so it reads no bump.
    key.combiner.words[kTextureModes + 0] = 6;
    CHECK_FALSE(has_field(fragment_layout(key), FieldId::Bump, 0));

    UniformPlanner planner;
    DrawCall draw;
    draw.combiner.bump[3][2] = 0.125f;
    const Block block = planner.fragment_block(key, draw);
    const FieldRef* bump = find_field(layout, FieldId::Bump, 3);
    REQUIRE(bump != nullptr);
    CHECK(float_at(block, bump->offset + 8) == 0.125f);
}

TEST_CASE("uniform plan: the alpha threshold field exists for Never as well, and not for Always") {
    for (CompareFunc alpha : {CompareFunc::Never, CompareFunc::Less, CompareFunc::GreaterEqual}) {
        CHECK(has_field(fragment_layout(stage_key(alpha)), FieldId::AlphaThreshold, 0));
    }
    // Never keeps nothing: its threshold is above every alpha.
    UniformPlanner planner;
    DrawCall draw;
    draw.pixel_uniforms.alpha_ref = 1.0f;
    CHECK(float_at(planner.fragment_block(stage_key(CompareFunc::Never), draw), 0) == 2.0f);
    CHECK(fragment_layout(stage_key(CompareFunc::Always)).empty());

    auto combiner = combiner_key(1);
    set_stage_inputs(combiner, 0, four_inputs(kR0, kR0, 0, 0), 0);
    CHECK(fragment_layout(combiner).empty());
    combiner.combiner.words[kAlpha] = uint32_t(CompareFunc::Never);
    CHECK(has_field(fragment_layout(combiner), FieldId::AlphaThreshold, 0));
}

TEST_CASE("uniform plan: the combiner key's own alpha compare decides, not the certified one") {
    // The stage family writes the certified compare into stage.values[12]; the combiner family keeps the draw's compare
    // in words[kAlpha] (program_keys.h). The layout follows the word the source reads.
    auto key = combiner_key(1);
    set_stage_inputs(key, 0, four_inputs(kR0, kR0, 0, 0), 0);
    key.certified_alpha = CompareFunc::Greater;   // ignored: words[kAlpha] is Always
    CHECK(fragment_layout(key).empty());
}

TEST_CASE("uniform plan: the field names are the ones the sources declare") {
    CHECK(field_name({FieldId::StageC0, 3, 0, 16}) == "stage_c0_3");
    CHECK(field_name({FieldId::StageC1, 0, 0, 16}) == "stage_c1_0");
    CHECK(field_name({FieldId::FinalC0, 0, 0, 16}) == "final_c0");
    CHECK(field_name({FieldId::FinalC1, 0, 0, 16}) == "final_c1");
    CHECK(field_name({FieldId::FogColor, 0, 0, 16}) == "fog_color");
    CHECK(field_name({FieldId::Bump, 2, 0, 16}) == "bump_2");
    CHECK(field_name({FieldId::AlphaThreshold, 0, 0, 4}) == "alpha_threshold");
    CHECK(field_name({FieldId::LodBias, 1, 0, 4}) == "lod_bias_1");
}

TEST_CASE("uniform plan: the default buffer is re-reserved after scene_began and after a program change, and otherwise only when values change") {
    UniformPlanner planner;
    const float scalars[] = {640, 480, 1, 0};
    const DefaultValues values = DefaultValues::from_floats(scalars, 4);

    // The first draw reserves.
    CHECK(planner.default_needs_reserve(10, values, false));
    // The same program and values: the reservation is still live.
    CHECK_FALSE(planner.default_needs_reserve(10, values, false));
    CHECK_FALSE(planner.default_needs_reserve(10, values, false));
    // A scene began: sceGxmBeginScene dropped it.
    CHECK(planner.default_needs_reserve(10, values, true));
    CHECK_FALSE(planner.default_needs_reserve(10, values, false));
    // A program change drops it, even with equal values.
    CHECK(planner.default_needs_reserve(11, values, false));
    CHECK_FALSE(planner.default_needs_reserve(11, values, false));
    // New values on the same program.
    const float other[] = {640, 480, 2, 0};
    const DefaultValues changed = DefaultValues::from_floats(other, 4);
    CHECK(planner.default_needs_reserve(11, changed, false));
    CHECK_FALSE(planner.default_needs_reserve(11, changed, false));
    // And back: the earlier values are not remembered.
    CHECK(planner.default_needs_reserve(11, values, false));
}

TEST_CASE("uniform plan: a program with no defaults in between still drops the reservation of the one before it") {
    UniformPlanner planner;
    const float scalars[] = {1, 2, 3, 4};
    const DefaultValues values = DefaultValues::from_floats(scalars, 4);
    CHECK(planner.default_needs_reserve(1, values, false));
    // Program 2 has no default uniforms: nothing to reserve, but libgxm dropped program 1's reservation.
    CHECK_FALSE(planner.default_needs_reserve(2, DefaultValues{}, false));
    CHECK(planner.default_needs_reserve(1, values, false));
}

TEST_CASE("uniform plan: the two stages keep separate default state, and values compare as bit patterns") {
    UniformPlanner planner;
    const float scalars[] = {1, 2, 3, 4};
    const DefaultValues values = DefaultValues::from_floats(scalars, 4);
    CHECK(planner.default_needs_reserve(5, values, false, DefaultStage::Vertex));
    CHECK(planner.default_needs_reserve(5, values, false, DefaultStage::Fragment));
    CHECK_FALSE(planner.default_needs_reserve(5, values, false, DefaultStage::Vertex));
    CHECK_FALSE(planner.default_needs_reserve(5, values, false, DefaultStage::Fragment));
    // A scene begin drops both.
    CHECK(planner.default_needs_reserve(5, values, true, DefaultStage::Vertex));
    CHECK(planner.default_needs_reserve(5, values, true, DefaultStage::Fragment));

    const float zero[] = {0.0f}, negative_zero[] = {-0.0f};
    CHECK(DefaultValues::from_floats(zero, 1) != DefaultValues::from_floats(negative_zero, 1));
    const float nan[] = {std::numeric_limits<float>::quiet_NaN()};
    CHECK(DefaultValues::from_floats(nan, 1) == DefaultValues::from_floats(nan, 1));
    CHECK(DefaultValues::from_floats(scalars, 3) != DefaultValues::from_floats(scalars, 4));
}

TEST_CASE("uniform plan: statistics count blocks written and reused, and their bytes, per kind") {
    UniformPlanner planner;
    const auto shader = snapshot(static_words(), false);
    const auto data = draw_data(shader, 1);
    const size_t nv2a_bytes = planner.nv2a_constants(*data, false).bytes;   // written
    planner.nv2a_constants(*data, false);                                   // reused
    planner.nv2a_constants(*data, false);                                   // reused

    const VertexUniforms uniforms{};
    planner.fixed_block(uniforms);                                    // written

    DrawCall draw;
    const auto key = stage_key(CompareFunc::Less);
    planner.fragment_block(key, draw);                                // written
    planner.fragment_block(key, draw);                                // reused

    const Stats& stats = planner.stats();
    CHECK(stats.nv2a.written == 1);
    CHECK(stats.nv2a.reused == 2);
    CHECK(stats.nv2a.written_bytes == nv2a_bytes);
    CHECK(stats.nv2a.reused_bytes == 2 * nv2a_bytes);
    CHECK(stats.fixed.written == 1);
    CHECK(stats.fixed.reused == 0);
    CHECK(stats.fixed.written_bytes == 384);
    CHECK(stats.fragment.written == 1);
    CHECK(stats.fragment.reused == 1);
    CHECK(stats.fragment.written_bytes == 64);
    CHECK(stats.fragment.reused_bytes == 64);
    CHECK(stats.blocks() == 6);
    CHECK(stats.reused() == 3);

    planner.default_needs_reserve(1, DefaultValues::from_floats(nullptr, 0), false);
    const float one[] = {1};
    planner.default_needs_reserve(2, DefaultValues::from_floats(one, 1), false);
    planner.default_needs_reserve(2, DefaultValues::from_floats(one, 1), false);
    CHECK(planner.stats().default_reserved == 1);
    CHECK(planner.stats().default_skipped == 1);
}
