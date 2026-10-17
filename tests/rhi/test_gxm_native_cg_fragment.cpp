#include <doctest/doctest.h>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "../support/psp2cgc.h"
#include "gxm/m17/native_cg_fragment.h"
#include "gxm/m17/uniform_plan.h"

// The Cg of a combiner key (spec M17-D9; plan Task 16): the emitter and fragment_layout must describe one block, every
// supported key must compile with psp2cgc, and the read bits must reach the sampling code.

namespace {
using namespace rhi::gxm::m17;

// A small deterministic generator (xorshift32), so the sweeps are the same on every run and host.
struct Random {
    uint32_t state = 0x9E3779B9u;
    uint32_t next() {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }
    uint32_t below(uint32_t limit) { return next() % limit; }
    bool coin() { return (next() & 1) != 0; }
};

constexpr uint32_t kSupportedModes[] = {0, 1, 2, 4, 6};   // PS_TEXTUREMODES the combiner source implements

FragmentProgramKey key_of(const rhi::DrawCall& draw) {
    FragmentProgramKey key;
    key.family = Family::Combiner;
    key.combiner = rhi::gles2::make_combiner_key(draw);
    key.certified_alpha = draw.program.alpha_test;
    return key;
}

// The deriver's rule (program_keys.cpp fragment_key): read bits exist only for the stages the program samples, and
// unit_q only for those that divide.
void set_reads(FragmentProgramKey& key, Random& random) {
    rhi::gles2::CombinerKey probe = key.combiner;
    rhi::gles2::set_direct_reads(probe, 0x0F, 0x0F);
    for (int stage = 0; stage < 4; ++stage) {
        if ((probe.lod_free & (1u << stage)) == 0) continue;
        StageReadBits& bits = key.reads[stage];
        const uint32_t form = random.below(3);
        bits.bias = form == 0 ? BiasForm::Dropped : form == 1 ? BiasForm::ControlWord : BiasForm::ShaderBias;
        bits.unit_q = (probe.unit_q & (1u << stage)) != 0 && random.coin();
        bits.fold_u = random.coin();
        bits.fold_v = random.coin();
    }
}

FragmentProgramKey random_key(Random& random) {
    rhi::DrawCall draw;
    draw.program.combiners = true;
    draw.combiner.stage_count = random.below(9);
    for (int stage = 0; stage < 8; ++stage) {
        draw.combiner.rgb_inputs[stage] = random.next();
        draw.combiner.rgb_outputs[stage] = random.next() & 0xFFFFF;
        draw.combiner.alpha_inputs[stage] = random.next();
        draw.combiner.alpha_outputs[stage] = random.next() & 0xFFFFF;
    }
    draw.combiner.final_abcd = random.below(4) == 0 ? 0 : random.next();
    draw.combiner.final_efg = random.below(4) == 0 ? 0 : random.next();
    draw.combiner.flags = (random.next() & 15) | ((random.next() & 15) << 16) | ((random.next() & 15) << 20);
    for (int stage = 0; stage < 4; ++stage) draw.combiner.texture_modes[stage] = kSupportedModes[random.below(5)];
    draw.program.combiner_textures = static_cast<uint8_t>(random.below(16));
    draw.program.alpha_test = static_cast<rhi::CompareFunc>(random.below(8));
    FragmentProgramKey key = key_of(draw);
    set_reads(key, random);
    return key;
}

// One stage of the shapes the game uses: texture (mode) times the stage constant, written to R0.
rhi::DrawCall textured(uint32_t mode, uint32_t texture_mask = 1, uint32_t stages = 1) {
    rhi::DrawCall draw;
    draw.program.combiners = true;
    draw.program.combiner_textures = static_cast<uint8_t>(texture_mask);
    draw.combiner.stage_count = stages;
    draw.combiner.texture_modes[0] = mode;
    draw.combiner.rgb_inputs[0] = 0x08010000;     // tex0 * c0
    draw.combiner.rgb_outputs[0] = 0x00000C00;    // sum to R0
    draw.combiner.alpha_inputs[0] = 0x18100000;   // tex0.a * c0.a-ish; any registers do
    draw.combiner.alpha_outputs[0] = 0x00000C00;
    return draw;
}

std::string cg_of(const FragmentProgramKey& key) {
    std::string reason;
    const std::string source = build_native_cg_fragment(key, &reason);
    INFO(reason);
    REQUIRE_FALSE(source.empty());
    return source;
}

// The uniforms a program declares in its register_buffer block, in order, with the byte offset each lands on (padding
// floats count; they are not returned). This reads the source the way psp2cgc allocates it.
std::vector<std::pair<std::string, size_t>> declared_block(const std::string& source) {
    std::vector<std::pair<std::string, size_t>> fields;
    size_t cursor = 0;
    for (size_t at = 0; (at = source.find("uniform float", at)) != std::string::npos; ++at) {
        const size_t line_end = source.find('\n', at);
        const std::string line = source.substr(at, line_end - at);
        if (line.find(": BUFFER[0];") == std::string::npos) continue;
        // A float4 takes 16 bytes and a float2 8, each on a 64-bit boundary; a float takes 4.
        const size_t size = line.rfind("uniform float4 ", 0) == 0 ? 16 : line.rfind("uniform float2 ", 0) == 0 ? 8 : 4;
        if (size != 4) cursor = (cursor + 7) / 8 * 8;
        const size_t name_at = line.find(' ', 8) + 1;
        const std::string name = line.substr(name_at, line.find(' ', name_at) - name_at);
        if (name.rfind("lod_pad_", 0) != 0) fields.emplace_back(name, cursor);
        cursor += size;
    }
    return fields;
}

void check_compiles(const FragmentProgramKey& key, const char* what, bool& skipped) {
    const std::string source = cg_of(key);
    const auto result = test_support::compile_cg(source, "sce_fp_psp2", {"-O3"});
    if (!result.ran) { skipped = true; return; }
    CHECK_MESSAGE(result.ok, what << ": psp2cgc failed\n" << result.output << "\n---- source ----\n" << source);
}
}  // namespace

