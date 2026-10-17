#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "gles2/combiner_source.h"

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
    // The bank's options for a combiner (tools/gxmbank options_for).
    const auto result = test_support::compile_cg(source, "sce_fp_psp2", {"-O3", "-nofastmath"});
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

// ---- The NativeCg's clamps: the ones it leaves out were identities (cycle tuning) ----

namespace {
// An evaluator of the combiner arithmetic both dialects emit (combiner_source.cpp), so the NativeCg text, which leaves
// out the clamps its value ranges make identities, can be run against the GLSL text, which keeps every clamp. It knows
// the grammar the emitter writes after `main`: statements `[type] name[.swizzle] = expr;`, the operators ?: >= != + -
// * / and unary minus, swizzles, the constructors vec3/vec4 (float3/float4), max, min, clamp, dot, mix/lerp (one
// function), floor and mod/fmod, and number literals. Texture reads are skipped; the test sets the texels.
struct Value {
    std::array<float, 4> lane{};
    int size = 1;
    float at(int i) const { return size == 1 ? lane[0] : lane[size_t(i)]; }
};

class CombinerEvaluator {
public:
    std::map<std::string, Value> names;

    void run(const std::string& source) {
        const size_t main_at = source.find("main(");
        REQUIRE(main_at != std::string::npos);
        std::istringstream lines(source.substr(main_at));
        std::string line;
        std::getline(lines, line);   // the signature
        while (std::getline(lines, line)) {
            const auto equals = line.find(" = ");
            if (equals == std::string::npos) continue;
            // Texture reads and their coordinates, and the alpha test (the test compares the colour itself).
            if (line.find("texture2D(") != std::string::npos || line.find("tex2D") != std::string::npos ||
                line.find("sample_uv") != std::string::npos || line.find("alpha_test") != std::string::npos ||
                line.find("alpha_value") != std::string::npos || line.find("discard") != std::string::npos)
                continue;
            std::string target = line.substr(0, equals);
            target = target.substr(target.find_last_of(' ') + 1);
            text_ = normalized(line.substr(equals + 3));
            at_ = 0;
            const Value value = ternary();
            REQUIRE_MESSAGE(text_.compare(at_, 1, ";") == 0, "unparsed: " << line);
            const auto dot = target.find('.');
            if (dot == std::string::npos) { names[target] = value; continue; }
            Value& whole = names[target.substr(0, dot)];
            const std::string swizzle = target.substr(dot + 1);
            for (size_t i = 0; i < swizzle.size(); ++i) whole.lane[size_t(component(swizzle[i]))] = value.at(int(i));
        }
    }

private:
    std::string text_;
    size_t at_ = 0;

