// The main thread's render loop (spec M3a §4.5) with the null backend or a timed fake, and fake hooks.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include <map>
#include <string>
#include <vector>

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
    auto first = frame(1);
    first.allocate(1024);
    queue.push(std::move(first));
    queue.push(frame(2));
    Fake fake;
    fake.exit_after_frames_reason = xkrnl::ExitReason::Shutdown;
    fake.exit_after_frames = 2;
    const host::LoopResult r = host::run_render_loop(*backend, queue, fake.hooks(), 0);
    CHECK(r.end == host::LoopEnd::GuestStopped);
    CHECK(r.reason == xkrnl::ExitReason::Shutdown);
    CHECK(r.frames == 2);
    CHECK(backend->stats().frames == 2);
    auto reusable = queue.acquire_frame();
    CHECK(reusable.arena().capacity() >= 1024);
    CHECK(reusable.arena().empty());
    CHECK(reusable.commands().empty());
    CHECK(reusable.frame_number() == 0);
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

TEST_CASE("the render loop reports backend counters on every exit path") {
    struct ReportingBackend : rhi::Backend {
        int reports = 0;
        bool fail = false;
        bool execute(const rhi::FrameList&, std::string& error) override {
            if (fail) error = "failed draw";
            return !fail;
        }
        const char* name() const override { return "reporting"; }
        void report_statistics() override { ++reports; }
    };
    for (const auto end : {host::LoopEnd::WindowClosed, host::LoopEnd::GuestStopped,
                          host::LoopEnd::RunForElapsed, host::LoopEnd::BackendFailed}) {
        CAPTURE(end);
        ReportingBackend backend;
        rhi::FrameQueue queue(2);
        Fake fake;
        uint64_t deadline = 0;
        if (end == host::LoopEnd::WindowClosed) fake.pumps_until_close = 0;
        if (end == host::LoopEnd::GuestStopped) fake.exit_after_frames_reason = xkrnl::ExitReason::Shutdown;
        if (end == host::LoopEnd::RunForElapsed) deadline = 1;
        if (end == host::LoopEnd::BackendFailed) {
            backend.fail = true;
            queue.push(frame(1));
        }
        CHECK(host::run_render_loop(backend, queue, fake.hooks(), deadline).end == end);
        CHECK(backend.reports == 1);
    }
}

namespace {

// A backend whose execute() takes the time listed for each frame number on the test's clock.
struct TimedBackend : rhi::Backend {
    uint64_t* clock = nullptr;
    std::map<uint64_t, uint64_t> execute_ns;   // frame number -> how long its execute takes
    bool execute(const rhi::FrameList& frame, std::string&) override {
        *clock += execute_ns[frame.frame_number()];
        return true;
    }
    const char* name() const override { return "timed"; }
};

}  // namespace

TEST_CASE("the render loop warns when one main-thread step takes longer than 100 ms") {
    uint64_t clock = 0;
    TimedBackend backend;
    backend.clock = &clock;
    backend.execute_ns = {{1, 150'000'000}, {2, 100'000'000}, {3, 2'000'000}};   // 100 ms exactly is not "longer"
    rhi::FrameQueue queue(4);
    for (uint64_t n = 1; n <= 3; ++n) queue.push(frame(n));
    int pumps = 0;
    uint64_t frames_seen = 0;
    std::vector<std::string> warnings;
    host::RenderLoopHooks hooks;
    hooks.pump_events = [&] {
        if (++pumps == 1) clock += 120'000'000;   // the first pump: before any frame was executed
        if (pumps == 3) clock += 101'000'000;     // the third: after frame 2
        return true;
    };
    hooks.poll_exit = [&]() -> std::optional<xkrnl::ExitReason> {
        if (frames_seen >= 3) return xkrnl::ExitReason::Shutdown;
        return std::nullopt;
    };
    hooks.now_ns = [&] { return clock; };   // only the steps above move the clock
    hooks.frame_presented = [&](uint64_t frames, uint64_t) { frames_seen = frames; };
    hooks.warn = [&](const std::string& line) { warnings.push_back(line); };
    const host::LoopResult r = host::run_render_loop(backend, queue, hooks, 0);
    CHECK(r.frames == 3);
    CHECK(warnings == std::vector<std::string>{"render: event pump took 120 ms at frame 0",
                                               "render: execute took 150 ms at frame 1",
                                               "render: event pump took 101 ms at frame 2"});
}

TEST_CASE("with a deadline clock, --run-for counts that clock and not host time (plan ruling R10)") {
    auto backend = rhi::create_null_backend();
    rhi::FrameQueue queue(2);
    Fake fake;
    host::RenderLoopHooks h = fake.hooks();
    uint64_t virtual_now = 0;
    h.deadline_now_ns = [&virtual_now] { return virtual_now += 10'000'000; };   // 10 ms of virtual time per look
    const host::LoopResult r = host::run_render_loop(*backend, queue, h, 50'000'000);
    CHECK(r.end == host::LoopEnd::RunForElapsed);
    CHECK(virtual_now == 50'000'000);   // the fifth look reached the deadline
}
