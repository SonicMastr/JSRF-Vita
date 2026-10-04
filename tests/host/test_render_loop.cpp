// The main thread's render loop (spec M3a §4.5) with the null backend and fake hooks.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include "render_loop.h"

namespace {

rhi::FrameList frame(uint64_t n) {
    rhi::FrameList f;
    f.begin_frame(n);
    f.begin_pass(rhi::Target::Backbuffer, {});
    f.end_pass();
    f.present();
    return f;
}

struct Fake {
    uint64_t now = 0;
    int pumps_until_close = -1;   // -1: never close
    std::optional<xkrnl::ExitReason> exit_after_frames_reason;
    uint64_t exit_after_frames = 0;
    uint64_t frames_seen = 0;
    host::RenderLoopHooks hooks() {
        host::RenderLoopHooks h;
        h.pump_events = [this] { return pumps_until_close < 0 || pumps_until_close-- > 0; };
        h.poll_exit = [this]() -> std::optional<xkrnl::ExitReason> {
            if (exit_after_frames_reason && frames_seen >= exit_after_frames) return exit_after_frames_reason;
            return std::nullopt;
        };
        h.now_ns = [this] { return now += 1'000'000; };   // every look at the clock advances it 1 ms
        h.frame_presented = [this](uint64_t frames, uint64_t) { frames_seen = frames; };
        return h;
    }
};

}  // namespace

TEST_CASE("the render loop executes queued frames until the guest stops") {
    auto backend = rhi::create_null_backend();
    rhi::FrameQueue queue(2);
    queue.push(frame(1));
    queue.push(frame(2));
    Fake fake;
    fake.exit_after_frames_reason = xkrnl::ExitReason::Shutdown;
    fake.exit_after_frames = 2;
    const host::LoopResult r = host::run_render_loop(*backend, queue, fake.hooks(), 0);
    CHECK(r.end == host::LoopEnd::GuestStopped);
    CHECK(r.reason == xkrnl::ExitReason::Shutdown);
    CHECK(r.frames == 2);
    CHECK(backend->stats().frames == 2);
}

TEST_CASE("the render loop ends when the window is closed") {
    auto backend = rhi::create_null_backend();
    rhi::FrameQueue queue(2);
    Fake fake;
    fake.pumps_until_close = 3;
    CHECK(host::run_render_loop(*backend, queue, fake.hooks(), 0).end == host::LoopEnd::WindowClosed);
}

TEST_CASE("the render loop ends when --run-for's deadline passes") {
    auto backend = rhi::create_null_backend();
    rhi::FrameQueue queue(2);
    Fake fake;
    const host::LoopResult r = host::run_render_loop(*backend, queue, fake.hooks(), 50'000'000);   // 50 ms
    CHECK(r.end == host::LoopEnd::RunForElapsed);
    CHECK(fake.now >= 50'000'000);
}

TEST_CASE("the render loop stops with the backend's error when a frame fails") {
    auto backend = rhi::create_null_backend();
    rhi::FrameQueue queue(2);
    rhi::FrameList bad;
    bad.present();
    queue.push(std::move(bad));
    Fake fake;
    const host::LoopResult r = host::run_render_loop(*backend, queue, fake.hooks(), 0);
    CHECK(r.end == host::LoopEnd::BackendFailed);
    CHECK(r.error == "a frame must start with BeginFrame");
}