    // The NativeCg's words in the GLSL's: the evaluator reads one vocabulary.
    static std::string normalized(const std::string& text) {
        std::string out;
        for (size_t at = 0; at < text.size();) {
            if (!std::isalpha(static_cast<unsigned char>(text[at])) && text[at] != '_') { out += text[at++]; continue; }
            const size_t start = at;
            while (at < text.size() && (std::isalnum(static_cast<unsigned char>(text[at])) || text[at] == '_')) ++at;
            std::string word = text.substr(start, at - start);
            if (word == "float3") word = "vec3"; else if (word == "float4") word = "vec4";
            else if (word == "lerp") word = "mix"; else if (word == "fmod") word = "mod";
            out += word;
        }
        return out;
    }
    static int component(char letter) {
        switch (letter) {
            case 'x': case 'r': return 0;
            case 'y': case 'g': return 1;
            case 'z': case 'b': return 2;
            default: return 3;
        }
    }
    void spaces() { while (at_ < text_.size() && text_[at_] == ' ') ++at_; }
    bool take(const char* token) {
        spaces();
        const size_t length = std::strlen(token);
        if (text_.compare(at_, length, token) != 0) return false;
        at_ += length;
        return true;
    }
    static Value lanes(const Value& a, const Value& b, float (*op)(float, float)) {
        Value out;
        out.size = std::max(a.size, b.size);
        for (int i = 0; i < out.size; ++i) out.lane[size_t(i)] = op(a.at(i), b.at(i));
        return out;
    }
    Value ternary() {
        const Value condition = comparison();
        if (!take("?")) return condition;
        const Value yes = ternary();
        REQUIRE(take(":"));
        const Value no = ternary();
        return condition.lane[0] != 0.0f ? yes : no;
    }
    Value comparison() {
        const Value left = additive();
        if (take(">=")) return Value{{left.lane[0] >= additive().lane[0] ? 1.0f : 0.0f}, 1};
        if (take("!=")) return Value{{left.lane[0] != additive().lane[0] ? 1.0f : 0.0f}, 1};
        return left;
    }
    Value additive() {
        Value value = multiplicative();
        for (;;) {
            if (take("+")) value = lanes(value, multiplicative(), [](float a, float b) { return a + b; });
            else if (take("- ")) value = lanes(value, multiplicative(), [](float a, float b) { return a - b; });
            else return value;
        }
    }
    Value multiplicative() {
        Value value = unary();
        for (;;) {
            if (take("*")) value = lanes(value, unary(), [](float a, float b) { return a * b; });
            else if (take("/")) value = lanes(value, unary(), [](float a, float b) { return a / b; });
            else return value;
        }
    }
    Value unary() {
        if (take("-")) {
            Value value = unary();
            for (auto& lane : value.lane) lane = -lane;
            return value;
        }
        return postfix();
    }
    Value postfix() {
        Value value = primary();
        while (true) {
            spaces();
            if (at_ >= text_.size() || text_[at_] != '.' ||
                !(at_ + 1 < text_.size() && std::isalpha(static_cast<unsigned char>(text_[at_ + 1]))))
                return value;
            ++at_;
            size_t end = at_;
            while (end < text_.size() && std::isalpha(static_cast<unsigned char>(text_[end]))) ++end;
            const std::string swizzle = text_.substr(at_, end - at_);
            at_ = end;
            Value picked;
            picked.size = int(swizzle.size());
            for (size_t i = 0; i < swizzle.size(); ++i) picked.lane[i] = value.at(component(swizzle[i]));
            value = picked;
        }
    }
    std::vector<Value> arguments() {
        std::vector<Value> values{ternary()};
        while (take(",")) values.push_back(ternary());
        REQUIRE(take(")"));
        return values;
    }
    Value primary() {
        spaces();
        if (take("(")) {
            Value value = ternary();
            REQUIRE(take(")"));
            return value;
        }
        if (at_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[at_]))) {
            size_t end = at_;
            while (end < text_.size() && (std::isdigit(static_cast<unsigned char>(text_[end])) || text_[end] == '.')) ++end;
            const float number = std::stof(text_.substr(at_, end - at_));
            at_ = end;
            return Value{{number}, 1};
        }
        size_t end = at_;
        while (end < text_.size() && (std::isalnum(static_cast<unsigned char>(text_[end])) || text_[end] == '_')) ++end;
        const std::string name = text_.substr(at_, end - at_);
        at_ = end;
        if (take("(")) {
            const std::vector<Value> args = arguments();
            if (name == "vec3" || name == "vec4") {
                const int size = name == "vec3" ? 3 : 4;
                Value out;
                out.size = size;
                if (args.size() == 1 && args[0].size == 1) { out.lane.fill(args[0].lane[0]); return out; }
                int next = 0;
                for (const Value& arg : args)
                    for (int i = 0; i < arg.size; ++i) out.lane[size_t(next++)] = arg.lane[size_t(i)];
                REQUIRE(next == size);
                return out;
            }
            // GLSL's definitions (the Cg's are the same for numbers): max(x, y) = x < y ? y : x, min(x, y) = y < x ? y : x.
            const auto max_of = [](float x, float y) { return x < y ? y : x; };
            const auto min_of = [](float x, float y) { return y < x ? y : x; };
            if (name == "max") return lanes(args[0], args[1], [](float x, float y) { return x < y ? y : x; });
            if (name == "min") return lanes(args[0], args[1], [](float x, float y) { return y < x ? y : x; });
            if (name == "clamp") {
                Value out = args[0];
                for (int i = 0; i < out.size; ++i)
                    out.lane[size_t(i)] = min_of(max_of(args[0].at(i), args[1].at(i)), args[2].at(i));
                return out;
            }
            if (name == "dot") {
                float sum = args[0].at(0) * args[1].at(0);
                for (int i = 1; i < std::max(args[0].size, args[1].size); ++i) sum = sum + args[0].at(i) * args[1].at(i);
                return Value{{sum}, 1};
            }
            if (name == "mix") {
                Value out;
                out.size = std::max(args[0].size, args[1].size);
                for (int i = 0; i < out.size; ++i)
                    out.lane[size_t(i)] = args[0].at(i) + args[2].at(i) * (args[1].at(i) - args[0].at(i));
                return out;
            }
            if (name == "floor") { Value out = args[0]; for (auto& lane : out.lane) lane = std::floor(lane); return out; }
            if (name == "mod") return lanes(args[0], args[1], [](float x, float y) { return x - y * std::floor(x / y); });
            FAIL("unknown function " << name);
            return Value{};
        }
        const auto found = names.find(name);
        REQUIRE_MESSAGE(found != names.end(), "unknown name '" << name << "' in " << text_);
        return found->second;
    }
};

