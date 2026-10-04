// The null backend validates and counts what it is given (spec M3a-D3), so tests need no GPU.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

TEST_CASE("the null backend executes valid frames and records what it saw") {
    auto backend = rhi::create_null_backend();
    CHECK(std::string(backend->name()) == "null");
    rhi::FrameList f;
    f.begin_frame(1);
    rhi::ClearOp clear;
    clear.color = true;
    clear.rgba[2] = 1.0f;
    f.begin_pass(rhi::Target::Backbuffer, clear);
    f.end_pass();
    f.present();
    std::string err;
    REQUIRE(backend->execute(f, err));
    CHECK(err.empty());
    CHECK(backend->stats().frames == 1);
    CHECK(backend->stats().passes == 1);
    CHECK(backend->stats().last_clear.rgba[2] == 1.0f);
    CHECK(backend->stats().last_commands == f.commands());
}

TEST_CASE("the null backend refuses an invalid frame with the validation message") {
    auto backend = rhi::create_null_backend();
    rhi::FrameList f;
    f.present();
    std::string err;
    CHECK_FALSE(backend->execute(f, err));
    CHECK(err == "a frame must start with BeginFrame");
    CHECK(backend->stats().frames == 0);
}