TEST_CASE("native Cg fragment: the declarations are fragment_layout's fields, in order, at their offsets") {
    Random random;
    for (int round = 0; round < 400; ++round) {
        const FragmentProgramKey key = random_key(random);
        const std::string source = cg_of(key);
        const auto layout = fragment_layout(key);
        const auto declared = declared_block(source);
        REQUIRE(declared.size() == layout.size());
        for (size_t i = 0; i < layout.size(); ++i) {
            CHECK(declared[i].first == field_name(layout[i]));
            CHECK(declared[i].second == layout[i].offset);
        }
        CHECK((source.find("#pragma register_buffer BUFFER[0]") != std::string::npos) == !layout.empty());
    }
}

TEST_CASE("native Cg fragment: the emitter reads every field the layout holds and no other uniform (sweep of random keys)") {
    // build_native_cg_combiner fails when the program reads a uniform the block lacks or the block holds one the program
    // never reads, so a key the sweep builds is a key on which emitter and layout agree.
    Random random;
    int built = 0;
    for (int round = 0; round < 4000; ++round) {
        const FragmentProgramKey key = random_key(random);
        std::string reason;
        const std::string source = build_native_cg_fragment(key, &reason);
        CHECK_MESSAGE(!source.empty(), reason);
        built += !source.empty();
    }
    CHECK(built == 4000);
}

TEST_CASE("native Cg fragment: the read bits reach the sampling code") {
    Random none;
    // Dropped and ControlWord: tex2D. unit_q: the varying as it arrives.
    for (const BiasForm form : {BiasForm::Dropped, BiasForm::ControlWord}) {
        FragmentProgramKey key = key_of(textured(1));
        key.reads[0].bias = form;
        key.reads[0].unit_q = true;
        CHECK(cg_of(key).find("tex2D(stage_texture0, frag_uv0.xy)") != std::string::npos);
    }
    FragmentProgramKey divided = key_of(textured(1));
    CHECK(cg_of(divided).find("frag_uv0.xy / (frag_uv0.w == 0.0 ? 1.0 : frag_uv0.w)") != std::string::npos);
    // ShaderBias: tex2Dbias, the bias is the layout's LodBias field of that stage.
    FragmentProgramKey biased = key_of(textured(1));
    biased.reads[0].bias = BiasForm::ShaderBias;
    biased.reads[0].unit_q = true;
    const std::string source = cg_of(biased);
    CHECK(source.find("tex2Dbias(stage_texture0, float4(frag_uv0.xy, 0.0, lod_bias_0))") != std::string::npos);
    bool found = false;
    for (const FieldRef& field : fragment_layout(biased)) found = found || field_name(field) == "lod_bias_0";
    CHECK(found);
    // A fold bit folds that coordinate.
    FragmentProgramKey folded = key_of(textured(1));
    folded.reads[0].fold_v = true;
    CHECK(cg_of(folded).find("sample_uv0.y = mirror_fold(sample_uv0.y);") != std::string::npos);
}

TEST_CASE("native Cg fragment: keys it cannot write say why") {
    std::string reason;
    FragmentProgramKey stage = key_of(textured(1));
    stage.family = Family::Stage;
    CHECK(build_native_cg_fragment(stage, &reason).empty());
    CHECK(reason.find("stage") != std::string::npos);

    FragmentProgramKey glsl_bits = key_of(textured(1));
    glsl_bits.combiner.lod_free = 1;
    CHECK(build_native_cg_fragment(glsl_bits, &reason).empty());
    CHECK(reason.find("direct-read") != std::string::npos);

    FragmentProgramKey certified = key_of(textured(1));
    certified.combiner.words[41] = uint32_t(rhi::CompareFunc::Greater);
    CHECK(build_native_cg_fragment(certified, &reason).empty());
    CHECK(reason.find("alpha") != std::string::npos);

    FragmentProgramKey nine_stages = key_of(textured(1));
    nine_stages.combiner.words[34] = 9;
    CHECK(build_native_cg_fragment(nine_stages, &reason).empty());
    CHECK(reason.find("eight") != std::string::npos);

    FragmentProgramKey odd_mode = key_of(textured(1));
    odd_mode.combiner.words[36] = 3;
    CHECK(build_native_cg_fragment(odd_mode, nullptr).empty());
}