bool same_colour(float a, float b) {
    if (a == 0.0f && b == 0.0f) return true;   // a dropped max(x, 0) may leave -0 for +0: the same byte everywhere
    uint32_t x, y;
    std::memcpy(&x, &a, 4);
    std::memcpy(&y, &b, 4);
    return x == y;
}

// Runs the GLSL and the NativeCg of `key` on `samples` random inputs in [0, 1] and compares the colours.
void check_against_glsl(const FragmentProgramKey& key, std::mt19937& engine, int samples, size_t& compared) {
    std::string glsl, reason;
    REQUIRE_MESSAGE(rhi::gles2::build_combiner_source(key.combiner, glsl, reason, rhi::gles2::CombinerDialect::GlslEs),
                    reason);
    const std::string cg = cg_of(key);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f), coordinate(-2.0f, 2.0f);
    const float edges[] = {0.0f, 1.0f, std::nextafter(1.0f, 0.0f), 0.5f, 1.0f / 255.0f};
    const auto random_vector = [&](bool texture_coordinate) {
        Value value;
        value.size = 4;
        for (auto& lane : value.lane)
            lane = texture_coordinate ? coordinate(engine) : engine() % 4 == 0 ? edges[engine() % 5] : unit(engine);
        return value;
    };
    for (int sample = 0; sample < samples; ++sample) {
        CombinerEvaluator gl, native;
        const auto set = [&](const std::string& name, const Value& value) { gl.names[name] = native.names[name] = value; };
        set("frag_diffuse", random_vector(false));
        set("frag_specular", random_vector(false));
        for (int i = 0; i < 4; ++i) {
            set("frag_uv" + std::to_string(i), random_vector(true));
            set("value_tex" + std::to_string(i), random_vector(false));   // a sampled texel; other modes assign it
        }
        for (int i = 0; i < 8; ++i) {
            set("stage_c0_" + std::to_string(i), random_vector(false));
            set("stage_c1_" + std::to_string(i), random_vector(false));
        }
        for (const char* name : {"final_c0", "final_c1", "fog_color"}) set(name, random_vector(false));
        gl.run(glsl);
        native.run(cg);
        const Value expected = gl.names.at("color"), actual = native.names.at("color");
        for (int lane = 0; lane < 4; ++lane) {
            if (!same_colour(expected.lane[size_t(lane)], actual.lane[size_t(lane)])) {
                FAIL_CHECK("lane " << lane << ": GLSL " << expected.lane[size_t(lane)] << ", NativeCg "
                                   << actual.lane[size_t(lane)] << "\n" << cg);
                return;
            }
        }
        ++compared;
    }
}

// PS_REGISTER and PS_INPUTMAPPING numbers (combiner_source.cpp read_register, mapped_input).
constexpr uint32_t kC0 = 1, kV0 = 4, kTex0 = 8, kTex2 = 10, kR0 = 12, kR1 = 13, kAlphaBit = 16;
constexpr uint32_t kUnsignedInvert = 1u << 5, kSignedIdentity = 6u << 5, kExpandNormal = 2u << 5;
uint32_t four(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return (a << 24) | (b << 16) | (c << 8) | d; }

