// rhi::FrameList recording and validation (spec M3a §4.2).
#include <doctest/doctest.h>
#include <rhi/rhi.h>

namespace {

rhi::FrameList one_cleared_frame(uint64_t n, float red) {
    rhi::FrameList f;
    f.begin_frame(n);
    rhi::ClearOp clear;
    clear.color = true;
    clear.rgba[0] = red;
    f.begin_pass(rhi::Target::Backbuffer, clear);
    f.end_pass();
    f.present();
    return f;
}

}  // namespace

TEST_CASE("FrameList records commands, passes and their clears in order") {
    const rhi::FrameList f = one_cleared_frame(7, 0.5f);
    using C = rhi::Command;
    CHECK(f.commands() == std::vector<C>{C::BeginFrame, C::BeginPass, C::EndPass, C::Present});
    CHECK(f.frame_number() == 7);
    REQUIRE(f.pass_count() == 1);
    CHECK(f.pass_target(0) == rhi::Target::Backbuffer);
    CHECK(f.pass_clear(0).color);
    CHECK(f.pass_clear(0).rgba[0] == 0.5f);
    CHECK(rhi::validate(f).empty());
}

TEST_CASE("validate names the first broken rule") {
    SUBCASE("empty") { CHECK(rhi::validate(rhi::FrameList{}) == "a frame must start with BeginFrame"); }
    SUBCASE("no BeginFrame") {
        rhi::FrameList f;
        f.present();
        CHECK(rhi::validate(f) == "a frame must start with BeginFrame");
    }
    SUBCASE("unbalanced pass") {
        rhi::FrameList f;
        f.begin_frame(1);
        f.begin_pass(rhi::Target::Backbuffer, {});
        f.present();
        CHECK(rhi::validate(f) == "Present inside a pass");
    }
    SUBCASE("nested pass") {
        rhi::FrameList f;
        f.begin_frame(1);
        f.begin_pass(rhi::Target::Backbuffer, {});
        f.begin_pass(rhi::Target::Backbuffer, {});
        CHECK(rhi::validate(f) == "BeginPass inside a pass");
    }
    SUBCASE("EndPass without a pass") {
        rhi::FrameList f;
        f.begin_frame(1);
        f.end_pass();
        CHECK(rhi::validate(f) == "EndPass without BeginPass");
    }
    SUBCASE("two presents") {
        rhi::FrameList f = one_cleared_frame(1, 0);
        f.present();
        CHECK(rhi::validate(f) == "more than one Present");
    }
    SUBCASE("command after present") {
        rhi::FrameList f = one_cleared_frame(1, 0);
        f.begin_pass(rhi::Target::Backbuffer, {});
        CHECK(rhi::validate(f) == "a command after Present");
    }
    SUBCASE("no present") {
        rhi::FrameList f;
        f.begin_frame(1);
        CHECK(rhi::validate(f) == "a frame must end with Present");
    }
    SUBCASE("second BeginFrame") {
        rhi::FrameList f;
        f.begin_frame(1);
        f.begin_frame(2);
        CHECK(rhi::validate(f) == "BeginFrame after the start");
    }
}