TEST_CASE("native Cg fragment: equal keys give equal programs and a read bit changes the program") {
    const FragmentProgramKey base = key_of(textured(1));
    CHECK(cg_of(base) == cg_of(base));
    FragmentProgramKey other = base;
    other.reads[0].unit_q = true;
    CHECK(cg_of(other) != cg_of(base));
}

// ---- psp2cgc compile checks (skipped without JSRF_PSP2CGC) ----

TEST_CASE("native Cg fragment: representative combiner keys compile with psp2cgc -O3") {
    bool skipped = false;
    // 1. Every texture mode the combiner supports, at every stage position, each read form.
    for (const uint32_t mode : kSupportedModes) {
        for (int stage = 0; stage < 4; ++stage) {
            rhi::DrawCall draw = textured(0, 1u << stage);
            draw.combiner.texture_modes[stage] = mode;
            draw.combiner.rgb_inputs[0] = 0x08010000u + (uint32_t(stage) << 24);   // register 8 + stage
            FragmentProgramKey key = key_of(draw);
            check_compiles(key, "plain read", skipped);
            key.reads[stage].unit_q = true;
            check_compiles(key, "unit_q read", skipped);
            key.reads[stage].bias = BiasForm::ShaderBias;
            check_compiles(key, "shader-bias read", skipped);
            key.reads[stage].fold_u = true;
            key.reads[stage].fold_v = true;
            check_compiles(key, "folded shader-bias read", skipped);
        }
    }
    // 2. A bump chain: stage 0 plain, stages 1 to 3 BUMPENVMAP, each offset by an earlier stage.
    {
        rhi::DrawCall draw = textured(1, 15, 4);
        for (int stage = 1; stage < 4; ++stage) draw.combiner.texture_modes[stage] = 6;
        draw.combiner.flags = (1u << 16) | (2u << 20);
        for (int stage = 1; stage < 4; ++stage) {
            draw.combiner.rgb_inputs[stage] = 0x08010000u + (uint32_t(stage) << 24);
            draw.combiner.rgb_outputs[stage] = 0x00000C00;
        }
        FragmentProgramKey key = key_of(draw);
        check_compiles(key, "bump chain", skipped);
        for (int stage = 0; stage < 4; ++stage) key.reads[stage].bias = BiasForm::ShaderBias;
        key.reads[3].fold_u = true;
        check_compiles(key, "bump chain, shader bias and a fold", skipped);
    }
    // 3. Every alpha compare, with and without the LSB/MSB mux and the specular add.
    for (uint32_t compare = 0; compare < 8; ++compare) {
        rhi::DrawCall draw = textured(1);
        draw.program.alpha_test = static_cast<rhi::CompareFunc>(compare);
        draw.combiner.rgb_outputs[0] = 0x00000C00u | (4u << 12);   // mux flag: the CD select
        for (const uint32_t flags : {0u, uint32_t(rhi::kCombinerMuxMsb), uint32_t(rhi::kCombinerSpecular)}) {
            draw.combiner.flags = flags;
            check_compiles(key_of(draw), "alpha compare", skipped);
        }
    }
    // 4. A final combiner reading c0, c1, fog and the e*f product.
    {
        rhi::DrawCall draw = textured(1);
        draw.combiner.final_abcd = 0x01020308;   // c0, c1, fog, tex0
        draw.combiner.final_efg = 0x0E0F0000u | 0x00001300u | 0xE0u;
        draw.combiner.flags = rhi::kCombinerUniqueC0 | rhi::kCombinerUniqueC1;
        check_compiles(key_of(draw), "final combiner", skipped);
    }
    if (skipped) MESSAGE("JSRF_PSP2CGC is not set: psp2cgc compile checks skipped");
}

TEST_CASE("native Cg fragment: eight full stages and random keys compile with psp2cgc -O3") {
    bool skipped = false;
    {
        rhi::DrawCall draw = textured(1, 15, 8);
        for (int stage = 0; stage < 4; ++stage) draw.combiner.texture_modes[stage] = kSupportedModes[1 + stage];
        for (int stage = 0; stage < 8; ++stage) {
            draw.combiner.rgb_inputs[stage] = 0x0C010204u + uint32_t(stage) * 0x01000000u;
            draw.combiner.rgb_outputs[stage] = 0x00000C00;
            draw.combiner.alpha_inputs[stage] = 0x14100000;
            draw.combiner.alpha_outputs[stage] = 0x00000C00;
        }
        draw.combiner.flags = rhi::kCombinerUniqueC0 | rhi::kCombinerUniqueC1;
        draw.program.alpha_test = rhi::CompareFunc::GreaterEqual;
        check_compiles(key_of(draw), "eight stages", skipped);
    }
    Random random;
    for (int round = 0; round < 40; ++round) check_compiles(random_key(random), "random key", skipped);
    if (skipped) MESSAGE("JSRF_PSP2CGC is not set: psp2cgc compile checks skipped");
}
