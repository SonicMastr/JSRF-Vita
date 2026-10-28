// The main thread's render loop (spec M3a §4.5) with the null backend or a timed fake, and fake hooks.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <map>
#include <string>
#include <thread>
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

// ---- parking recordings the GPU still reads (spec M17-D5a item 4; plan Task 38) -------------------------------------

namespace {

// A backend that hands out arena fences, whose fences pass when the test says (passed_up_to) or when it is waited on.
// Every call is written to `events`, with the loop's recycling, so a test reads the order.
struct FencedBackend : rhi::Backend {
    std::vector<std::string>* events = nullptr;
    std::map<uint64_t, uint32_t> fence_of;   // frame number -> its fence; absent: 0 (recycle at once)
    uint32_t passed_up_to = 0;               // every fence <= this has passed (fences are serials, in order)
    bool wait_passes = true;                 // a wait makes its fence pass
    std::chrono::milliseconds wait_sleep{0}; // how long a wait takes in real time (the queue's census clock)
    std::vector<uint32_t> waits;
    uint32_t last = 0;
    bool execute(const rhi::FrameList& frame, std::string&) override {
        events->push_back("execute " + std::to_string(frame.frame_number()));
        const auto found = fence_of.find(frame.frame_number());
        last = found == fence_of.end() ? 0 : found->second;
        return true;
    }
    const char* name() const override { return "fenced"; }
    uint32_t arena_fence() override { return last; }
    bool arena_fence_passed(uint32_t fence) override { return fence <= passed_up_to; }
    void wait_arena_fence(uint32_t fence) override {
        events->push_back("wait " + std::to_string(fence));
        waits.push_back(fence);
        if (wait_sleep.count() != 0) std::this_thread::sleep_for(wait_sleep);
        if (wait_passes) passed_up_to = std::max(passed_up_to, fence);
    }
};

// Hooks that record recycling into `events`, run `on_pump(n)` at the n-th pump (from 1) and close the window after
// `pumps` pumps.
host::RenderLoopHooks parking_hooks(std::vector<std::string>& events, int& pump_count, int pumps,
                                    std::function<void(int)> on_pump = {}) {
    host::RenderLoopHooks h;
    h.pump_events = [&pump_count, pumps, on_pump] {
        ++pump_count;
        if (on_pump) on_pump(pump_count);
        return pump_count <= pumps;
    };
    h.poll_exit = []() -> std::optional<xkrnl::ExitReason> { return std::nullopt; };
    h.now_ns = [t = uint64_t(0)]() mutable { return t += 1'000'000; };
    h.frame_recycled = [&events](uint64_t frame) { events.push_back("recycle " + std::to_string(frame)); };
    return h;
}

}  // namespace

TEST_CASE("a frame whose arena fence is 0 is recycled at once, before the next frame executes") {
    std::vector<std::string> events;
    FencedBackend backend;
    backend.events = &events;
    rhi::FrameQueue queue(4);
    queue.push(frame(1));
    queue.push(frame(2));
    int pumps = 0;
    const host::LoopResult r = host::run_render_loop(backend, queue, parking_hooks(events, pumps, 3), 0);
    CHECK(events == std::vector<std::string>{"execute 1", "recycle 1", "execute 2", "recycle 2"});
    CHECK(r.recordings_parked == 0);
    CHECK(r.fence_waits == 0);
    CHECK(backend.waits.empty());
}

TEST_CASE("a parked recording returns only after its fence passed, at the top of a turn and without a wait") {
    std::vector<std::string> events;
    FencedBackend backend;
    backend.events = &events;
    backend.fence_of = {{1, 10}, {2, 11}};
    rhi::FrameQueue queue(4);
    queue.push(frame(1));
    queue.push(frame(2));
    int pumps = 0;
    // The GPU passes fence 10 while the loop pumps events for the second time, after frame 1 executed.
    const auto on_pump = [&](int n) {
        if (n == 2) backend.passed_up_to = 10;
    };
    const host::LoopResult r = host::run_render_loop(backend, queue, parking_hooks(events, pumps, 3, on_pump), 0);
    // Turn 1 executes frame 1 and parks it; turn 2 executes frame 2 (its pump passed 10, but a turn recycles before it
    // pumps); turn 3 returns frame 1 without waiting, then finds the queue empty and waits for 11.
    CHECK(events == std::vector<std::string>{"execute 1", "execute 2", "recycle 1", "wait 11", "recycle 2"});
    CHECK(r.recordings_parked == 2);
    CHECK(r.parked_peak == 2);
    CHECK(r.fence_waits == 1);
    CHECK(r.fence_wait_ns > 0);
}

TEST_CASE("parked recordings return oldest first, and an empty queue waits for the newest parked fence only") {
    std::vector<std::string> events;
    FencedBackend backend;
    backend.events = &events;
    backend.fence_of = {{1, 5}, {2, 6}, {3, 7}};
    backend.wait_passes = false;   // the GPU is slow: a wait returns before the fence passed
    rhi::FrameQueue queue(4);
    for (uint64_t n = 1; n <= 3; ++n) queue.push(frame(n));
    int pumps = 0;
    const auto on_pump = [&](int n) {
        if (n == 5) backend.passed_up_to = 6;   // frames 1 and 2 are done, frame 3 is not
    };
    const host::LoopResult r = host::run_render_loop(backend, queue, parking_hooks(events, pumps, 6, on_pump), 0);
    // Three turns execute the three frames with no wait (the queue had a frame each time). The fourth finds the queue
    // empty and waits for 7, the newest, never 5 or 6. The fifth pump passes 6: that turn finds the queue empty again,
    // returns frames 1 and 2 in their order and does not wait (a returned recording may let the game thread push a
    // frame). The sixth waits for 7 again.
    CHECK(events == std::vector<std::string>{"execute 1", "execute 2", "execute 3", "wait 7", "recycle 1", "recycle 2",
                                             "wait 7"});
    CHECK(backend.waits == std::vector<uint32_t>{7, 7});
    CHECK(r.parked_peak == 3);
    CHECK(r.fence_waits == 2);
}

