#include <doctest/doctest.h>
#include "gxm/combiner_bank.h"
#include "gxm/combiner_keys.h"
#include "gxm/vertex_keys.h"

namespace {
rhi::DrawCall material() {
    rhi::DrawCall draw;
    draw.program.combiners = true;
    draw.combiner.stage_count = 1;
    draw.combiner.rgb_inputs[0] = 0x04200000;
    draw.combiner.rgb_outputs[0] = 12u << 4;
    draw.combiner.alpha_inputs[0] = 0x14300000;
    draw.combiner.alpha_outputs[0] = 12u << 4;
    return draw;
}
} // namespace
TEST_CASE("GXM combiner bank identity retains all structural words and excludes current colors") {
    auto draw = material();
    alignas(16) const uint8_t gxp[16]{};
    const rhi::GxmCombinerBankEntry entry{rhi::gxm::combiner_key(draw), gxp, sizeof gxp};
    const rhi::GxmCombinerBank bank{&entry, 1};
    REQUIRE(rhi::gxm::match_combiner_bank(bank, draw) == &entry);
    draw.combiner.c0[0][0] = .75f;
    draw.pixel_uniforms.alpha_ref = .4f;
    CHECK(rhi::gxm::match_combiner_bank(bank, draw) == &entry);
    for (unsigned word = 0; word < entry.key.size(); ++word) {
        auto changed = entry;
        changed.key[word] ^= 1;
        CHECK_FALSE(rhi::gxm::match_combiner_bank({&changed, 1}, draw));
    }
    draw.program.combiners = false;
    CHECK_FALSE(rhi::gxm::match_combiner_bank(bank, draw));
}
TEST_CASE("GXM combiner lowering emits a direct native entry for arithmetic and alpha state") {
    auto draw = material();
    std::string source, reason;
    REQUIRE_MESSAGE(rhi::gxm::build_combiner_cg(rhi::gxm::combiner_key(draw), source, reason), reason);
    CHECK(source.find("float4 main(") != std::string::npos);
    CHECK(source.find("return color;") != std::string::npos);
    CHECK(source.find("rgb_inputs[") == std::string::npos);
    CHECK(source.find("discard") == std::string::npos);
    const auto original = source;
    draw.combiner.c1[3][2] = .2f;
    REQUIRE(rhi::gxm::build_combiner_cg(rhi::gxm::combiner_key(draw), source, reason));
    CHECK(source == original);
    draw.program.alpha_test = rhi::CompareFunc::Less;
    REQUIRE(rhi::gxm::build_combiner_cg(rhi::gxm::combiner_key(draw), source, reason));
    CHECK(source.find("discard") != std::string::npos);
    draw.combiner.stage_count = 9;
    CHECK_FALSE(rhi::gxm::build_combiner_cg(rhi::gxm::combiner_key(draw), source, reason));
    CHECK(source.empty());
    CHECK_FALSE(reason.empty());
}

TEST_CASE("GXM material caches retain source identity and copied bounded blend state") {
    rhi::GxmCombinerBankEntry sources[33];
    rhi::gxm::CombinerKeys live;
    for (unsigned i = 0; i < 32; ++i)
        REQUIRE(live.add({&sources[i], {}}) == i);
    CHECK(live.add({&sources[0], {}}) == 0);
    CHECK_FALSE(live.add({&sources[32], {}}));
    auto key = live[0];
    key.blend.mask = 7;
    CHECK_FALSE(live.add(key));
    auto empty = rhi::gxm::CombinerKeys{};
    REQUIRE(empty.add(key) == 0);
    CHECK(live.size() == 32);
    rhi::gxm::VertexKey first;
    first.combiner = &sources[0];
    auto other = first;
    other.combiner = &sources[1];
    CHECK_FALSE(first == other);
}
TEST_CASE("GXM LSB mux uses the native nonnegative remainder intrinsic") {
    auto draw = material();
    draw.combiner.rgb_outputs[0] = (12u << 8) | (4u << 12);
    std::string source, reason;
    REQUIRE(rhi::gxm::build_combiner_cg(rhi::gxm::combiner_key(draw), source, reason));
    CHECK(source.find("fmod(floor(clamp(value_r0.a") != std::string::npos);
    CHECK(source.find(" = mod(") == std::string::npos);
    draw.combiner.texture_modes[0] = 1;
    draw.program.combiner_textures = 1;
    REQUIRE(rhi::gxm::build_combiner_cg(rhi::gxm::combiner_key(draw), source, reason));
    CHECK(source.find("texel_step =") != std::string::npos);
    CHECK(source.find(", step =") == std::string::npos);
    draw.program.alpha_test = rhi::CompareFunc::Never;
    REQUIRE(rhi::gxm::build_combiner_cg(rhi::gxm::combiner_key(draw), source, reason));
    CHECK(source.find("if (alpha_test.x == 0.0) discard;") != std::string::npos);
}
