// Passes that draw to textures (spec M8-D3): color and depth target textures, the checks every backend runs on them,
// and the null backend's record of each pass's target.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include <string>
#include <vector>

#include "rhi_test_helpers.h"

namespace {

const rhi::TextureDesc kColorTarget{rhi::TextureFormat::RGBA8, 64, 64, 1, rhi::TextureUsage::ColorTarget};
const rhi::TextureDesc kDepthTarget{rhi::TextureFormat::D24S8, 64, 64, 1, rhi::TextureUsage::DepthTarget};
const rhi::TextureDesc kSampled{rhi::TextureFormat::RGBA8, 64, 64, 1};

// A draw that reads its stage-0 texture.
rhi::DrawCall textured_draw(rhi::FrameList& f, rhi::TextureId texture) {
    rhi::DrawCall d = rhi_test::color_draw(f, rhi_test::full_screen_triangle(1, 1, 1, 1));
    d.program.stages[0].color_arg1 = rhi::StageArg::Texture;
    d.textures[0].texture = texture;
    return d;
}

// One frame with a pass on `target`, then one on the back buffer; `before` records ahead of both passes, `in_target`
// inside the first and `on_screen` inside the second.
template <typename Before, typename InTarget, typename OnScreen>
rhi::FrameList two_passes(rhi::Target target, Before before, InTarget in_target, OnScreen on_screen) {
    rhi::FrameList f;
    f.begin_frame(1);
    before(f);
    f.begin_pass(target, rhi::ClearOp{});
    in_target(f);
    f.end_pass();
    f.begin_pass(rhi::Target::Backbuffer, rhi::ClearOp{});
    on_screen(f);
    f.end_pass();
    f.present();
    return f;
}

void nothing(rhi::FrameList&) {}

void create_targets(rhi::FrameList& f) {
    f.create_texture(10, kColorTarget);
    f.create_texture(11, kDepthTarget);
}

std::string run(const rhi::FrameList& f) {
    auto backend = rhi::create_null_backend();
    std::string err;
    backend->execute(f, err);
    return err;
}

}  // namespace

TEST_CASE("a pass can draw to a color target with a depth target, and a later pass samples it") {
    const rhi::Target target{10, 11};
    CHECK_FALSE(target == rhi::Target::Backbuffer);
    CHECK(rhi::Target{} == rhi::Target::Backbuffer);   // color 0 is the back buffer
    const rhi::FrameList f = two_passes(
        target, create_targets, [](rhi::FrameList& g) { g.draw(rhi_test::color_draw(g, rhi_test::full_screen_triangle(1, 0, 0, 1))); },
        [](rhi::FrameList& g) { g.draw(textured_draw(g, 10)); });
    CHECK(f.pass_target(0) == target);
    CHECK(f.pass_target(1) == rhi::Target::Backbuffer);
    auto backend = rhi::create_null_backend();
    std::string err;
    REQUIRE_MESSAGE(backend->execute(f, err), err);
    CHECK(backend->stats().passes == 2);
    CHECK(backend->stats().last_pass_targets == std::vector<rhi::Target>{target, rhi::Target::Backbuffer});
    // A color target needs no depth target.
    CHECK(run(two_passes(rhi::Target{10, 0}, create_targets, nothing, nothing)).empty());
}

TEST_CASE("target textures are created as targets: RGBA8 or D24S8 with one level, and D24S8 is only a depth target") {
    CHECK(run(two_passes(rhi::Target::Backbuffer, [](rhi::FrameList& f) {
              f.create_texture(10, rhi::TextureDesc{rhi::TextureFormat::BC1, 64, 64, 1, rhi::TextureUsage::ColorTarget});
          }, nothing, nothing)) == "CreateTexture of texture 10: a color target is RGBA8 with one level");
    CHECK(run(two_passes(rhi::Target::Backbuffer, [](rhi::FrameList& f) {
              f.create_texture(10, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 64, 64, 2, rhi::TextureUsage::ColorTarget});
          }, nothing, nothing)) == "CreateTexture of texture 10: a color target is RGBA8 with one level");
    CHECK(run(two_passes(rhi::Target::Backbuffer, [](rhi::FrameList& f) {
              f.create_texture(11, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 64, 64, 1, rhi::TextureUsage::DepthTarget});
          }, nothing, nothing)) == "CreateTexture of texture 11: a depth target is D24S8 with one level");
    CHECK(run(two_passes(rhi::Target::Backbuffer, [](rhi::FrameList& f) {
              f.create_texture(12, rhi::TextureDesc{rhi::TextureFormat::D24S8, 64, 64, 1});
          }, nothing, nothing)) == "CreateTexture of texture 12: D24S8 is only a depth target's format");
}