TEST_CASE("a recording whose fence passed goes back to the queue for the game thread, on its block") {
    // The Vita's queue: three recordings on three blocks. The loop parks each executed recording, and the game thread
    // gets it back once its fence passed.
    std::vector<std::vector<uint8_t>> storage(3, std::vector<uint8_t>(4096));
    std::vector<rhi::ArenaBlock> blocks;
    for (auto& s : storage) blocks.push_back(rhi::ArenaBlock{s.data(), s.size(), 0});
    rhi::FrameQueue queue(2, 3, rhi::FrameReservation{4096, 16, blocks});
    rhi::FrameList recordings[3];
    for (uint64_t n = 0; n < 3; ++n) {
        recordings[n] = queue.acquire_frame();
        recordings[n].begin_frame(n + 1);
        recordings[n].present();
    }
    queue.push(std::move(recordings[0]));   // the queue holds two: no frame is dropped
    queue.push(std::move(recordings[1]));
    std::vector<std::string> events;
    FencedBackend backend;
    backend.events = &events;
    backend.fence_of = {{1, 1}, {2, 2}};
    int pumps = 0;
    const host::LoopResult r = host::run_render_loop(backend, queue, parking_hooks(events, pumps, 3), 0);
    CHECK(r.recordings_parked == 2);
    CHECK(events == std::vector<std::string>{"execute 1", "execute 2", "wait 2", "recycle 1", "recycle 2"});
    // Both came back: two acquisitions return at once, each on one of the first two blocks.
    const rhi::FrameList a = queue.acquire_frame();
    const rhi::FrameList b = queue.acquire_frame();
    CHECK(a.block().data != b.block().data);
    CHECK((a.block().data == storage[0].data() || a.block().data == storage[1].data()));
    CHECK((b.block().data == storage[0].data() || b.block().data == storage[1].data()));
}

TEST_CASE("a frame the queue drops is recycled by push at once and never parked") {
    std::vector<std::string> events;
    FencedBackend backend;
    backend.events = &events;
    backend.fence_of = {{1, 1}, {2, 2}};
    backend.wait_passes = false;
    rhi::FrameQueue queue(1);
    queue.push(frame(1));
    CHECK(queue.push(frame(2)) == 1);   // frame 1 is dropped: never executed, so the GPU never read it
    int pumps = 0;
    const host::LoopResult r = host::run_render_loop(backend, queue, parking_hooks(events, pumps, 2), 0);
    CHECK(events == std::vector<std::string>{"execute 2", "wait 2"});
    CHECK(r.recordings_parked == 1);
}

TEST_CASE("M18-D1: the loop tells the queue it parked a recording, and its idle fence waits reach the census") {
    // One recording: the game thread's next acquire waits for the one the loop parks (spec M17-D5a item 4). The
    // census must count that wait as held by the GPU's fence (FrameQueue::note_parked), not by execution, and the
    // loop's wait for the fence with nothing to execute goes to RenderLoopCounters (spec M18-D1).
    std::vector<std::string> events;
    FencedBackend backend;
    backend.events = &events;
    backend.fence_of = {{1, 10}};
    backend.wait_sleep = std::chrono::milliseconds(40);   // the GPU passes the fence 40 ms into the wait
    rhi::FrameQueue queue(2, 1);
    rhi::FrameList recording = queue.acquire_frame();
    recording.begin_frame(1);
    queue.push(std::move(recording));
    rhi::FrameList acquired;
    std::thread producer([&queue, &acquired] { acquired = queue.acquire_frame(); });
    while (queue.wait_stats().acquire_waits == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    host::RenderLoopCounters counters;
    int pumps = 0;
    host::RenderLoopHooks hooks = parking_hooks(events, pumps, 2);
    hooks.counters = &counters;
    // Turn 1 executes frame 1 and parks it; turn 2 finds the queue empty and waits for fence 10, then returns it.
    const host::LoopResult r = host::run_render_loop(backend, queue, hooks, 0);
    producer.join();
    CHECK(events == std::vector<std::string>{"execute 1", "wait 10", "recycle 1"});
    CHECK(counters.fence_idle_waits == 1);
    CHECK(counters.fence_idle_ns == r.fence_wait_ns);
    const rhi::FrameQueue::WaitStats s = queue.wait_stats();
    CHECK(s.acquire_ns[size_t(rhi::FrameQueue::Holder::GpuFence)] >= 30'000'000);
    CHECK(s.acquire_ns[size_t(rhi::FrameQueue::Holder::Executing)] < 30'000'000);
}

TEST_CASE("the render loop calls the idle hook on every turn, with frames or without (spec M19-D15)") {
    auto backend = rhi::create_null_backend();
    rhi::FrameQueue queue(2);
    queue.push(frame(1));
    Fake fake;
    fake.pumps_until_close = 6;   // six turns, then the window closes
    uint64_t idle_calls = 0, last_now = 0;
    host::RenderLoopHooks hooks = fake.hooks();
    hooks.idle = [&](uint64_t now_ns) {
        ++idle_calls;
        CHECK(now_ns >= last_now);
        last_now = now_ns;
    };
    const host::LoopResult r = host::run_render_loop(*backend, queue, hooks, 0);
    CHECK(r.end == host::LoopEnd::WindowClosed);
    CHECK(idle_calls == 6);
}
