#include <doctest/doctest.h>
#include "gxm/blend_keys.h"

TEST_CASE("GXM fragment keys preserve active blend and channel semantics") {
    using namespace rhi;
    PipelineState state;
    state.blend_enable = true;
    for (unsigned factor = 0; factor <= unsigned(BlendFactor::SrcAlphaSaturate); ++factor) {
        state.src = state.dst = static_cast<BlendFactor>(factor);
        const auto key = gxm::blend_key(state);
        CHECK(key.enabled);
        CHECK(key.src == state.src);
        CHECK(key.dst == state.dst);
        auto alpha = state.src;
        if (alpha == BlendFactor::SrcColor) alpha = BlendFactor::SrcAlpha;
        if (alpha == BlendFactor::OneMinusSrcColor) alpha = BlendFactor::OneMinusSrcAlpha;
        if (alpha == BlendFactor::DstColor) alpha = BlendFactor::DstAlpha;
        if (alpha == BlendFactor::OneMinusDstColor) alpha = BlendFactor::OneMinusDstAlpha;
        if (alpha == BlendFactor::SrcAlphaSaturate) alpha = BlendFactor::One;
        CHECK(key.alpha_src == alpha);
        CHECK(key.alpha_dst == alpha);
    }
    for (uint8_t mask = 0; mask < 16; ++mask) {
        state.color_write_mask = mask;
        CHECK(gxm::blend_key(state).mask == mask);
    }
    for (const auto op : {BlendOp::Add, BlendOp::Subtract, BlendOp::ReverseSubtract}) {
        state.blend_op = op;
        CHECK(gxm::blend_key(state).op == op);
    }
}

TEST_CASE("GXM fragment keys canonicalize only semantically inactive state") {
    using namespace rhi;
    PipelineState state;
    const auto opaque = gxm::blend_key(state);
    state.src = BlendFactor::SrcAlpha; state.dst = BlendFactor::DstAlpha;
    state.blend_op = BlendOp::Subtract;
    state.depth_enable = true; state.stencil.enable = true;
    state.cull = CullMode::Back;
    CHECK(gxm::blend_key(state) == opaque);
    state.blend_enable = true;
    CHECK_FALSE(gxm::blend_key(state) == opaque);
    for (const auto op : {BlendOp::Min, BlendOp::Max}) {
        state.blend_op = op;
        const auto key = gxm::blend_key(state);
        CHECK(key.op == op);
        CHECK(key.src == BlendFactor::One);
        CHECK(key.dst == BlendFactor::One);
        CHECK(key.alpha_src == BlendFactor::One);
        CHECK(key.alpha_dst == BlendFactor::One);
        state.src = BlendFactor::Zero; state.dst = BlendFactor::OneMinusSrcColor;
        CHECK(gxm::blend_key(state) == key);
    }
    state.color_write_mask = 0;
    const auto masked = gxm::blend_key(state);
    state.blend_enable = false;
    CHECK(gxm::blend_key(state) == masked);
    CHECK_FALSE(masked == opaque);
}

TEST_CASE("GXM fragment keys bound live programs without evicting GPU references") {
    using namespace rhi;
    gxm::BlendKeys keys;
    PipelineState state;
    for (unsigned i = 0; i < gxm::kMaxBlendPrograms; ++i) {
        state.color_write_mask = static_cast<uint8_t>(i % 16);
        state.blend_enable = i >= 16;
        state.src = BlendFactor::SrcAlpha; state.dst = BlendFactor::One;
        const auto slot = keys.add(gxm::blend_key(state));
        if (i == 16) { // Fully masked blending uses the earlier masked program.
            REQUIRE(slot); CHECK(*slot == 0);
        } else { REQUIRE(slot); }
    }
    state.color_write_mask = 15; state.blend_op = BlendOp::Subtract;
    REQUIRE(keys.add(gxm::blend_key(state)));
    CHECK(keys.size() == gxm::kMaxBlendPrograms);
    state.blend_op = BlendOp::ReverseSubtract;
    auto proposed = keys;
    CHECK_FALSE(proposed.add(gxm::blend_key(state)));
    CHECK(keys.size() == gxm::kMaxBlendPrograms);
    state.blend_enable = false;
    const auto existing = keys.add(gxm::blend_key(state));
    REQUIRE(existing);
    CHECK(*existing == 15);
}