TEST_CASE("a pass draws only to live target textures of one size") {
    CHECK(run(two_passes(rhi::Target{10, 0}, nothing, nothing, nothing)) ==
          "BeginPass draws to texture 10, which does not exist");
    CHECK(run(two_passes(rhi::Target{12, 0}, [](rhi::FrameList& f) { f.create_texture(12, kSampled); }, nothing, nothing)) ==
          "BeginPass draws to texture 12, which is not a color target");
    CHECK(run(two_passes(rhi::Target{10, 12}, [](rhi::FrameList& f) {
              f.create_texture(10, kColorTarget);
              f.create_texture(12, kSampled);
          }, nothing, nothing)) == "BeginPass uses texture 12 as depth, which is not a depth target");
    CHECK(run(two_passes(rhi::Target{10, 11}, [](rhi::FrameList& f) {
              f.create_texture(10, kColorTarget);
              f.create_texture(11, rhi::TextureDesc{rhi::TextureFormat::D24S8, 32, 32, 1, rhi::TextureUsage::DepthTarget});
          }, nothing, nothing)) == "BeginPass: depth texture 11 is 32x32, color texture 10 is 64x64");
    rhi::FrameList depth_only;
    depth_only.begin_frame(1);
    depth_only.begin_pass(rhi::Target{0, 11}, rhi::ClearOp{});
    depth_only.end_pass();
    depth_only.present();
    CHECK(rhi::validate(depth_only) == "BeginPass with a depth target but no color target");
}

TEST_CASE("target textures are never uploaded to, a depth target is never sampled, and a pass never samples its own "
          "target") {
    const uint8_t texels[64 * 64 * 4] = {};
    CHECK(run(two_passes(rhi::Target::Backbuffer, [&](rhi::FrameList& f) {
              create_targets(f);
              f.update_texture(10, 0, f.append(texels, sizeof texels));
          }, nothing, nothing)) == "UpdateTexture of texture 10, a render target");
    CHECK(run(two_passes(rhi::Target{10, 11}, create_targets, nothing,
                         [](rhi::FrameList& f) { f.draw(textured_draw(f, 11)); })) ==
          "Draw binds texture 11, a depth target");
    CHECK(run(two_passes(rhi::Target{10, 11}, create_targets, [](rhi::FrameList& f) { f.draw(textured_draw(f, 10)); },
                         nothing)) == "Draw samples texture 10, which its pass draws to");
}

TEST_CASE("a dropped frame's passes on target textures move to the next frame with their draws' bytes (spec M8-D3)") {
    rhi::FrameList dropped;
    dropped.begin_frame(1);
    create_targets(dropped);
    rhi::ClearOp green;
    green.color = true;
    green.rgba[1] = 1.0f;
    dropped.begin_pass(rhi::Target{10, 11}, green);
    dropped.clear(rhi::ClearOp{});
    const rhi::DrawCall into_target = rhi_test::color_draw(dropped, rhi_test::full_screen_triangle(1, 0, 0, 1));
    dropped.draw(into_target);
    dropped.end_pass();
    dropped.begin_pass(rhi::Target::Backbuffer, rhi::ClearOp{});
    dropped.draw(rhi_test::color_draw(dropped, rhi_test::full_screen_triangle(0, 0, 1, 1)));   // not moved
    dropped.end_pass();
    dropped.present();
    const std::vector<uint8_t> vertex_bytes(dropped.arena().begin() + into_target.vertices.offset,
                                            dropped.arena().begin() + into_target.vertices.offset +
                                                into_target.vertices.size);

    rhi::FrameList next;
    next.begin_frame(2);
    next.begin_pass(rhi::Target::Backbuffer, rhi::ClearOp{});
    next.draw(textured_draw(next, 10));
    next.end_pass();
    next.present();
    next.absorb_resources(std::move(dropped));
    using C = rhi::Command;
    CHECK(next.commands() == std::vector<C>{C::BeginFrame, C::CreateTexture, C::CreateTexture, C::BeginPass, C::Clear,
                                            C::Draw, C::EndPass, C::BeginPass, C::Draw, C::EndPass, C::Present});
    REQUIRE(next.pass_count() == 2);
    CHECK(next.pass_target(0) == rhi::Target{10, 11});
    CHECK(next.pass_clear(0).rgba[1] == 1.0f);
    REQUIRE(next.draws().size() == 2);
    const rhi::DrawCall& moved = next.draws()[0];
    CHECK(std::vector<uint8_t>(next.arena().begin() + moved.vertices.offset,
                               next.arena().begin() + moved.vertices.offset + moved.vertices.size) == vertex_bytes);
    CHECK(next.draws()[1].textures[0].texture == 10);   // the next frame's own draw, which samples the target
    CHECK(rhi::validate(next).empty());
    CHECK(run(next).empty());
}