// The lerp of r0 toward tex2 by r1.a: stage 0 r1 = c0 * tex0 and r0 = v0 * tex0, stage 1 r0 = tex2 * r1.a + r0 * (1 - r1.a).
rhi::DrawCall lerp_draw(uint32_t inverted_source = kR1 | kAlphaBit) {
    rhi::DrawCall draw;
    draw.program.combiners = true;
    draw.program.combiner_textures = 5;   // tex0 and tex2
    draw.program.alpha_test = rhi::CompareFunc::Greater;
    draw.combiner.stage_count = 2;
    draw.combiner.texture_modes[0] = 1;
    draw.combiner.texture_modes[2] = 1;
    draw.combiner.rgb_inputs[0] = four(kC0, kTex0, kV0, kTex0);   // AB: c0 * tex0 to r1, CD: v0 * tex0 to r0
    draw.combiner.rgb_outputs[0] = (kR1 << 4) | kR0;
    draw.combiner.alpha_inputs[0] = four(kC0 | kAlphaBit, kTex0 | kAlphaBit, 0, 0);
    draw.combiner.alpha_outputs[0] = kR1 << 4;
    draw.combiner.rgb_inputs[1] = four(kR1 | kAlphaBit, kTex2, kR0, inverted_source | kUnsignedInvert);
    draw.combiner.rgb_outputs[1] = kR0 << 8;
    draw.combiner.alpha_inputs[1] = four(kV0 | kAlphaBit, kTex0 | kAlphaBit, 0, 0);
    draw.combiner.alpha_outputs[1] = kR0 << 8;
    return draw;
}
}  // namespace

TEST_CASE("native Cg fragment: the clamps it leaves out are identities, so it computes what the GLSL computes") {
    // Random keys (most of which keep their clamps: random mappings leave [0, 1]) and the shapes whose clamps go: a
    // product of inputs, the lerp idiom, a final colour in [0, 1].
    std::mt19937 engine(0xC0B1);
    Random random;
    size_t compared = 0;
    for (int round = 0; round < 300; ++round) check_against_glsl(random_key(random), engine, 8, compared);
    check_against_glsl(key_of(textured(1)), engine, 2000, compared);
    check_against_glsl(key_of(lerp_draw()), engine, 20000, compared);
    // Not the idiom (1 - v0.a against r1.a): the sum may reach 2 and keeps its clamp.
    check_against_glsl(key_of(lerp_draw(kV0 | kAlphaBit)), engine, 2000, compared);
    CHECK(compared > 25000);
}

TEST_CASE("native Cg fragment: the value ranges decide which clamps stay") {
    // A product of two inputs in [0, 1] written to r0, and the final colour r0: no clamp at all.
    const std::string product = cg_of(key_of(textured(1)));
    CHECK(product.find("clamp") == std::string::npos);
    CHECK(product.find("float4 color = final_value;") != std::string::npos);
    CHECK(product.find("max(") == std::string::npos);
    // The lerp idiom: 1 - r1.a without its clamp, and the sum in [0, 1] without its clamp.
    const std::string lerp = cg_of(key_of(lerp_draw()));
    CHECK(lerp.find("float3 rgb_d = (1.0 - (value_r1).aaa);") != std::string::npos);
    CHECK(lerp.find("float3 rgb_sum_out = rgb_sum;") != std::string::npos);
    // 1 - v0.a against r1.a is no lerp: the sum is in [0, 2], so its upper clamp stays.
    const std::string not_lerp = cg_of(key_of(lerp_draw(kV0 | kAlphaBit)));
    CHECK(not_lerp.find("float3 rgb_sum_out = min(rgb_sum, 1.0);") != std::string::npos);
    // A texture coordinate passed through (mode 4) may be a NaN after its clamp: everything downstream keeps its clamps.
    rhi::DrawCall passed = textured(4);
    const std::string coordinate = cg_of(key_of(passed));
    CHECK(coordinate.find("float3 rgb_sum_out = clamp(rgb_sum, -1.0, 1.0);") != std::string::npos);
    CHECK(coordinate.find("float4 color = clamp(final_value, 0.0, 1.0);") != std::string::npos);
    // An expanded-normal input reaches -1: the product's lower clamp is not needed, but the input's max(x, 0) is gone
    // only because the texel is non-negative.
    rhi::DrawCall expanded = textured(1);
    expanded.combiner.rgb_inputs[0] = four(kTex0 | kExpandNormal, kC0 | kSignedIdentity, 0, 0);
    const std::string normal = cg_of(key_of(expanded));
    CHECK(normal.find("(2.0 * (value_tex0).rgb - 1.0)") != std::string::npos);
    CHECK(normal.find("float4 color = clamp(final_value, 0.0, 1.0);") != std::string::npos);   // r0 may be negative
    // The GLSL keeps every clamp.
    std::string glsl, reason;
    REQUIRE(rhi::gles2::build_combiner_source(key_of(textured(1)).combiner, glsl, reason, rhi::gles2::CombinerDialect::GlslEs));
    CHECK(glsl.find("vec4 color = clamp(final_value, 0.0, 1.0);") != std::string::npos);
    CHECK(glsl.find("clamp(rgb_sum, -1.0, 1.0)") != std::string::npos);
}
